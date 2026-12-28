/* SPDX-FileCopyrightText: 2022 Purism SPC, Guido Günther
 * SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The input-method, virtual keyboard and clipboard handling follows Stevia
 * (pos-input-method.c, pos-virtual-keyboard.c, pos-clipboard-manager.c). */
#include "kk-wl.h"
#include "kk-term.h"

#include <wayland-client.h>
#include "plasma-window-management-client-protocol.h"
#include "ext-data-control-v1-client-protocol.h"
#include "input-method-unstable-v1-client-protocol.h"
#include "input-method-unstable-v2-client-protocol.h"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

#include <fcntl.h>
#include <gdk/gdkwayland.h>
#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <glib-unix.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

#define UTF8_MIME "text/plain;charset=utf-8"
#define PASSWORD_MIME "x-kde-passwordManagerHint"
#define CLIP_MAX (256 * 1024)
#define COMMIT_MAX 3500 /* a Wayland message is at most 4096 bytes */

typedef struct {
  guint keycode; /* evdev; 0: not on the US keyboard */
  gboolean shift;
} KeySpot;

typedef struct {
  KkWl *wl;
  struct zwlr_foreign_toplevel_handle_v1 *handle; /* wlroots, or */
  struct org_kde_plasma_window *kwin;             /* KWin */
  char *app_id;
  gboolean activated;
} Toplevel;

typedef struct {
  gboolean text, secret;
} OfferInfo;

struct _KkWl {
  KkWlFuncs funcs;
  gpointer  data;

  struct wl_display  *display;
  struct wl_registry *registry;
  struct wl_seat     *seat; /* GDK's */

  struct zwp_input_method_manager_v2 *im_manager;
  struct zwp_input_method_v2         *im;
  uint32_t im1_name;
  struct zwp_input_method_v1         *im1;
  struct zwp_input_method_context_v1 *im1_ctx;
  uint32_t im1_serial;
  guint   serial;
  KkField now, next;
  gboolean activated; /* an activate arrived since the last done */

  struct zwp_virtual_keyboard_manager_v1 *vk_manager;
  struct zwp_virtual_keyboard_v1         *vk;
  struct xkb_context *xkb;
  char       *us_keymap;
  GHashTable *spots; /* keysym -> KeySpot */

  struct ext_data_control_manager_v1 *clip_manager;
  struct ext_data_control_device_v1  *clip_device;
  struct ext_data_control_source_v1  *active_source;
  char *active_clip;
  GCancellable *clip_read;

  struct zwlr_foreign_toplevel_manager_v1 *toplevel_manager;
  struct org_kde_plasma_window_management *kwin_windows;
  GPtrArray *toplevels;
};

/* Text fields */

static void
field_clear (KkField *field)
{
  g_free (field->before);
  g_free (field->selection);
  *field = (KkField) { .before = g_strdup (""), .selection = g_strdup ("") };
}

static void
on_activate (void *data, struct zwp_input_method_v2 *im)
{
  KkWl *self = data;

  field_clear (&self->next);
  self->next.active = TRUE;
  self->activated = TRUE;
}

static void
on_deactivate (void *data, struct zwp_input_method_v2 *im)
{
  KkWl *self = data;

  field_clear (&self->next);
}

static void
on_surrounding_text (void *data, struct zwp_input_method_v2 *im, const char *text, uint32_t cursor, uint32_t anchor)
{
  KkWl *self = data;
  gsize len = strlen (text), from = MIN (cursor, anchor), to = MAX (cursor, anchor);

  if (to > len || !g_utf8_validate (text, from, NULL) || !g_utf8_validate (text + from, to - from, NULL))
    return;
  g_free (self->next.before);
  g_free (self->next.selection);
  self->next.before = g_strndup (text, from);
  self->next.selection = g_strndup (text + from, to - from);
  self->next.has_surrounding = TRUE;
}

static void
on_text_change_cause (void *data, struct zwp_input_method_v2 *im, uint32_t cause)
{
}

static void
on_content_type (void *data, struct zwp_input_method_v2 *im, uint32_t hint, uint32_t purpose)
{
  KkWl *self = data;

  self->next.hint = hint;
  self->next.purpose = purpose;
}

static void
on_done (void *data, struct zwp_input_method_v2 *im)
{
  KkWl *self = data;
  gboolean refocused = self->activated;

  self->serial++;
  self->activated = FALSE;
  g_free (self->now.before);
  g_free (self->now.selection);
  self->now = self->next;
  self->next.before = g_strdup (self->now.before);
  self->next.selection = g_strdup (self->now.selection);
  self->funcs.field (refocused, self->data);
}

static void
on_unavailable (void *data, struct zwp_input_method_v2 *im)
{
  KkWl *self = data;

  field_clear (&self->now);
  field_clear (&self->next);
  g_clear_pointer (&self->im, zwp_input_method_v2_destroy);
  self->funcs.lost (self->data);
}

static const struct zwp_input_method_v2_listener im_listener = {
  .activate = on_activate,
  .deactivate = on_deactivate,
  .surrounding_text = on_surrounding_text,
  .text_change_cause = on_text_change_cause,
  .content_type = on_content_type,
  .done = on_done,
  .unavailable = on_unavailable,
};

/* Text fields (input-method-v1, for KWin 6 / Plasma Mobile) */

static void
on_im1_surrounding_text (void *data, struct zwp_input_method_context_v1 *ctx,
                         const char *text, uint32_t cursor, uint32_t anchor)
{
  KkWl *self = data;
  gsize len = strlen (text), from = MIN (cursor, anchor), to = MAX (cursor, anchor);

  if (ctx != self->im1_ctx)
    return;
  if (to > len || !g_utf8_validate (text, from, NULL) || !g_utf8_validate (text + from, to - from, NULL))
    return;
  g_free (self->now.before);
  g_free (self->now.selection);
  self->now.before = g_strndup (text, from);
  self->now.selection = g_strndup (text + from, to - from);
  self->now.has_surrounding = TRUE;
  self->funcs.field (FALSE, self->data);
}

static void
on_im1_reset (void *data, struct zwp_input_method_context_v1 *ctx)
{
  KkWl *self = data;

  if (ctx != self->im1_ctx)
    return;
  g_free (self->now.before);
  g_free (self->now.selection);
  self->now.before = g_strdup ("");
  self->now.selection = g_strdup ("");
  self->now.has_surrounding = FALSE;
  self->funcs.field (FALSE, self->data);
}

static void
on_im1_content_type (void *data, struct zwp_input_method_context_v1 *ctx, uint32_t hint, uint32_t purpose)
{
  KkWl *self = data;

  if (ctx != self->im1_ctx)
    return;
  self->now.hint = hint;
  /* This protocol has no "PIN", so everything after "password" is one lower than in text-input-v3. */
  self->now.purpose = purpose > KK_PURPOSE_PASSWORD ? purpose + 1 : purpose;
  self->funcs.field (FALSE, self->data);
}

static void
on_im1_invoke_action (void *data, struct zwp_input_method_context_v1 *ctx, uint32_t button, uint32_t index)
{
}

static void
on_im1_commit_state (void *data, struct zwp_input_method_context_v1 *ctx, uint32_t serial)
{
  KkWl *self = data;

  if (ctx != self->im1_ctx)
    return;
  self->im1_serial = serial;
  self->funcs.field (FALSE, self->data);
}

static void
on_im1_preferred_language (void *data, struct zwp_input_method_context_v1 *ctx, const char *language)
{
}

static const struct zwp_input_method_context_v1_listener im1_ctx_listener = {
  .surrounding_text = on_im1_surrounding_text,
  .reset = on_im1_reset,
  .content_type = on_im1_content_type,
  .invoke_action = on_im1_invoke_action,
  .commit_state = on_im1_commit_state,
  .preferred_language = on_im1_preferred_language,
};

static void
on_im1_activate (void *data, struct zwp_input_method_v1 *im, struct zwp_input_method_context_v1 *context)
{
  static const char modifiers_map[] = "Shift\0Lock\0Control\0Mod1";
  struct wl_array map = {
    .size = sizeof (modifiers_map),
    .alloc = sizeof (modifiers_map),
    .data = (void *) modifiers_map,
  };
  KkWl *self = data;

  g_clear_pointer (&self->im1_ctx, zwp_input_method_context_v1_destroy);
  self->im1_ctx = context;
  self->im1_serial = 0;
  zwp_input_method_context_v1_add_listener (self->im1_ctx, &im1_ctx_listener, self);
  zwp_input_method_context_v1_modifiers_map (self->im1_ctx, &map);
  field_clear (&self->now);
  self->now.active = TRUE;
  self->funcs.field (TRUE, self->data);
}

static void
on_im1_deactivate (void *data, struct zwp_input_method_v1 *im, struct zwp_input_method_context_v1 *context)
{
  KkWl *self = data;

  if (context == self->im1_ctx) {
    g_clear_pointer (&self->im1_ctx, zwp_input_method_context_v1_destroy);
    field_clear (&self->now);
    self->funcs.field (FALSE, self->data);
  } else {
    zwp_input_method_context_v1_destroy (context);
  }
}

static const struct zwp_input_method_v1_listener im1_listener = {
  .activate = on_im1_activate,
  .deactivate = on_im1_deactivate,
};

const KkField *
kk_wl_field (KkWl *self)
{
  return &self->now;
}

gboolean
kk_wl_is_kwin (KkWl *self)
{
  return self->im1 != NULL;
}

/* Key presses */

static void
send_keymap (KkWl *self, const char *keymap)
{
  gsize size = strlen (keymap) + 1;
  int fd = memfd_create ("kaeru-keymap", MFD_CLOEXEC);

  if (fd < 0 || write (fd, keymap, size) != (gssize) size)
    g_warning ("Could not hand over the keymap: %s", g_strerror (errno));
  else
    zwp_virtual_keyboard_v1_keymap (self->vk, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, size);
  if (fd >= 0)
    close (fd);
}

static gboolean
load_us_keymap (KkWl *self)
{
  struct xkb_rule_names names = { .rules = "evdev", .model = "pc105", .layout = "us" };
  struct xkb_keymap *keymap;

  self->xkb = xkb_context_new (XKB_CONTEXT_NO_FLAGS);
  keymap = self->xkb ? xkb_keymap_new_from_names (self->xkb, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
  if (!keymap)
    return FALSE;
  self->us_keymap = xkb_keymap_get_as_string (keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  self->spots = g_hash_table_new_full (NULL, NULL, NULL, g_free);
  for (int level = 0; level < 2; level++)
    for (xkb_keycode_t code = 9; code <= 255; code++) {
      const xkb_keysym_t *syms;
      if (code == 94 || xkb_keymap_key_get_syms_by_level (keymap, code, 0, level, &syms) != 1 ||
          g_hash_table_contains (self->spots, GUINT_TO_POINTER (syms[0])))
        continue; /* 94 is the extra key of European keyboards */
      KeySpot *spot = g_new (KeySpot, 1);
      *spot = (KeySpot) { code - 8, level == 1 };
      g_hash_table_insert (self->spots, GUINT_TO_POINTER (syms[0]), spot);
    }
  xkb_keymap_unref (keymap);
  return TRUE;
}

static void
press (KkWl *self, guint keycode, guint mods)
{
  guint32 time = g_get_monotonic_time () / 1000;
  guint32 mask = (mods & KK_SHIFT ? 1 : 0) | (mods & KK_CTRL ? 4 : 0) | (mods & KK_ALT ? 8 : 0);

  if (mask)
    zwp_virtual_keyboard_v1_modifiers (self->vk, mask, 0, 0, 0);
  zwp_virtual_keyboard_v1_key (self->vk, time, keycode, WL_KEYBOARD_KEY_STATE_PRESSED);
  zwp_virtual_keyboard_v1_key (self->vk, time + 1, keycode, WL_KEYBOARD_KEY_STATE_RELEASED);
  if (mask)
    zwp_virtual_keyboard_v1_modifiers (self->vk, 0, 0, 0, 0);
}

void
kk_wl_key (KkWl *self, guint keysym, guint mods)
{
  if (self->im1_ctx && !self->vk) {
    guint32 time = g_get_monotonic_time () / 1000;
    guint32 mask = (mods & KK_SHIFT ? 1 : 0) | (mods & KK_CTRL ? 4 : 0) | (mods & KK_ALT ? 8 : 0);
    KeySpot *spot = g_hash_table_lookup (self->spots, GUINT_TO_POINTER (keysym));

    /* KWin drops the modifiers of a keysym, so shortcuts go out as real key presses. It takes those
     * only during a keyboard grab. Give the grab back at once: it holds up Bluetooth keyboards. */
    if (spot && (mods & (KK_CTRL | KK_ALT))) {
      struct wl_keyboard *grab = zwp_input_method_context_v1_grab_keyboard (self->im1_ctx);

      mask |= spot->shift ? 1 : 0;
      zwp_input_method_context_v1_modifiers (self->im1_ctx, self->im1_serial, mask, 0, 0, 0);
      zwp_input_method_context_v1_key (self->im1_ctx, self->im1_serial, time, spot->keycode,
                                       WL_KEYBOARD_KEY_STATE_PRESSED);
      zwp_input_method_context_v1_key (self->im1_ctx, self->im1_serial, time + 1, spot->keycode,
                                       WL_KEYBOARD_KEY_STATE_RELEASED);
      zwp_input_method_context_v1_modifiers (self->im1_ctx, self->im1_serial, 0, 0, 0, 0);
      wl_keyboard_release (grab);
      return;
    }
    zwp_input_method_context_v1_keysym (self->im1_ctx, self->im1_serial, time, keysym,
                                        WL_KEYBOARD_KEY_STATE_PRESSED, mask);
    zwp_input_method_context_v1_keysym (self->im1_ctx, self->im1_serial, time + 1, keysym,
                                        WL_KEYBOARD_KEY_STATE_RELEASED, mask);
    return;
  }
  if (!self->vk)
    return;

  KeySpot *spot = g_hash_table_lookup (self->spots, GUINT_TO_POINTER (keysym));
  char name[64];

  if (spot) {
    press (self, spot->keycode, mods | (spot->shift ? KK_SHIFT : 0));
    return;
  }
  /* Not on a US keyboard: borrow one key for it, then put the US keymap back. */
  if (xkb_keysym_get_name (keysym, name, sizeof name) > 0) {
    g_autofree char *keymap = g_strdup_printf (
      "xkb_keymap {\n"
      "xkb_keycodes \"kaeru\" { minimum = 8; maximum = 255; <KAE> = 10; };\n"
      "xkb_types \"kaeru\" { include \"complete\" };\n"
      "xkb_compatibility \"kaeru\" { include \"complete\" };\n"
      "xkb_symbols \"kaeru\" { key <KAE> { [ %s ] }; };\n"
      "};\n", name);
    send_keymap (self, keymap);
    press (self, 2, mods);
    send_keymap (self, self->us_keymap);
  }
}

static void
im_commit (KkWl *self)
{
  zwp_input_method_v2_commit (self->im, self->serial);
}

void
kk_wl_text (KkWl *self, const char *text, gboolean as_keys)
{
  gboolean im = self->im && self->now.active;
  gboolean im1 = self->im1_ctx && self->now.active;

  if ((im || im1) && !(as_keys && g_str_is_ascii (text))) {
    while (*text) {
      const char *end = text;
      while (*end && g_utf8_next_char (end) - text <= COMMIT_MAX)
        end = g_utf8_next_char (end);
      g_autofree char *part = g_strndup (text, end - text);
      if (im1) {
        zwp_input_method_context_v1_commit_string (self->im1_ctx, self->im1_serial, part);
      } else {
        zwp_input_method_v2_commit_string (self->im, part);
        im_commit (self);
      }
      text = end;
    }
    return;
  }
  for (; *text; text = g_utf8_next_char (text)) {
    gunichar c = g_utf8_get_char (text);
    if (c == '\r')
      continue;
    kk_wl_key (self, c == '\n' ? XKB_KEY_Return : c == '\t' ? XKB_KEY_Tab : xkb_utf32_to_keysym (c), 0);
  }
}

void
kk_wl_replace (KkWl *self, const char *old, const char *text)
{
  if (self->im1_ctx && self->now.active && self->now.has_surrounding) {
    zwp_input_method_context_v1_delete_surrounding_text (self->im1_ctx, -(int32_t) strlen (old), strlen (old));
    zwp_input_method_context_v1_commit_string (self->im1_ctx, self->im1_serial, text);
    return;
  }
  if (self->im && self->now.active && self->now.has_surrounding) {
    zwp_input_method_v2_delete_surrounding_text (self->im, strlen (old), 0);
    zwp_input_method_v2_commit_string (self->im, text);
    im_commit (self);
    return;
  }
  for (glong i = g_utf8_strlen (old, -1); i > 0; i--)
    kk_wl_key (self, XKB_KEY_BackSpace, 0);
  kk_wl_text (self, text, TRUE);
}

/* Clipboard */

typedef struct {
  KkWl    *wl;
  GString *text;
  guint8   buf[4096];
} ClipRead;

static void
clip_read_free (ClipRead *read)
{
  explicit_bzero (read->text->str, read->text->len);
  explicit_bzero (read->buf, sizeof read->buf);
  g_string_free (read->text, TRUE);
  g_free (read);
}

static void
on_clip_read (GObject *source, GAsyncResult *result, gpointer data)
{
  ClipRead *read = data;
  g_autoptr (GError) error = NULL;
  gssize n = g_input_stream_read_finish (G_INPUT_STREAM (source), result, &error);

  if (n > 0 && read->text->len + n <= CLIP_MAX) {
    g_string_append_len (read->text, (char *) read->buf, n);
    g_input_stream_read_async (G_INPUT_STREAM (source), read->buf, sizeof read->buf, G_PRIORITY_DEFAULT,
                               read->wl->clip_read, on_clip_read, read);
    return;
  }
  /* A cancelled read may outlive the keyboard, so touch read->wl only on success. */
  if (n == 0 && read->text->len == strlen (read->text->str) &&
      g_utf8_validate (read->text->str, read->text->len, NULL))
    read->wl->funcs.clip (read->text->str, read->wl->data);
  clip_read_free (read);
}

static void
on_offer_mime (void *data, struct ext_data_control_offer_v1 *offer, const char *mime)
{
  OfferInfo *info = data;

  if (g_str_equal (mime, UTF8_MIME))
    info->text = TRUE;
  else if (g_str_equal (mime, PASSWORD_MIME))
    info->secret = TRUE;
}

static const struct ext_data_control_offer_v1_listener offer_listener = { on_offer_mime };

static void
offer_free (struct ext_data_control_offer_v1 *offer)
{
  if (!offer)
    return;
  g_free (ext_data_control_offer_v1_get_user_data (offer));
  ext_data_control_offer_v1_destroy (offer);
}

static void
on_clip_offer (void *data, struct ext_data_control_device_v1 *device, struct ext_data_control_offer_v1 *offer)
{
  ext_data_control_offer_v1_add_listener (offer, &offer_listener, g_new0 (OfferInfo, 1));
}

static void
on_clip_selection (void *data, struct ext_data_control_device_v1 *device, struct ext_data_control_offer_v1 *offer)
{
  KkWl *self = data;
  OfferInfo *info = offer ? ext_data_control_offer_v1_get_user_data (offer) : NULL;
  int fds[2];

  g_cancellable_cancel (self->clip_read);
  g_clear_object (&self->clip_read);
  if (info && info->text && !info->secret && g_unix_open_pipe (fds, O_CLOEXEC | O_NONBLOCK, NULL)) {
    g_autoptr (GInputStream) stream = g_unix_input_stream_new (fds[0], TRUE);
    ClipRead *read = g_new0 (ClipRead, 1);

    ext_data_control_offer_v1_receive (offer, UTF8_MIME, fds[1]);
    wl_display_flush (self->display);
    close (fds[1]);
    read->wl = self;
    read->text = g_string_new (NULL);
    self->clip_read = g_cancellable_new ();
    g_input_stream_read_async (stream, read->buf, sizeof read->buf, G_PRIORITY_DEFAULT,
                               self->clip_read, on_clip_read, read);
  }
  offer_free (offer);
}

static void
on_clip_finished (void *data, struct ext_data_control_device_v1 *device)
{
  KkWl *self = data;

  g_clear_pointer (&self->clip_device, ext_data_control_device_v1_destroy);
}

static void
on_clip_primary (void *data, struct ext_data_control_device_v1 *device, struct ext_data_control_offer_v1 *offer)
{
  offer_free (offer);
}

static const struct ext_data_control_device_v1_listener clip_listener = {
  .data_offer = on_clip_offer,
  .selection = on_clip_selection,
  .finished = on_clip_finished,
  .primary_selection = on_clip_primary,
};

static void
on_clip_written (GObject *stream, GAsyncResult *result, gpointer bytes)
{
  g_output_stream_write_all_finish (G_OUTPUT_STREAM (stream), result, NULL, NULL);
  g_bytes_unref (bytes);
}

static void
clear_active_source (KkWl *self)
{
  if (self->active_clip) {
    explicit_bzero (self->active_clip, strlen (self->active_clip));
    g_clear_pointer (&self->active_clip, g_free);
  }
  g_clear_pointer (&self->active_source, ext_data_control_source_v1_destroy);
}

static void
on_source_send (void *data, struct ext_data_control_source_v1 *source, const char *mime, int32_t fd)
{
  KkWl *self = data;
  g_autoptr (GOutputStream) stream = NULL;
  GBytes *bytes;

  if (source != self->active_source || !self->active_clip) {
    close (fd);
    return;
  }
  bytes = g_bytes_new (self->active_clip, strlen (self->active_clip));
  g_unix_set_fd_nonblocking (fd, TRUE, NULL);
  stream = g_unix_output_stream_new (fd, TRUE);
  g_output_stream_write_all_async (stream, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes),
                                   G_PRIORITY_DEFAULT, NULL, on_clip_written, bytes);
}

static void
on_source_cancelled (void *data, struct ext_data_control_source_v1 *source)
{
  KkWl *self = data;

  if (source == self->active_source)
    clear_active_source (self);
  else
    ext_data_control_source_v1_destroy (source);
}

static const struct ext_data_control_source_v1_listener source_listener = { on_source_send, on_source_cancelled };

void
kk_wl_copy (KkWl *self, const char *text)
{
  if (!self->clip_device)
    return;
  clear_active_source (self);
  self->active_clip = g_strdup (text);
  self->active_source = ext_data_control_manager_v1_create_data_source (self->clip_manager);
  ext_data_control_source_v1_add_listener (self->active_source, &source_listener, self);
  ext_data_control_source_v1_offer (self->active_source, UTF8_MIME);
  ext_data_control_source_v1_offer (self->active_source, "text/plain");
  ext_data_control_source_v1_offer (self->active_source, "UTF8_STRING");
  ext_data_control_device_v1_set_selection (self->clip_device, self->active_source);
  wl_display_flush (self->display);
}

void
kk_wl_clear_selection (KkWl *self)
{
  if (!self)
    return;
  g_cancellable_cancel (self->clip_read);
  g_clear_object (&self->clip_read);
  if (self->clip_device) {
    ext_data_control_device_v1_set_selection (self->clip_device, NULL);
    wl_display_flush (self->display);
  }
  clear_active_source (self);
}

/* Active app */

static void
report_app (KkWl *self)
{
  for (guint i = 0; i < self->toplevels->len; i++) {
    Toplevel *top = g_ptr_array_index (self->toplevels, i);
    if (top->activated) {
      self->funcs.app (top->app_id ? top->app_id : "", self->data);
      return;
    }
  }
  self->funcs.app ("", self->data);
}

static void
toplevel_free (gpointer data)
{
  Toplevel *top = data;

  g_clear_pointer (&top->handle, zwlr_foreign_toplevel_handle_v1_destroy);
  g_clear_pointer (&top->kwin, org_kde_plasma_window_destroy);
  g_free (top->app_id);
  g_free (top);
}

static void on_top_title (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle, const char *title) { }
static void on_top_output (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle, struct wl_output *output) { }

static void
on_top_app_id (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle, const char *app_id)
{
  Toplevel *top = data;

  g_set_str (&top->app_id, app_id);
}

static void
on_top_state (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle, struct wl_array *state)
{
  Toplevel *top = data;
  uint32_t *value;

  top->activated = FALSE;
  wl_array_for_each (value, state)
    if (*value == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)
      top->activated = TRUE;
}

static void
on_top_done (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle)
{
  report_app (((Toplevel *) data)->wl);
}

static void
on_top_closed (void *data, struct zwlr_foreign_toplevel_handle_v1 *handle)
{
  KkWl *self = ((Toplevel *) data)->wl;

  g_ptr_array_remove (self->toplevels, data);
  report_app (self);
}

static const struct zwlr_foreign_toplevel_handle_v1_listener top_listener = {
  .title = on_top_title,
  .app_id = on_top_app_id,
  .output_enter = on_top_output,
  .output_leave = on_top_output,
  .state = on_top_state,
  .done = on_top_done,
  .closed = on_top_closed,
};

static void
on_toplevel (void *data, struct zwlr_foreign_toplevel_manager_v1 *manager, struct zwlr_foreign_toplevel_handle_v1 *handle)
{
  Toplevel *top = g_new0 (Toplevel, 1);

  top->wl = data;
  top->handle = handle;
  g_ptr_array_add (top->wl->toplevels, top);
  zwlr_foreign_toplevel_handle_v1_add_listener (handle, &top_listener, top);
}

static void
on_toplevels_finished (void *data, struct zwlr_foreign_toplevel_manager_v1 *manager)
{
}

static const struct zwlr_foreign_toplevel_manager_v1_listener toplevels_listener = { on_toplevel, on_toplevels_finished };

/* The same for KWin, which gives this only to programs whose .desktop file asks for it */

static void on_kwin_string (void *data, struct org_kde_plasma_window *window, const char *value) { }
static void on_kwin_desktop (void *data, struct org_kde_plasma_window *window, int32_t number) { }
static void on_kwin_nothing (void *data, struct org_kde_plasma_window *window) { }
static void on_kwin_parent (void *data, struct org_kde_plasma_window *window, struct org_kde_plasma_window *parent) { }
static void on_kwin_pid (void *data, struct org_kde_plasma_window *window, uint32_t pid) { }
static void on_kwin_menu (void *data, struct org_kde_plasma_window *window, const char *name, const char *path) { }
static void
on_kwin_geometry (void *data, struct org_kde_plasma_window *window, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
}

static void
on_kwin_app_id (void *data, struct org_kde_plasma_window *window, const char *app_id)
{
  Toplevel *top = data;

  g_set_str (&top->app_id, app_id);
  if (top->activated)
    report_app (top->wl);
}

static void
on_kwin_state (void *data, struct org_kde_plasma_window *window, uint32_t flags)
{
  Toplevel *top = data;
  gboolean activated = (flags & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE) != 0;

  if (top->activated == activated)
    return;
  top->activated = activated;
  report_app (top->wl);
}

static void
on_kwin_unmapped (void *data, struct org_kde_plasma_window *window)
{
  KkWl *self = ((Toplevel *) data)->wl;

  g_ptr_array_remove (self->toplevels, data);
  report_app (self);
}

/* Every event up to KWIN_WINDOWS_VERSION needs a handler. */
#define KWIN_WINDOWS_VERSION 23
static const struct org_kde_plasma_window_listener kwin_window_listener = {
  .title_changed = on_kwin_string,
  .app_id_changed = on_kwin_app_id,
  .state_changed = on_kwin_state,
  .virtual_desktop_changed = on_kwin_desktop,
  .themed_icon_name_changed = on_kwin_string,
  .unmapped = on_kwin_unmapped,
  .initial_state = on_kwin_nothing,
  .parent_window = on_kwin_parent,
  .geometry = on_kwin_geometry,
  .icon_changed = on_kwin_nothing,
  .pid_changed = on_kwin_pid,
  .virtual_desktop_entered = on_kwin_string,
  .virtual_desktop_left = on_kwin_string,
  .application_menu = on_kwin_menu,
  .activity_entered = on_kwin_string,
  .activity_left = on_kwin_string,
  .resource_name_changed = on_kwin_string,
  .client_geometry = on_kwin_geometry,
  .mapped = on_kwin_nothing,
  .resource_class_changed = on_kwin_string,
};

static void on_kwin_show_desktop (void *data, struct org_kde_plasma_window_management *manager, uint32_t state) { }
static void on_kwin_order (void *data, struct org_kde_plasma_window_management *manager, struct wl_array *ids) { }
static void on_kwin_order_uuid (void *data, struct org_kde_plasma_window_management *manager, const char *uuids) { }

static void on_kwin_order_2 (void *data, struct org_kde_plasma_window_management *manager) { }
static void on_kwin_old_window (void *data, struct org_kde_plasma_window_management *manager, uint32_t id) { }

static void
on_kwin_window (void *data, struct org_kde_plasma_window_management *manager, uint32_t id, const char *uuid)
{
  Toplevel *top = g_new0 (Toplevel, 1);

  top->wl = data;
  top->kwin = org_kde_plasma_window_management_get_window_by_uuid (manager, uuid);
  g_ptr_array_add (top->wl->toplevels, top);
  org_kde_plasma_window_add_listener (top->kwin, &kwin_window_listener, top);
}

static const struct org_kde_plasma_window_management_listener kwin_windows_listener = {
  .show_desktop_changed = on_kwin_show_desktop,
  .window = on_kwin_old_window,
  .window_with_uuid = on_kwin_window,
  .stacking_order_changed_2 = on_kwin_order_2,
  .stacking_order_changed = on_kwin_order,
  .stacking_order_uuid_changed = on_kwin_order_uuid,
};

/* Setup */

static void
on_global (void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
  KkWl *self = data;

  if (g_str_equal (interface, zwp_input_method_manager_v2_interface.name))
    self->im_manager = wl_registry_bind (registry, name, &zwp_input_method_manager_v2_interface, 1);
  else if (g_str_equal (interface, zwp_virtual_keyboard_manager_v1_interface.name))
    self->vk_manager = wl_registry_bind (registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
  else if (g_str_equal (interface, zwp_input_method_v1_interface.name))
    self->im1_name = name;
  else if (g_str_equal (interface, ext_data_control_manager_v1_interface.name))
    self->clip_manager = wl_registry_bind (registry, name, &ext_data_control_manager_v1_interface, 1);
  else if (g_str_equal (interface, zwlr_foreign_toplevel_manager_v1_interface.name)) {
    self->toplevel_manager = wl_registry_bind (registry, name, &zwlr_foreign_toplevel_manager_v1_interface, 1);
    zwlr_foreign_toplevel_manager_v1_add_listener (self->toplevel_manager, &toplevels_listener, self);
  } else if (g_str_equal (interface, org_kde_plasma_window_management_interface.name) &&
             version >= ORG_KDE_PLASMA_WINDOW_MANAGEMENT_WINDOW_WITH_UUID_SINCE_VERSION) {
    self->kwin_windows = wl_registry_bind (registry, name, &org_kde_plasma_window_management_interface,
                                           MIN (version, KWIN_WINDOWS_VERSION));
    org_kde_plasma_window_management_add_listener (self->kwin_windows, &kwin_windows_listener, self);
  }
}

static void
on_global_remove (void *data, struct wl_registry *registry, uint32_t name)
{
}

static const struct wl_registry_listener registry_listener = { on_global, on_global_remove };

KkWl *
kk_wl_new (GdkDisplay *display, const KkWlFuncs *funcs, gpointer data, GError **error)
{
  KkWl *self = g_new0 (KkWl, 1);

  self->funcs = *funcs;
  self->data = data;
  self->display = gdk_wayland_display_get_wl_display (display);
  self->seat = gdk_wayland_seat_get_wl_seat (gdk_display_get_default_seat (display));
  self->toplevels = g_ptr_array_new_with_free_func (toplevel_free);
  field_clear (&self->now);
  field_clear (&self->next);

  self->registry = wl_display_get_registry (self->display);
  wl_registry_add_listener (self->registry, &registry_listener, self);
  wl_display_roundtrip (self->display);

  gboolean have_v2 = self->im_manager && self->vk_manager;
  gboolean have_v1 = self->im1_name != 0;

  if (!have_v2 && !have_v1) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Missing on this screen: %s",
                 !self->im_manager && !self->vk_manager ? "input-method-v2 or input-method-v1"
                 : !self->im_manager ? "input-method-v2" : "virtual-keyboard-v1");
    kk_wl_free (self);
    return NULL;
  }
  if (!load_us_keymap (self)) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Missing on this screen: US keymap");
    kk_wl_free (self);
    return NULL;
  }
  if (have_v2) {
    self->vk = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard (self->vk_manager, self->seat);
    send_keymap (self, self->us_keymap);
    self->im = zwp_input_method_manager_v2_get_input_method (self->im_manager, self->seat);
    zwp_input_method_v2_add_listener (self->im, &im_listener, self);
  } else {
    self->im1 = wl_registry_bind (self->registry, self->im1_name, &zwp_input_method_v1_interface, 1);
    zwp_input_method_v1_add_listener (self->im1, &im1_listener, self);
  }
  if (self->clip_manager) {
    self->clip_device = ext_data_control_manager_v1_get_data_device (self->clip_manager, self->seat);
    ext_data_control_device_v1_add_listener (self->clip_device, &clip_listener, self);
  }
  return self;
}

void
kk_wl_free (KkWl *self)
{
  if (!self)
    return;
  kk_wl_clear_selection (self);
  g_clear_pointer (&self->im1_ctx, zwp_input_method_context_v1_destroy);
  g_clear_pointer (&self->im1, zwp_input_method_v1_destroy);
  g_clear_pointer (&self->im, zwp_input_method_v2_destroy);
  g_clear_pointer (&self->im_manager, zwp_input_method_manager_v2_destroy);
  g_clear_pointer (&self->vk, zwp_virtual_keyboard_v1_destroy);
  g_clear_pointer (&self->vk_manager, zwp_virtual_keyboard_manager_v1_destroy);
  g_clear_pointer (&self->clip_device, ext_data_control_device_v1_destroy);
  g_clear_pointer (&self->clip_manager, ext_data_control_manager_v1_destroy);
  g_ptr_array_unref (self->toplevels);
  g_clear_pointer (&self->toplevel_manager, zwlr_foreign_toplevel_manager_v1_destroy);
  g_clear_pointer (&self->kwin_windows, org_kde_plasma_window_management_destroy);
  g_clear_pointer (&self->registry, wl_registry_destroy);
  g_clear_pointer (&self->spots, g_hash_table_unref);
  g_clear_pointer (&self->xkb, xkb_context_unref);
  free (self->us_keymap);
  g_free (self->now.before);
  g_free (self->now.selection);
  g_free (self->next.before);
  g_free (self->next.selection);
  g_free (self);
}
