/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-clips.h"
#include <string.h>

struct _KkClips {
  GPtrArray *items; /* newest first */
  guint      max;
  KkTtl      ttl;
  KkClock    clock;
  gpointer   clock_data;
};

static const struct { const char *label; gint64 us; } TTLS[KK_N_TTLS] = {
  { "1 min", 60 * G_USEC_PER_SEC },
  { "5 min", 300 * G_USEC_PER_SEC },
  { "15 min", 900 * G_USEC_PER_SEC },
  { "Until lock", 0 },
};

static void
wipe (char *text)
{
  if (text)
    explicit_bzero (text, strlen (text));
  g_free (text);
}

static void
clip_free (gpointer data)
{
  KkClip *clip = data;

  wipe (clip->text);
  g_free (clip);
}

static gint64
now (KkClips *self)
{
  return self->clock ? self->clock (self->clock_data) : g_get_monotonic_time ();
}

static void
expire (KkClips *self)
{
  gint64 limit = TTLS[self->ttl].us, time = now (self);

  for (guint i = self->items->len; limit && i-- > 0;) {
    KkClip *clip = g_ptr_array_index (self->items, i);
    if (!clip->pinned && time - clip->created >= limit)
      g_ptr_array_remove_index (self->items, i);
  }
}

static int
find (KkClips *self, const char *text)
{
  for (guint i = 0; i < self->items->len; i++)
    if (g_str_equal (((KkClip *) g_ptr_array_index (self->items, i))->text, text))
      return i;
  return -1;
}

KkClips *
kk_clips_new (guint max, KkTtl ttl, KkClock clock, gpointer clock_data)
{
  KkClips *self = g_new0 (KkClips, 1);

  self->items = g_ptr_array_new_with_free_func (clip_free);
  self->max = max;
  self->ttl = ttl < KK_N_TTLS ? ttl : KK_TTL_5M;
  self->clock = clock;
  self->clock_data = clock_data;
  return self;
}

void
kk_clips_free (KkClips *self)
{
  g_ptr_array_unref (self->items);
  g_free (self);
}

void
kk_clips_offer (KkClips *self, const char *text)
{
  g_autofree char *trimmed = g_strstrip (g_strdup (text));
  KkClip *clip;
  int old;

  if (!*trimmed)
    return;
  expire (self);
  clip = g_new0 (KkClip, 1);
  clip->text = g_strdup (text);
  clip->created = now (self);
  old = find (self, text);
  if (old >= 0) {
    clip->pinned = ((KkClip *) g_ptr_array_index (self->items, old))->pinned;
    g_ptr_array_remove_index (self->items, old);
  }
  g_ptr_array_insert (self->items, 0, clip);
  while (self->items->len > self->max) {
    guint drop = self->items->len - 1;
    for (guint i = self->items->len; i-- > 0;)
      if (!((KkClip *) g_ptr_array_index (self->items, i))->pinned) {
        drop = i;
        break;
      }
    g_ptr_array_remove_index (self->items, drop);
  }
}

gboolean
kk_clips_toggle_pin (KkClips *self, const char *text)
{
  KkClip *clip;
  int i;

  expire (self);
  i = find (self, text);
  if (i < 0)
    return FALSE;
  clip = g_ptr_array_index (self->items, i);
  return clip->pinned = !clip->pinned;
}

gboolean
kk_clips_remove (KkClips *self, const char *text)
{
  int i;

  expire (self);
  i = find (self, text);
  if (i < 0)
    return FALSE;
  g_ptr_array_remove_index (self->items, i);
  return TRUE;
}

void
kk_clips_clear (KkClips *self)
{
  g_ptr_array_set_size (self->items, 0);
}

KkTtl
kk_clips_get_ttl (KkClips *self)
{
  return self->ttl;
}

void
kk_clips_set_ttl (KkClips *self, KkTtl ttl)
{
  self->ttl = ttl < KK_N_TTLS ? ttl : KK_TTL_5M;
  expire (self);
}

GPtrArray *
kk_clips_list (KkClips *self, KkClipFilter filter)
{
  GPtrArray *out = g_ptr_array_new ();

  expire (self);
  for (int pinned = 1; pinned >= 0; pinned--)
    for (guint i = 0; i < self->items->len; i++) {
      KkClip *clip = g_ptr_array_index (self->items, i);
      if (!!clip->pinned != pinned ||
          (filter == KK_CLIPS_URLS && !kk_text_is_url (clip->text)) ||
          (filter == KK_CLIPS_CODE && !kk_text_is_code (clip->text)) ||
          (filter == KK_CLIPS_PINNED && !clip->pinned))
        continue;
      g_ptr_array_add (out, clip);
    }
  return out;
}

gint64
kk_clips_next_expiry_ms (KkClips *self)
{
  gint64 limit = TTLS[self->ttl].us;

  expire (self);
  for (guint i = self->items->len; limit && i-- > 0;) {
    KkClip *clip = g_ptr_array_index (self->items, i);
    if (!clip->pinned)
      return MAX (1, (limit - (now (self) - clip->created)) / 1000 + 1);
  }
  return -1;
}

char *
kk_clips_format_expiry (KkClips *self)
{
  gint64 ms = kk_clips_next_expiry_ms (self);

  if (ms < 0)
    return self->items->len ? g_strdup ("Kept until lock") : NULL;
  gint64 secs = MAX (1, (ms + 999) / 1000);
  if (secs < 60)
    return g_strdup_printf ("Next wipe: %" G_GINT64_FORMAT "s", secs);
  return g_strdup_printf ("Next wipe: %" G_GINT64_FORMAT "m %02" G_GINT64_FORMAT "s", secs / 60, secs % 60);
}

const char *
kk_ttl_label (KkTtl ttl)
{
  return TTLS[ttl % KK_N_TTLS].label;
}

const char *
kk_clip_filter_label (KkClipFilter filter)
{
  static const char *labels[] = { "All", "URLs", "Code", "Pinned" };
  return labels[filter % KK_N_CLIP_FILTERS];
}

gboolean
kk_text_is_url (const char *text)
{
  return g_regex_match_simple ("(?:https?|ftp|ssh)://\\S+|www\\.[a-z0-9.-]+\\.[a-z]{2,}\\S*", text,
                               G_REGEX_CASELESS, 0);
}

gboolean
kk_text_is_code (const char *text)
{
  static const char *tokens[] = {
    "{", "}", ";", "=>", "->", "::", "#!/", "|", "`",
    "sudo ", "git ", "ssh ", "curl ", "docker ", "kubectl ", "adb ",
    "select ", "insert ", "update ", "delete ",
    "def ", "fun ", "class ", "import ", "const ", "let ", "var ", "val ",
  };
  g_autofree char *lower = g_strstrip (g_utf8_strdown (text, -1));

  for (guint i = 0; i < G_N_ELEMENTS (tokens); i++)
    if (strstr (lower, tokens[i]))
      return TRUE;
  return lower[0] == '/' && !strchr (lower, ' ');
}

char *
kk_text_single_line (const char *text)
{
  g_autoptr (GRegex) breaks = g_regex_new ("\\s*[\\r\\n]\\s*", 0, 0, NULL);
  char *out = g_regex_replace_literal (breaks, text, -1, 0, " ", 0, NULL);

  return out ? g_strstrip (out) : g_strdup (text);
}
