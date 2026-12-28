/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Kaeru keyboard for Phosh: window, settings, D-Bus, and what a key press does. */
#include "kk-app.h"
#include "kk-config.h"
#include <gtk-layer-shell.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#ifdef HAVE_LIBFEEDBACK
#define LIBFEEDBACK_USE_UNSTABLE_API
#include <libfeedback.h>
#endif
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define OSK_NAME "sm.puri.OSK0"
#define OSK_PATH "/sm/puri/OSK0"
#define HIDE_DELAY_MS 120 /* moving between two text fields must not make the keyboard jump */

static const char OSK_XML[] =
  "<node><interface name='sm.puri.OSK0'>"
  "<method name='SetVisible'><arg type='b' name='visible' direction='in'/></method>"
  "<property type='b' name='Visible' access='read'/>"
  "</interface></node>";

static const char *PANEL_CHIPS[KK_N_PANELS] = {
  [KK_PANEL_KAERU] = "Kaeru", [KK_PANEL_CLIP] = "Clip", [KK_PANEL_CMD] = "Cmd",
  [KK_PANEL_TOOLS] = "Tools", [KK_PANEL_EDIT] = "Edit", [KK_PANEL_SETTINGS] = "⚙",
};

/* Settings */

static void
load_settings (KkApp *app)
{
  g_autofree char *path = g_build_filename (app->config_dir, "settings.ini", NULL);
  struct { const char *key; gboolean *value; gboolean fallback; } flags[] = {
    { "vibrate", &app->settings.vibrate, TRUE },
    { "number-row", &app->settings.number_row, TRUE },
    { "suggestions", &app->settings.suggestions, TRUE },
    { "auto-capitals", &app->settings.auto_caps, TRUE },
    { "clip-previews", &app->settings.clip_previews, FALSE },
  };
  struct { const char *key; int *value, fallback, min, max; } numbers[] = {
    { "height", &app->settings.height, 100, 60, 140 },
    { "clip-expiry", &app->settings.ttl, KK_TTL_5M, 0, KK_N_TTLS - 1 },
    { "terminal-profile", &app->settings.profile, KK_PROFILE_SHELL, 0, KK_N_PROFILES - 1 },
  };

  app->config = g_key_file_new ();
  g_key_file_load_from_file (app->config, path, G_KEY_FILE_NONE, NULL);
  for (guint i = 0; i < G_N_ELEMENTS (flags); i++) {
    g_autoptr (GError) error = NULL;
    gboolean value = g_key_file_get_boolean (app->config, "keyboard", flags[i].key, &error);
    *flags[i].value = error ? flags[i].fallback : value;
  }
  for (guint i = 0; i < G_N_ELEMENTS (numbers); i++) {
    g_autoptr (GError) error = NULL;
    int value = g_key_file_get_integer (app->config, "keyboard", numbers[i].key, &error);
    *numbers[i].value = error || value < numbers[i].min || value > numbers[i].max ? numbers[i].fallback : value;
  }
}

static void
write_private (KkApp *app, const char *name, const char *text)
{
  g_autofree char *path = g_build_filename (app->config_dir, name, NULL);
  g_autoptr (GError) error = NULL;

  g_mkdir_with_parents (app->config_dir, 0700);
  if (!g_file_set_contents_full (path, text, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error))
    g_warning ("Could not save %s: %s", path, error->message);
}

static void
watch_monitor (KkApp *app);

void
kk_app_apply_height (KkApp *app)
{
  GdkMonitor *monitor = gdk_display_get_monitor (gdk_display_get_default (), 0);
  GdkRectangle screen = { 0 };
  double factor = app->settings.height / 100.0;

  if (monitor)
    gdk_monitor_get_geometry (monitor, &screen);
  if (screen.width > screen.height && screen.height > 0) {
    /* Sideways: scale down and cap total keyboard height <= 48% of screen height. */
    double base = 40.0 + (app->settings.number_row ? 44.0 : 0.0) + 4.0 * 52.0;
    double max_rows = 0.48 * screen.height - 48.0; /* reserve toolbar (~38) + bottom pad (10) */
    factor *= 0.72;
    if (max_rows > 0 && base * factor > max_rows)
      factor = max_rows / base;
  }
  kk_view_set_height (app->view, factor);
}

static void
on_screen_changed (KkApp *app)
{
  watch_monitor (app);
  kk_app_apply_height (app);
}

static void
watch_monitor (KkApp *app)
{
  GdkMonitor *monitor = gdk_display_get_monitor (gdk_display_get_default (), 0);

  if (monitor == app->monitor)
    return;
  if (app->monitor && app->monitor_sig)
    g_signal_handler_disconnect (app->monitor, app->monitor_sig);
  g_clear_object (&app->monitor);
  app->monitor_sig = 0;
  if (monitor) {
    app->monitor = g_object_ref (monitor);
    app->monitor_sig = g_signal_connect_swapped (monitor, "notify::geometry", G_CALLBACK (kk_app_apply_height), app);
  }
}

void
kk_app_save_settings (KkApp *app)
{
  g_autofree char *text = NULL;

  g_key_file_set_boolean (app->config, "keyboard", "vibrate", app->settings.vibrate);
  g_key_file_set_boolean (app->config, "keyboard", "number-row", app->settings.number_row);
  g_key_file_set_boolean (app->config, "keyboard", "suggestions", app->settings.suggestions);
  g_key_file_set_boolean (app->config, "keyboard", "auto-capitals", app->settings.auto_caps);
  g_key_file_set_boolean (app->config, "keyboard", "clip-previews", app->settings.clip_previews);
  g_key_file_set_integer (app->config, "keyboard", "height", app->settings.height);
  g_key_file_set_integer (app->config, "keyboard", "clip-expiry", app->settings.ttl);
  g_key_file_set_integer (app->config, "keyboard", "terminal-profile", app->settings.profile);
  text = g_key_file_to_data (app->config, NULL, NULL);
  write_private (app, "settings.ini", text);
}

void
kk_app_save_snips (KkApp *app)
{
  g_autofree char *text = kk_user_snips_encode (app->snips);

  write_private (app, "snippets.tsv", text);
}

/* Text state */

gboolean
kk_app_field_is_private (KkApp *app)
{
  const KkField *field = kk_wl_field (app->wl);

  return field->purpose == KK_PURPOSE_PASSWORD || field->purpose == KK_PURPOSE_PIN ||
         (field->hint & (KK_HINT_HIDDEN | KK_HINT_SENSITIVE));
}

static gboolean
is_plain_text (KkApp *app)
{
  const KkField *field = kk_wl_field (app->wl);

  return field->active && !app->terminal && !kk_app_field_is_private (app) &&
         (field->purpose == KK_PURPOSE_NORMAL || field->purpose == KK_PURPOSE_NAME);
}

void
kk_app_update_typing (KkApp *app)
{
  g_auto (GStrv) words = NULL;
  gboolean plain = is_plain_text (app), capital = FALSE;

  if (plain && app->words && app->settings.suggestions)
    words = kk_words_suggest (app->words, kk_words_tail (app->before->str), KK_SUGGESTIONS);
  kk_view_set_suggestions (app->view, (const char *const *) words);

  if (plain && app->settings.auto_caps && !(kk_wl_field (app->wl)->hint & KK_HINT_LOWERCASE)) {
    const char *text = app->before->str, *end = text + app->before->len;
    gboolean gap = end == text;
    while (end > text && g_ascii_isspace (end[-1])) {
      gap = TRUE;
      end--;
    }
    capital = gap && (end == text || strchr (".!?", end[-1]));
  }
  kk_view_set_auto_shift (app->view, capital);
}

static void
forget_before (KkApp *app)
{
  explicit_bzero (app->before->str, app->before->len);
  g_string_truncate (app->before, 0);
  app->auto_space = FALSE;
}

/* Keys */

void
kk_app_buzz (KkApp *app)
{
#ifdef HAVE_LIBFEEDBACK
  g_autoptr (LfbEvent) event = NULL;

  if (!app->settings.vibrate || !app->feedback)
    return;
  event = lfb_event_new ("button-pressed");
  lfb_event_trigger_feedback_async (event, NULL, NULL, NULL);
#endif
}

static void
on_text (const char *text, gpointer data)
{
  KkApp *app = data;

  if (app->auto_space && strchr (".,!?;:", *text) && g_str_has_suffix (app->before->str, " ")) {
    /* "word ." becomes "word." */
    kk_wl_replace (app->wl, " ", text);
    g_string_truncate (app->before, app->before->len - 1);
  } else {
    kk_wl_text (app->wl, text, app->terminal);
  }
  app->auto_space = FALSE;
  if (!kk_app_field_is_private (app))
    g_string_append (app->before, text);
  kk_app_update_typing (app);
}

static void
on_key (guint keysym, guint mods, gpointer data)
{
  KkApp *app = data;

  kk_wl_key (app->wl, keysym, mods);
  app->auto_space = FALSE;
  if (keysym == XKB_KEY_BackSpace && !mods && app->before->len)
    g_string_truncate (app->before, g_utf8_prev_char (app->before->str + app->before->len) - app->before->str);
  else if (keysym == XKB_KEY_Return && !mods)
    g_string_append_c (app->before, '\n');
  else if (keysym != XKB_KEY_BackSpace)
    forget_before (app);
  kk_app_update_typing (app);
}

static void
on_suggestion (const char *word, gpointer data)
{
  KkApp *app = data;
  g_autofree char *typed = g_strdup (kk_words_tail (app->before->str));
  g_autofree char *text = g_strconcat (word, " ", NULL);

  kk_wl_replace (app->wl, typed, text);
  g_string_truncate (app->before, app->before->len - strlen (typed));
  g_string_append (app->before, text);
  app->auto_space = TRUE;
  kk_app_update_typing (app);
}

static void on_emoji_key (gpointer data) { kk_app_show_panel (data, KK_PANEL_EMOJI); }
static void on_buzz (gpointer data) { kk_app_buzz (data); }

void
kk_app_paste (KkApp *app, const char *text)
{
  if (app->terminal && strchr (text, '\n')) {
    /* As a real paste, so the shell waits for Enter instead of running each line. */
    if (app->ignore_clip) {
      explicit_bzero (app->ignore_clip, strlen (app->ignore_clip));
      g_free (app->ignore_clip);
    }
    app->ignore_clip = g_strdup (text);
    kk_wl_copy (app->wl, text);
    kk_wl_key (app->wl, 'v', KK_CTRL | KK_SHIFT);
  } else {
    kk_wl_text (app->wl, text, app->terminal);
  }
  if (!kk_app_field_is_private (app))
    g_string_append (app->before, text);
  app->auto_space = FALSE;
  kk_app_update_typing (app);
}

void
kk_app_insert (KkApp *app, const char *text)
{
  kk_app_show_panel (app, KK_PANEL_NONE);
  kk_app_paste (app, text);
}

/* Toolbar and panels */

static void
set_class (GtkWidget *widget, const char *class, gboolean on)
{
  GtkStyleContext *context = gtk_widget_get_style_context (widget);

  if (on)
    gtk_style_context_add_class (context, class);
  else
    gtk_style_context_remove_class (context, class);
}

static void
destroy_child (GtkWidget *child, gpointer data)
{
  gtk_widget_destroy (child);
}

void
kk_app_show_panel (KkApp *app, KkPanel panel)
{
  if (app->locked)
    panel = KK_PANEL_NONE;
  for (int i = 0; i < KK_N_PANELS; i++)
    if (app->chips[i])
      set_class (app->chips[i], "on", i == (int) panel);
  if (app->panel_box) {
    gtk_widget_hide (app->panel_box);
    gtk_container_foreach (GTK_CONTAINER (app->panel_box), destroy_child, NULL);
  }
  if (panel != KK_PANEL_NONE) {
    GtkWidget *scroll = gtk_stack_get_child_by_name (GTK_STACK (app->stack), "panel");
    if (panel != app->panel)
      gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scroll)), 0);
    kk_panel_fill (app, panel, app->panel_box);
    gtk_widget_show_all (app->panel_box);
  } else {
    kk_panel_forget ();
  }
  app->panel = panel;
  gtk_stack_set_visible_child_name (GTK_STACK (app->stack), panel == KK_PANEL_NONE ? "keys" : "panel");
}

static void
on_panel_chip (GtkWidget *chip, KkApp *app)
{
  KkPanel panel = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "panel"));

  kk_app_show_panel (app, panel == app->panel ? KK_PANEL_NONE : panel);
}

static KkTermChoice
term_choice (KkApp *app)
{
  int choice = *app->app_id ? g_key_file_get_integer (app->config, "terminal", app->app_id, NULL) : (int) app->session_term;

  return choice > KK_TERM_AUTO && choice < KK_N_TERM_CHOICES ? choice : KK_TERM_AUTO;
}

static gboolean
is_terminal_app (const char *app_id)
{
  static const char *names[] = {
    "org.gnome.console", "kgx", "org.gnome.terminal", "gnome-terminal", "org.gnome.ptyxis", "foot", "footclient",
    "alacritty", "kitty", "xterm", "uxterm", "qterminal", "xfce4-terminal", "org.kde.konsole", "konsole", "terminator",
    "com.mitchellh.ghostty", "org.wezfurlong.wezterm", "st", "st-256color", "urxvt", "tilix", "com.gexperts.tilix", NULL
  };
  g_autofree char *lower = g_ascii_strdown (app_id, -1);

  return g_strv_contains (names, lower);
}

void
kk_app_update_mode (KkApp *app)
{
  static const char *labels[] = { "Term:AUTO", "Term:ON", "Term:OFF" };
  const KkField *field = kk_wl_field (app->wl);
  KkTermChoice choice = term_choice (app);

  if (choice != KK_TERM_AUTO)
    app->terminal = choice == KK_TERM_ON;
  else if (field->active) /* a search box inside a terminal app is not a terminal */
    app->terminal = field->purpose == KK_PURPOSE_TERMINAL ||
                    /* Konsole does not say its text field is a terminal */
                    (kk_wl_is_kwin (app->wl) && field->purpose == KK_PURPOSE_NORMAL && is_terminal_app (app->app_id));
  else
    app->terminal = is_terminal_app (app->app_id);
  gtk_button_set_label (GTK_BUTTON (app->chip_term), labels[choice]);
  gtk_button_set_label (GTK_BUTTON (app->chip_profile), kk_profile_badge (app->settings.profile));
  gtk_widget_set_visible (app->chip_profile, app->terminal);
  set_class (app->chip_term, "on", app->terminal);
  kk_view_set_terminal (app->view, app->terminal, app->settings.profile);
}

static void
on_term_chip (GtkWidget *chip, KkApp *app)
{
  KkTermChoice next = (term_choice (app) + 1) % KK_N_TERM_CHOICES;

  if (!*app->app_id) {
    app->session_term = next;
  } else {
    if (next == KK_TERM_AUTO)
      g_key_file_remove_key (app->config, "terminal", app->app_id, NULL);
    else
      g_key_file_set_integer (app->config, "terminal", app->app_id, next);
    kk_app_save_settings (app);
  }
  kk_app_update_mode (app);
  kk_app_update_typing (app);
}

static void
on_profile_chip (GtkWidget *chip, KkApp *app)
{
  app->settings.profile = kk_profile_next (app->settings.profile);
  kk_app_save_settings (app);
  kk_app_update_mode (app);
}

static GtkWidget *
toolbar_chip (KkApp *app, const char *label, GCallback callback)
{
  GtkWidget *chip = gtk_button_new_with_label (label);

  gtk_widget_set_can_focus (chip, FALSE);
  set_class (chip, "chip", TRUE);
  g_signal_connect_swapped (chip, "pressed", G_CALLBACK (kk_app_buzz), app);
  g_signal_connect (chip, "clicked", callback, app);
  return chip;
}

static void
build_window (KkApp *app)
{
  static const KkViewFuncs funcs = { on_text, on_key, on_suggestion, on_emoji_key, on_buzz };
  static const KkPanel after_term[] = { KK_PANEL_CLIP, KK_PANEL_CMD, KK_PANEL_TOOLS, KK_PANEL_EDIT };
  GtkWidget *overlay = gtk_overlay_new (), *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL), *popup;
  g_autoptr (GtkCssProvider) css = gtk_css_provider_new ();

  gtk_css_provider_load_from_resource (css, "/org/froggerpro/kaerukeyboard/style.css");
  gtk_style_context_add_provider_for_screen (gdk_screen_get_default (), GTK_STYLE_PROVIDER (css),
                                             GTK_STYLE_PROVIDER_PRIORITY_USER);

  app->view = kk_view_new (&funcs, app);
  app->toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  set_class (app->toolbar, "toolbar", TRUE);
  GtkWidget *strip_scroll = gtk_scrolled_window_new (NULL, NULL);
  GtkWidget *strip = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (strip_scroll), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (strip_scroll), FALSE);
  gtk_widget_set_hexpand (strip_scroll, TRUE);
  for (int i = 0; i < KK_N_PANELS; i++)
    if (PANEL_CHIPS[i]) {
      app->chips[i] = toolbar_chip (app, PANEL_CHIPS[i], G_CALLBACK (on_panel_chip));
      g_object_set_data (G_OBJECT (app->chips[i]), "panel", GINT_TO_POINTER (i));
    }
  app->chip_term = toolbar_chip (app, "Term:AUTO", G_CALLBACK (on_term_chip));
  app->chip_profile = toolbar_chip (app, "SH", G_CALLBACK (on_profile_chip));
  gtk_widget_set_no_show_all (app->chip_profile, TRUE);
  gtk_widget_show_all (gtk_bin_get_child (GTK_BIN (app->chip_profile)));

  gtk_box_pack_start (GTK_BOX (strip), app->chips[KK_PANEL_KAERU], FALSE, FALSE, 0);
  gtk_widget_set_no_show_all (app->chips[KK_PANEL_KAERU], !kk_panel_has_kaeru_apps ());
  gtk_box_pack_start (GTK_BOX (strip), app->chip_term, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (strip), app->chip_profile, FALSE, FALSE, 0);
  for (guint i = 0; i < G_N_ELEMENTS (after_term); i++)
    gtk_box_pack_start (GTK_BOX (strip), app->chips[after_term[i]], FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (strip_scroll), strip);
  gtk_box_pack_start (GTK_BOX (app->toolbar), strip_scroll, TRUE, TRUE, 0);
  set_class (app->chips[KK_PANEL_SETTINGS], "settings-chip", TRUE);
  gtk_box_pack_end (GTK_BOX (app->toolbar), app->chips[KK_PANEL_SETTINGS], FALSE, FALSE, 0);

  app->panel_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  set_class (app->panel_box, "panel", TRUE);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (scroll), FALSE);
  gtk_container_add (GTK_CONTAINER (scroll), app->panel_box);

  app->stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (app->stack), kk_view_keys (app->view), "keys");
  gtk_stack_add_named (GTK_STACK (app->stack), scroll, "panel");

  gtk_box_pack_start (GTK_BOX (box), app->toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), app->stack, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (overlay), box);
  popup = kk_view_popup (app->view);
  gtk_overlay_add_overlay (GTK_OVERLAY (overlay), popup);
  gtk_overlay_set_overlay_pass_through (GTK_OVERLAY (overlay), popup, TRUE);

  app->window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_layer_init_for_window (GTK_WINDOW (app->window));
  gtk_layer_set_namespace (GTK_WINDOW (app->window), "osk"); /* phoc keeps "osk" above the lock screen */
  gtk_layer_set_layer (GTK_WINDOW (app->window), GTK_LAYER_SHELL_LAYER_TOP);
  gtk_layer_set_anchor (GTK_WINDOW (app->window), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
  gtk_layer_set_anchor (GTK_WINDOW (app->window), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
  gtk_layer_set_anchor (GTK_WINDOW (app->window), GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
  gtk_layer_set_keyboard_mode (GTK_WINDOW (app->window), GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
  gtk_layer_auto_exclusive_zone_enable (GTK_WINDOW (app->window));
  gtk_container_add (GTK_CONTAINER (app->window), overlay);
  gtk_widget_show_all (overlay);
  kk_view_set_number_row (app->view, app->settings.number_row);
  on_screen_changed (app);
  g_signal_connect_swapped (gdk_screen_get_default (), "monitors-changed", G_CALLBACK (on_screen_changed), app);
  g_signal_connect_swapped (gdk_screen_get_default (), "size-changed", G_CALLBACK (on_screen_changed), app);
}

/* Showing and hiding */

static void
set_visible (KkApp *app, gboolean visible)
{
  g_clear_handle_id (&app->hide_timer, g_source_remove);
  if (app->visible == visible)
    return;
  app->visible = visible;
  if (!visible)
    kk_app_show_panel (app, KK_PANEL_NONE);
  gtk_widget_set_visible (app->window, visible);
  if (app->bus && app->osk_object) {
    GVariantBuilder changed;
    g_variant_builder_init (&changed, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add (&changed, "{sv}", "Visible", g_variant_new_boolean (visible));
    g_dbus_connection_emit_signal (app->bus, NULL, OSK_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                   g_variant_new ("(sa{sv}as)", OSK_NAME, &changed, NULL), NULL);
  }
}

static gboolean
on_hide_timer (gpointer data)
{
  KkApp *app = data;

  app->hide_timer = 0;
  set_visible (app, FALSE);
  return G_SOURCE_REMOVE;
}

static void
on_field (gboolean refocused, gpointer data)
{
  KkApp *app = data;
  const KkField *field = kk_wl_field (app->wl);

  if (!field->active) {
    forget_before (app);
    if (app->visible && !app->hide_timer)
      app->hide_timer = g_timeout_add (HIDE_DELAY_MS, on_hide_timer, app);
    kk_app_update_mode (app);
    kk_app_update_typing (app);
    return;
  }
  g_clear_handle_id (&app->hide_timer, g_source_remove);
  if (refocused) {
    forget_before (app);
    kk_view_reset (app->view, field->purpose >= KK_PURPOSE_DIGITS && field->purpose <= KK_PURPOSE_PHONE);
    if (kk_app_field_is_private (app) || app->panel == KK_PANEL_EMOJI)
      kk_app_show_panel (app, KK_PANEL_NONE);
  }
  if (field->has_surrounding && !kk_app_field_is_private (app) && !g_str_equal (app->before->str, field->before)) {
    gboolean space = app->auto_space && g_str_has_suffix (field->before, " ");
    g_string_assign (app->before, field->before);
    app->auto_space = space;
  }
  kk_app_update_mode (app);
  kk_app_update_typing (app);
  /* KWin only activates the keyboard the user chose; nothing in Plasma sets the GNOME switch. */
  if (refocused && (kk_wl_is_kwin (app->wl) || !app->a11y ||
                    g_settings_get_boolean (app->a11y, "screen-keyboard-enabled")))
    set_visible (app, TRUE);
}

static void
on_app (const char *app_id, gpointer data)
{
  KkApp *app = data;

  if (g_strcmp0 (app->app_id, app_id) == 0)
    return;
  g_set_str (&app->app_id, app_id);
  kk_app_update_mode (app);
  kk_app_update_typing (app);
}

/* Clipboard and lock */

static gboolean
on_expiry (gpointer data)
{
  KkApp *app = data;

  app->expiry_timer = 0;
  kk_app_clips_changed (app);
  if (app->panel == KK_PANEL_CLIP)
    kk_app_show_panel (app, KK_PANEL_CLIP);
  return G_SOURCE_REMOVE;
}

void
kk_app_clips_changed (KkApp *app)
{
  gint64 ms = kk_clips_next_expiry_ms (app->clips); /* also drops what has expired */

  g_clear_handle_id (&app->expiry_timer, g_source_remove);
  if (ms >= 0)
    app->expiry_timer = g_timeout_add (ms, on_expiry, app);
}

static void
on_clip (const char *text, gpointer data)
{
  KkApp *app = data;

  if (app->ignore_clip && g_str_equal (app->ignore_clip, text)) {
    explicit_bzero (app->ignore_clip, strlen (app->ignore_clip));
    g_clear_pointer (&app->ignore_clip, g_free);
    return;
  }
  if (app->locked || kk_app_field_is_private (app))
    return;
  kk_clips_offer (app->clips, text);
  kk_app_clips_changed (app);
  if (app->panel == KK_PANEL_CLIP)
    kk_app_show_panel (app, KK_PANEL_CLIP);
}

static void
set_locked (KkApp *app, gboolean locked)
{
  app->locked = locked;
  gtk_widget_set_visible (app->toolbar, !locked);
  if (!locked)
    return;
  if (app->ignore_clip) {
    explicit_bzero (app->ignore_clip, strlen (app->ignore_clip));
    g_clear_pointer (&app->ignore_clip, g_free);
  }
  kk_app_show_panel (app, KK_PANEL_NONE);
  kk_panel_forget ();
  kk_clips_clear (app->clips);
  kk_app_clips_changed (app);
  kk_wl_clear_selection (app->wl);
  forget_before (app);
}

static void
on_lock_signal (GDBusConnection *bus, const char *sender, const char *path, const char *interface,
                const char *signal, GVariant *parameters, gpointer data)
{
  gboolean locked;

  if (!g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(b)")))
    return;
  g_variant_get (parameters, "(b)", &locked);
  set_locked (data, locked);
}

static void
on_lock_state (GObject *bus, GAsyncResult *result, gpointer data)
{
  g_autoptr (GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (bus), result, NULL);

  if (reply)
    on_lock_signal (NULL, NULL, NULL, NULL, NULL, reply, data);
}

/* D-Bus */

static void
on_osk_call (GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *method,
             GVariant *parameters, GDBusMethodInvocation *call, gpointer data)
{
  gboolean visible;

  g_variant_get (parameters, "(b)", &visible);
  set_visible (data, visible);
  g_dbus_method_invocation_return_value (call, NULL);
}

static GVariant *
on_osk_property (GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *property,
                 GError **error, gpointer data)
{
  return g_variant_new_boolean (((KkApp *) data)->visible);
}

static void
on_bus (GDBusConnection *bus, const char *name, gpointer data)
{
  static const GDBusInterfaceVTable table = { .method_call = on_osk_call, .get_property = on_osk_property };
  KkApp *app = data;
  g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (OSK_XML, NULL);

  app->bus = g_object_ref (bus);
  app->osk_object = g_dbus_connection_register_object (bus, OSK_PATH, node->interfaces[0], &table, app, NULL, NULL);
  g_dbus_connection_signal_subscribe (bus, "org.gnome.ScreenSaver", "org.gnome.ScreenSaver", "ActiveChanged", NULL, NULL,
                                      G_DBUS_SIGNAL_FLAGS_NONE, on_lock_signal, app, NULL);
  g_dbus_connection_call (bus, "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver", "org.gnome.ScreenSaver", "GetActive",
                          NULL, G_VARIANT_TYPE ("(b)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, on_lock_state, app);
}

static void
on_name_lost (GDBusConnection *bus, const char *name, gpointer data)
{
  KkApp *app = data;

  g_message (bus ? "Another keyboard is running, stopping" : "No session bus, stopping");
  app->status = bus ? 0 : 1;
  g_main_loop_quit (app->loop);
}

static void
on_input_lost (gpointer data)
{
  KkApp *app = data;

  g_message ("Another keyboard owns the text fields, stopping");
  g_main_loop_quit (app->loop);
}

static gboolean
on_signal (gpointer data)
{
  g_main_loop_quit (((KkApp *) data)->loop);
  return G_SOURCE_CONTINUE;
}

int
main (int argc, char **argv)
{
  static const KkWlFuncs funcs = { on_field, on_app, on_clip, on_input_lost };
  g_autoptr (GError) error = NULL;
  g_autofree char *words = g_strdup (g_getenv ("KAERU_KEYBOARD_WORDS")), *snips_path = NULL, *snips = NULL;
  g_autoptr (GSettingsSchema) schema = NULL;
  KkApp *app = g_new0 (KkApp, 1);
  guint name;

  if (argc > 1) {
    g_print ("Kaeru keyboard for Phosh %s\n", KK_VERSION);
    return g_str_equal (argv[1], "--version") ? 0 : 2;
  }
  gdk_set_allowed_backends ("wayland");
  if (!gtk_init_check (&argc, &argv) || !gtk_layer_is_supported ()) {
    g_printerr ("Kaeru keyboard needs a Wayland session with layer-shell, such as Phosh.\n");
    return 1;
  }
  app->loop = g_main_loop_new (NULL, FALSE);
  app->app_id = g_strdup ("");
  app->before = g_string_new (NULL);
  app->config_dir = g_build_filename (g_get_user_config_dir (), "kaeru-keyboard", NULL);
  load_settings (app);
  snips_path = g_build_filename (app->config_dir, "snippets.tsv", NULL);
  g_file_get_contents (snips_path, &snips, NULL, NULL);
  app->snips = kk_user_snips_decode (snips);
  app->clips = kk_clips_new (20, app->settings.ttl, NULL, NULL);
  app->words = kk_words_new (words ? words : KK_WORDS_PATH, &error);
  if (!app->words) {
    g_warning ("No word suggestions: %s", error->message);
    g_clear_error (&error);
  }
#ifdef HAVE_LIBFEEDBACK
  app->feedback = lfb_init (KK_APP_ID, NULL);
#endif
  schema = g_settings_schema_source_lookup (g_settings_schema_source_get_default (), "org.gnome.desktop.a11y.applications", TRUE);
  if (schema)
    app->a11y = g_settings_new ("org.gnome.desktop.a11y.applications");

  app->wl = kk_wl_new (gdk_display_get_default (), &funcs, app, &error);
  if (!app->wl) {
    g_printerr ("%s\n", error->message);
    return 1;
  }
  build_window (app);
  kk_app_update_mode (app);
  name = g_bus_own_name (G_BUS_TYPE_SESSION, OSK_NAME, G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT | G_BUS_NAME_OWNER_FLAGS_REPLACE,
                         on_bus, NULL, on_name_lost, app, NULL);
  g_unix_signal_add (SIGTERM, on_signal, app);
  g_unix_signal_add (SIGINT, on_signal, app);
  g_main_loop_run (app->loop);

  g_bus_unown_name (name);
  g_clear_handle_id (&app->hide_timer, g_source_remove);
  g_clear_handle_id (&app->expiry_timer, g_source_remove);
  kk_clips_free (app->clips);
  kk_panel_forget ();
  forget_before (app);
  gtk_widget_destroy (app->window);
  kk_view_free (app->view);
  if (app->monitor && app->monitor_sig)
    g_signal_handler_disconnect (app->monitor, app->monitor_sig);
  g_clear_object (&app->monitor);
  if (app->ignore_clip) {
    explicit_bzero (app->ignore_clip, strlen (app->ignore_clip));
    g_clear_pointer (&app->ignore_clip, g_free);
  }
  kk_wl_free (app->wl);
#ifdef HAVE_LIBFEEDBACK
  if (app->feedback)
    lfb_uninit ();
#endif
  return app->status;
}
