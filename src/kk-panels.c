/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The Clip, Cmd, Tools, Edit, Kaeru, settings and emoji panels. Each is rebuilt when shown. */
#include "kk-app.h"
#include "kk-config.h"
#include <gio/gdesktopappinfo.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { CMD_GENERATE = KK_N_SNIP_SETS, CMD_MINE, N_CMD_TABS };
typedef enum { SOURCE_AUTO, SOURCE_SELECTION, SOURCE_CLIP, SOURCE_CHAIN } Source;

static struct {
  KkClipFilter clip_filter;
  int          cmd_tab;
  char        *status;
  Source       source;
  char        *chain, *result, *error;
  KkTool       tool;
  gboolean     reveal;
  gboolean     selecting;
  gboolean     reset_note;
  int          emoji_group;
} state;

static void
forget (char **text)
{
  if (*text)
    explicit_bzero (*text, strlen (*text));
  g_clear_pointer (text, g_free);
}

void
kk_panel_forget (void)
{
  forget (&state.chain);
  forget (&state.result);
  forget (&state.error);
  forget (&state.status);
  state.source = SOURCE_AUTO;
  state.reveal = FALSE;
  state.selecting = FALSE;
  state.reset_note = FALSE;
}

/* Small builders */

static void
style (GtkWidget *widget, const char *class)
{
  gtk_style_context_add_class (gtk_widget_get_style_context (widget), class);
}

static GtkWidget *
button (KkApp *app, const char *label, const char *class, GCallback callback, gpointer value)
{
  GtkWidget *b = gtk_button_new_with_label (label);

  gtk_widget_set_can_focus (b, FALSE);
  style (b, "chip");
  if (class)
    style (b, class);
  g_object_set_data (G_OBJECT (b), "value", value);
  g_signal_connect_swapped (b, "pressed", G_CALLBACK (kk_app_buzz), app);
  g_signal_connect (b, "clicked", callback, app);
  return b;
}

static int
value_of (GtkWidget *widget)
{
  return GPOINTER_TO_INT (g_object_get_data (G_OBJECT (widget), "value"));
}

static const char *
text_of (GtkWidget *widget)
{
  return g_object_get_data (G_OBJECT (widget), "text");
}

static void
set_text (GtkWidget *widget, const char *text)
{
  g_object_set_data_full (G_OBJECT (widget), "text", g_strdup (text), g_free);
}

static GtkWidget *
row (GtkWidget *box)
{
  GtkWidget *flow = gtk_flow_box_new ();

  gtk_flow_box_set_selection_mode (GTK_FLOW_BOX (flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_homogeneous (GTK_FLOW_BOX (flow), FALSE);
  gtk_flow_box_set_max_children_per_line (GTK_FLOW_BOX (flow), 12);
  gtk_flow_box_set_column_spacing (GTK_FLOW_BOX (flow), 5);
  gtk_flow_box_set_row_spacing (GTK_FLOW_BOX (flow), 5);
  gtk_container_add (GTK_CONTAINER (box), flow);
  return flow;
}

static void
note (GtkWidget *box, const char *text, const char *class)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_line_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  style (label, class ? class : "note");
  gtk_container_add (GTK_CONTAINER (box), label);
}

/* A two-line card; the whole card is the button. Returns a row that takes extra buttons. */
static GtkWidget *
card (KkApp *app, GtkWidget *box, const char *title, const char *body, const char *class,
      GCallback callback, gpointer value, const char *text)
{
  GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  GtkWidget *b = button (app, "", "card", callback, value);
  GtkWidget *column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 1);
  const char *lines[] = { title, body };

  for (int i = 0; i < 2; i++) {
    g_autofree char *flat = NULL;
    GtkWidget *label;
    if (!lines[i])
      continue;
    flat = g_strdelimit (g_strdup (lines[i]), "\n\r\t", ' ');
    label = gtk_label_new (flat);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
    style (label, i ? "body" : class);
    gtk_container_add (GTK_CONTAINER (column), label);
  }
  gtk_container_remove (GTK_CONTAINER (b), gtk_bin_get_child (GTK_BIN (b)));
  gtk_container_add (GTK_CONTAINER (b), column);
  if (text)
    set_text (b, text);
  gtk_box_pack_start (GTK_BOX (line), b, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (box), line);
  return line;
}

static void
again (KkApp *app)
{
  kk_app_show_panel (app, app->panel);
}

static void
on_insert (GtkWidget *b, KkApp *app)
{
  g_autofree char *text = g_strdup (text_of (b));

  kk_app_insert (app, text);
}

static char *
latest_clip (KkApp *app)
{
  g_autoptr (GPtrArray) list = kk_clips_list (app->clips, KK_CLIPS_ALL);
  KkClip *newest = NULL;

  for (guint i = 0; i < list->len; i++) {
    KkClip *clip = g_ptr_array_index (list, i);
    if (!newest || clip->created > newest->created)
      newest = clip;
  }
  return newest ? g_strdup (newest->text) : NULL;
}

/* Clip */

static void on_clip_filter (GtkWidget *b, KkApp *app) { state.clip_filter = value_of (b); again (app); }

static void
on_clip_ttl (GtkWidget *b, KkApp *app)
{
  app->settings.ttl = (kk_clips_get_ttl (app->clips) + 1) % KK_N_TTLS;
  kk_clips_set_ttl (app->clips, app->settings.ttl);
  kk_app_save_settings (app);
  kk_app_clips_changed (app);
  again (app);
}

static void
on_clip_previews (GtkWidget *b, KkApp *app)
{
  app->settings.clip_previews = !app->settings.clip_previews;
  kk_app_save_settings (app);
  again (app);
}

static void on_clip_clear (GtkWidget *b, KkApp *app) { kk_clips_clear (app->clips); kk_app_clips_changed (app); again (app); }
static void on_clip_pin (GtkWidget *b, KkApp *app) { kk_clips_toggle_pin (app->clips, text_of (b)); kk_app_clips_changed (app); again (app); }
static void on_clip_remove (GtkWidget *b, KkApp *app) { kk_clips_remove (app->clips, text_of (b)); kk_app_clips_changed (app); again (app); }

static void
on_clip_line (GtkWidget *b, KkApp *app)
{
  g_autofree char *line = kk_text_single_line (text_of (b));

  kk_app_insert (app, line);
}

static void
fill_clip (KkApp *app, GtkWidget *box)
{
  g_autoptr (GPtrArray) list = kk_clips_list (app->clips, state.clip_filter);
  g_autofree char *ttl = g_strdup_printf ("Keep: %s", kk_ttl_label (kk_clips_get_ttl (app->clips)));
  GtkWidget *tabs = row (box);

  for (int f = 0; f < KK_N_CLIP_FILTERS; f++)
    gtk_container_add (GTK_CONTAINER (tabs), button (app, kk_clip_filter_label (f), f == (int) state.clip_filter ? "on" : NULL,
                                                     G_CALLBACK (on_clip_filter), GINT_TO_POINTER (f)));
  gtk_container_add (GTK_CONTAINER (tabs), button (app, ttl, "amber", G_CALLBACK (on_clip_ttl), NULL));
  gtk_container_add (GTK_CONTAINER (tabs), button (app, app->settings.clip_previews ? "Hide text" : "Show text", NULL,
                                                   G_CALLBACK (on_clip_previews), NULL));
  gtk_container_add (GTK_CONTAINER (tabs), button (app, "Clear", "red", G_CALLBACK (on_clip_clear), NULL));

  if (!list->len)
    note (box, "Nothing here. All clips (including pinned) stay in memory only and wipe when the screen locks.", NULL);
  else {
    g_autofree char *expiry = kk_clips_format_expiry (app->clips);
    if (expiry)
      note (box, expiry, "amber");
  }
  for (guint i = 0; i < list->len; i++) {
    KkClip *clip = g_ptr_array_index (list, i);
    g_autofree char *title = g_strdup_printf ("%sClip %u · %ld characters", clip->pinned ? "★ " : "", i + 1,
                                              g_utf8_strlen (clip->text, -1));
    GtkWidget *line = card (app, box, title, app->settings.clip_previews ? clip->text : "Tap to paste",
                            clip->pinned ? "green" : "cyan", G_CALLBACK (on_insert), NULL, clip->text);
    const struct { const char *label, *class; GCallback callback; } extra[] = {
      { clip->pinned ? "Unpin" : "Pin", "small", G_CALLBACK (on_clip_pin) },
      { "1-line", "small", G_CALLBACK (on_clip_line) },
      { "✕", "small", G_CALLBACK (on_clip_remove) },
    };
    for (guint e = 0; e < G_N_ELEMENTS (extra); e++) {
      GtkWidget *b;
      if (e == 1 && !strchr (clip->text, '\n'))
        continue;
      b = button (app, extra[e].label, extra[e].class, extra[e].callback, NULL);
      set_text (b, clip->text);
      gtk_container_add (GTK_CONTAINER (line), b);
    }
  }
  if (list->len)
    note (box, "In memory only · all clips, including pinned, wipe when the screen locks.", NULL);
}

/* Cmd */

static void on_cmd_tab (GtkWidget *b, KkApp *app) { state.cmd_tab = value_of (b); forget (&state.status); again (app); }

static void
on_generate (GtkWidget *b, KkApp *app)
{
  g_autofree char *text = kk_gen_run (value_of (b), g_get_real_time () / G_USEC_PER_SEC);

  kk_app_insert (app, text);
  explicit_bzero (text, strlen (text));
}

static void
save_snippet (KkApp *app, const char *text, const char *missing)
{
  forget (&state.status);
  if (!text || !*text)
    state.status = g_strdup (missing);
  else if (kk_user_snips_add (app->snips, NULL, text)) {
    kk_app_save_snips (app);
    state.status = g_strdup ("Saved.");
  } else
    state.status = g_strdup_printf ("Not saved. The limit is %d snippets, and blank text is skipped.", KK_USER_SNIPS_MAX);
  again (app);
}

static void
on_save_selection (GtkWidget *b, KkApp *app)
{
  save_snippet (app, kk_app_field_is_private (app) ? NULL : kk_wl_field (app->wl)->selection,
                "This app shows no selected text. Copy it and use + From clip.");
}

static void
on_save_clip (GtkWidget *b, KkApp *app)
{
  g_autofree char *clip = latest_clip (app);

  save_snippet (app, clip, "The clipboard list is empty.");
}

static void
on_delete_snippet (GtkWidget *b, KkApp *app)
{
  for (guint i = 0; i < app->snips->len; i++)
    if (g_str_equal (((KkUserSnip *) g_ptr_array_index (app->snips, i))->id, text_of (b))) {
      g_ptr_array_remove_index (app->snips, i);
      break;
    }
  kk_app_save_snips (app);
  again (app);
}

static void
fill_cmd (KkApp *app, GtkWidget *box)
{
  static const char *tabs[N_CMD_TABS] = { "Shell", "Git / Dev", "Regex / SQL", "Generate", "My snippets" };
  GtkWidget *flow = row (box);

  for (int t = 0; t < N_CMD_TABS; t++)
    gtk_container_add (GTK_CONTAINER (flow), button (app, tabs[t], t == state.cmd_tab ? "on" : NULL,
                                                     G_CALLBACK (on_cmd_tab), GINT_TO_POINTER (t)));
  if (state.cmd_tab == CMD_GENERATE) {
    for (int g = 0; g < KK_N_GENS; g++)
      card (app, box, kk_gen_label (g), kk_gen_description (g), kk_gen_is_secret (g) ? "amber" : "cyan",
            G_CALLBACK (on_generate), GINT_TO_POINTER (g), NULL);
  } else if (state.cmd_tab == CMD_MINE) {
    GtkWidget *add = row (box);
    gtk_container_add (GTK_CONTAINER (add), button (app, "+ From selection", "green", G_CALLBACK (on_save_selection), NULL));
    gtk_container_add (GTK_CONTAINER (add), button (app, "+ From clip", "cyan", G_CALLBACK (on_save_clip), NULL));
    if (state.status)
      note (box, state.status, NULL);
    if (!app->snips->len)
      note (box, "Snippets you save here are kept on the phone as a plain file. Do not save passwords.", NULL);
    for (guint i = 0; i < app->snips->len; i++) {
      KkUserSnip *snip = g_ptr_array_index (app->snips, i);
      GtkWidget *line = card (app, box, snip->title, snip->body, "violet", G_CALLBACK (on_insert), NULL, snip->body);
      GtkWidget *b = button (app, "✕", "small", G_CALLBACK (on_delete_snippet), NULL);
      set_text (b, snip->id);
      gtk_container_add (GTK_CONTAINER (line), b);
    }
  } else {
    for (const KkSnip *snip = kk_snips_builtin (state.cmd_tab); snip->title; snip++)
      card (app, box, snip->title, snip->body, "cyan", G_CALLBACK (on_insert), NULL, snip->body);
  }
}

/* Tools */

static char *
tools_input (KkApp *app, const char **name)
{
  const char *selection = kk_app_field_is_private (app) ? "" : kk_wl_field (app->wl)->selection;

  if (state.source == SOURCE_CHAIN) {
    *name = "Last result";
    return g_strdup (state.chain);
  }
  if (state.source == SOURCE_SELECTION || (state.source == SOURCE_AUTO && *selection)) {
    *name = "Selection";
    return *selection ? g_strdup (selection) : NULL;
  }
  *name = "Clipboard";
  return latest_clip (app);
}

static void
on_source (GtkWidget *b, KkApp *app)
{
  state.source = value_of (b);
  forget (&state.result);
  forget (&state.error);
  again (app);
}

static void on_reveal (GtkWidget *b, KkApp *app) { state.reveal = !state.reveal; again (app); }

static void
on_tool (GtkWidget *b, KkApp *app)
{
  const char *name;
  g_autofree char *input = tools_input (app, &name);

  forget (&state.result);
  forget (&state.error);
  state.tool = value_of (b);
  if (input)
    state.result = kk_tool_apply (state.tool, input, &state.error);
  else
    state.error = g_strdup ("Select or copy some text first");
  again (app);
}

static void
on_chain (GtkWidget *b, KkApp *app)
{
  forget (&state.chain);
  state.chain = g_steal_pointer (&state.result);
  state.source = SOURCE_CHAIN;
  again (app);
}

static void on_copy_result (GtkWidget *b, KkApp *app) { kk_wl_copy (app->wl, state.result); }

static void
fill_tools (KkApp *app, GtkWidget *box)
{
  static const struct { const char *title, *class; KkTool from, to; } groups[] = {
    { "Codec and hash", "cyan", KK_TOOL_BASE64_ENC, KK_TOOL_SHA256 },
    { "Privacy", "green", KK_TOOL_STRIP_TRACKERS, KK_TOOL_REFANG },
    { "Format", "violet", KK_TOOL_JSON_PRETTY, KK_TOOL_TRIM_LINES },
  };
  const char *name;
  g_autofree char *input = tools_input (app, &name);
  g_autofree char *about = NULL;
  GtkWidget *flow = row (box);

  gtk_container_add (GTK_CONTAINER (flow), button (app, "Selection", g_str_equal (name, "Selection") ? "on" : NULL,
                                                   G_CALLBACK (on_source), GINT_TO_POINTER (SOURCE_SELECTION)));
  gtk_container_add (GTK_CONTAINER (flow), button (app, "Clipboard", g_str_equal (name, "Clipboard") ? "on" : NULL,
                                                   G_CALLBACK (on_source), GINT_TO_POINTER (SOURCE_CLIP)));
  gtk_container_add (GTK_CONTAINER (flow), button (app, state.reveal ? "Hide text" : "Show text", NULL,
                                                   G_CALLBACK (on_reveal), NULL));
  if (!input)
    about = g_strdup_printf ("%s is empty. Select or copy some text first.", name);
  else if (state.reveal)
    about = g_strdup_printf ("%s: %.*s", name, (int) (g_utf8_offset_to_pointer (input, MIN (140, g_utf8_strlen (input, -1))) - input), input);
  else
    about = g_strdup_printf ("%s: %ld characters ready", name, g_utf8_strlen (input, -1));
  note (box, about, NULL);

  if (state.error) {
    g_autofree char *text = g_strdup_printf ("%s: %s", kk_tool_label (state.tool), state.error);
    note (box, text, "red");
  }
  if (state.result) {
    g_autofree char *title = g_strdup_printf ("%s · tap to insert", kk_tool_label (state.tool));
    g_autofree char *masked = state.reveal ? NULL : g_strdup_printf ("Hidden (%ld characters) · tap Show text to preview", g_utf8_strlen (state.result, -1));
    GtkWidget *line = card (app, box, title, state.reveal ? state.result : masked, "green", G_CALLBACK (on_insert), NULL, state.result);
    gtk_container_add (GTK_CONTAINER (line), button (app, "Copy", "small", G_CALLBACK (on_copy_result), NULL));
    gtk_container_add (GTK_CONTAINER (line), button (app, "Use again", "small", G_CALLBACK (on_chain), NULL));
  }
  for (guint g = 0; g < G_N_ELEMENTS (groups); g++) {
    note (box, groups[g].title, "heading");
    flow = row (box);
    for (KkTool t = groups[g].from; t <= groups[g].to; t++)
      gtk_container_add (GTK_CONTAINER (flow), button (app, kk_tool_label (t), groups[g].class, G_CALLBACK (on_tool), GINT_TO_POINTER (t)));
  }
}

/* Edit */

enum { MOVE = 1, NOT_TERMINAL = 2 };
static const struct { const char *label; guint keysym, mods, flags; int column, row, width; } EDITS[] = {
  { "Select all", 'a', KK_CTRL, 0, 0, 0, 2 }, { "Cut", 'x', KK_CTRL, NOT_TERMINAL, 2, 0, 2 },
  { "Copy", 'c', KK_CTRL, 0, 4, 0, 2 }, { "Paste", 'v', KK_CTRL, 0, 6, 0, 2 },
  { "Undo", 'z', KK_CTRL, NOT_TERMINAL, 8, 0, 2 }, { "Redo", 'z', KK_CTRL | KK_SHIFT, NOT_TERMINAL, 10, 0, 2 },
  { "Word ←", XKB_KEY_Left, KK_CTRL, MOVE, 0, 1, 4 }, { "↑", XKB_KEY_Up, 0, MOVE, 4, 1, 4 },
  { "Word →", XKB_KEY_Right, KK_CTRL, MOVE, 8, 1, 4 },
  { "←", XKB_KEY_Left, 0, MOVE, 0, 2, 4 }, { "↓", XKB_KEY_Down, 0, MOVE, 4, 2, 4 }, { "→", XKB_KEY_Right, 0, MOVE, 8, 2, 4 },
  { "Line start", XKB_KEY_Home, 0, MOVE, 0, 3, 4 }, { "Line end", XKB_KEY_End, 0, MOVE, 8, 3, 4 },
  { "Backspace", XKB_KEY_BackSpace, 0, 0, 0, 4, 4 }, { "Delete", XKB_KEY_Delete, 0, 0, 8, 4, 4 },
};

static void
on_edit (GtkWidget *b, KkApp *app)
{
  int i = value_of (b);
  guint mods = EDITS[i].mods;

  if ((EDITS[i].flags & MOVE) && state.selecting)
    mods |= KK_SHIFT;
  if (app->terminal && !(EDITS[i].flags & MOVE) && (mods & KK_CTRL))
    mods |= KK_SHIFT; /* terminals use Ctrl+Shift+C and so on */
  kk_wl_key (app->wl, EDITS[i].keysym, mods);
}

static void on_selecting (GtkWidget *b, KkApp *app) { state.selecting = !state.selecting; again (app); }

static void
on_paste_line (GtkWidget *b, KkApp *app)
{
  g_autofree char *clip = latest_clip (app);
  g_autofree char *line = clip ? kk_text_single_line (clip) : NULL;

  if (line)
    kk_app_paste (app, line);
}

static void
fill_edit (KkApp *app, GtkWidget *box)
{
  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  style (actions, "edit-actions");
  GtkWidget *grid = gtk_grid_new (), *b;

  gtk_grid_set_column_homogeneous (GTK_GRID (grid), TRUE);
  gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 6);
  for (guint i = 0; i < G_N_ELEMENTS (EDITS); i++) {
    b = button (app, EDITS[i].label, EDITS[i].flags & MOVE ? "pad" : "cyan", G_CALLBACK (on_edit), GINT_TO_POINTER (i));
    gtk_widget_set_sensitive (b, !(app->terminal && (EDITS[i].flags & NOT_TERMINAL)));
    if (EDITS[i].row == 0)
      gtk_box_pack_start (GTK_BOX (actions), b, TRUE, TRUE, 0);
    else
      gtk_grid_attach (GTK_GRID (grid), b, EDITS[i].column, EDITS[i].row - 1, EDITS[i].width, 1);
  }
  b = button (app, state.selecting ? "SELECTING" : "Select", state.selecting ? "on" : "pad", G_CALLBACK (on_selecting), NULL);
  gtk_grid_attach (GTK_GRID (grid), b, 4, 2, 4, 1);
  b = button (app, "Paste 1-line", "cyan", G_CALLBACK (on_paste_line), NULL);
  gtk_grid_attach (GTK_GRID (grid), b, 4, 3, 4, 1);
  gtk_container_add (GTK_CONTAINER (box), actions);
  gtk_container_add (GTK_CONTAINER (box), grid);
}

/* Kaeru */

static gboolean
is_kaeru_app (GAppInfo *info)
{
  const char *id = g_app_info_get_id (info);

  return id && g_app_info_should_show (info) &&
         (g_str_has_prefix (id, "org.froggerpro.") || g_str_has_prefix (id, "ryukaeru") || g_str_has_prefix (id, "kali-full-tools"));
}

gboolean
kk_panel_has_kaeru_apps (void)
{
  GList *all = g_app_info_get_all ();
  gboolean found = FALSE;

  for (GList *l = all; l; l = l->next)
    found |= is_kaeru_app (l->data);
  g_list_free_full (all, g_object_unref);
  return found;
}

/* Without its own scope the app would be closed whenever the keyboard restarts. */
static void
on_app_started (GDesktopAppInfo *info, GPid pid, gpointer data)
{
  KkApp *app = data;
  g_autofree char *unit = g_strdup_printf ("app-kaeru-%d.scope", pid);
  GVariantBuilder properties;

  if (!app->bus)
    return;
  g_variant_builder_init (&properties, G_VARIANT_TYPE ("a(sv)"));
  g_variant_builder_add (&properties, "(sv)", "PIDs", g_variant_new_fixed_array (G_VARIANT_TYPE_UINT32, &(guint32) { pid }, 1, 4));
  g_variant_builder_add (&properties, "(sv)", "CollectMode", g_variant_new_string ("inactive-or-failed"));
  g_dbus_connection_call (app->bus, "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
                          "org.freedesktop.systemd1.Manager", "StartTransientUnit",
                          g_variant_new ("(ssa(sv)a(sa(sv)))", unit, "fail", &properties, NULL),
                          NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL, NULL);
}

static void
on_launch (GtkWidget *b, KkApp *app)
{
  g_autoptr (GDesktopAppInfo) info = g_desktop_app_info_new (text_of (b));
  g_autoptr (GdkAppLaunchContext) context = gdk_display_get_app_launch_context (gdk_display_get_default ());
  g_autoptr (GError) error = NULL;

  if (info && !g_desktop_app_info_launch_uris_as_manager (info, NULL, G_APP_LAUNCH_CONTEXT (context), G_SPAWN_SEARCH_PATH,
                                                          NULL, NULL, on_app_started, app, &error))
    g_warning ("Could not start %s: %s", text_of (b), error->message);
  kk_app_show_panel (app, KK_PANEL_NONE);
}

static void
fill_kaeru (KkApp *app, GtkWidget *box)
{
  GList *all = g_app_info_get_all ();

  for (GList *l = all; l; l = l->next)
    if (is_kaeru_app (l->data))
      card (app, box, g_app_info_get_display_name (l->data), g_app_info_get_description (l->data), "green",
            G_CALLBACK (on_launch), NULL, g_app_info_get_id (l->data));
  g_list_free_full (all, g_object_unref);
}

/* Settings */

static void
on_toggle (GtkWidget *b, KkApp *app)
{
  gboolean *value = g_object_get_data (G_OBJECT (b), "value");

  *value = !*value;
  if (value == &app->settings.number_row) {
    kk_view_set_number_row (app->view, app->settings.number_row);
    kk_app_apply_height (app);
  } else if (value == &app->settings.suggestions || value == &app->settings.auto_caps) {
    kk_app_update_typing (app);
  } else if (value == &app->settings.vibrate && *value) {
    kk_app_buzz (app);
  }
  kk_app_save_settings (app);
  again (app);
}

static void
on_height (GtkWidget *b, KkApp *app)
{
  app->settings.height = value_of (b);
  kk_app_apply_height (app);
  kk_app_save_settings (app);
  kk_app_show_panel (app, KK_PANEL_SETTINGS);
}

static void
on_forget_apps (GtkWidget *b, KkApp *app)
{
  g_key_file_remove_group (app->config, "terminal", NULL);
  app->session_term = KK_TERM_AUTO;
  state.reset_note = TRUE;
  kk_app_save_settings (app);
  kk_app_update_mode (app);
  kk_app_update_typing (app);
  again (app);
}

static void
fill_settings (KkApp *app, GtkWidget *box)
{
  struct { const char *title, *about; gboolean *value; } toggles[] = {
    { "Vibrate on key press", app->feedback ? "Also follows the phone's own feedback setting" : "Haptics unavailable (feedbackd not connected)", &app->settings.vibrate },
    { "Number row", "Always show 1 to 0 above the letters", &app->settings.number_row },
    { "Word suggestions", "English, offline, never in password fields or terminals", &app->settings.suggestions },
    { "Auto-capitalize", "Capitalize the start of sentences (never in terminals)", &app->settings.auto_caps },
    { "Clipboard previews", "Show copied text in Clip panel (wipes on lock)", &app->settings.clip_previews },
  };
  static const struct { const char *label; int percent; } heights[] = { { "Small", 85 }, { "Normal", 100 }, { "Tall", 118 } };
  g_autofree char *ttl = g_strdup_printf ("Keep clips: %s", kk_ttl_label (kk_clips_get_ttl (app->clips)));
  GtkWidget *flow;

  for (guint i = 0; i < G_N_ELEMENTS (toggles); i++) {
    g_autofree char *title = g_strdup_printf ("%s: %s", toggles[i].title, *toggles[i].value ? "on" : "off");
    card (app, box, title, toggles[i].about, *toggles[i].value ? "green" : "note", G_CALLBACK (on_toggle), toggles[i].value, NULL);
  }
  note (box, "Key height", "heading");
  flow = row (box);
  for (guint i = 0; i < G_N_ELEMENTS (heights); i++)
    gtk_container_add (GTK_CONTAINER (flow), button (app, heights[i].label, app->settings.height == heights[i].percent ? "on" : NULL,
                                                     G_CALLBACK (on_height), GINT_TO_POINTER (heights[i].percent)));
  note (box, "Clipboard", "heading");
  flow = row (box);
  gtk_container_add (GTK_CONTAINER (flow), button (app, ttl, "amber", G_CALLBACK (on_clip_ttl), NULL));
  note (box, "Terminal row", "heading");
  flow = row (box);
  gtk_container_add (GTK_CONTAINER (flow), button (app, "Reset per-app terminal modes", "red", G_CALLBACK (on_forget_apps), NULL));
  if (state.reset_note)
    note (box, "Per-app terminal overrides cleared.", "green");
  note (box, "KaeruKeyboard " KK_VERSION " · Offline only. Typed and copied text is never saved.", NULL);
}

/* Emoji: the list that ships inside GTK. */

static const struct { const char *label; guint from; } EMOJI_GROUPS[] = {
  { "😀", 0 }, { "👋", 1 }, { "🐸", 3 }, { "🍕", 4 }, { "✈️", 5 }, { "🎉", 6 }, { "💡", 7 }, { "🔣", 8 }, { "🏁", 9 },
};

static void on_emoji_group (GtkWidget *b, KkApp *app) { state.emoji_group = value_of (b); again (app); }

static void
on_emoji (GtkFlowBox *flow, GtkFlowBoxChild *child, KkApp *app)
{
  kk_app_buzz (app);
  kk_app_paste (app, gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (child)))));
}

static GVariant *
emoji_data (void)
{
  static GVariant *data;
  static const char *paths[] = { "/org/gtk/libgtk/emoji/en.data", "/org/gtk/libgtk/emoji/emoji.data" };

  for (guint i = 0; !data && i < G_N_ELEMENTS (paths); i++) {
    g_autoptr (GBytes) bytes = g_resources_lookup_data (paths[i], 0, NULL);
    if (bytes)
      data = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE ("a(ausasu)"), bytes, TRUE));
  }
  return data;
}

static void
fill_emoji (KkApp *app, GtkWidget *box)
{
  GVariant *data = emoji_data ();
  GtkWidget *flow = row (box), *grid = gtk_flow_box_new ();
  GVariantIter iter;
  GVariant *item;

  if (!data) {
    note (box, "This GTK version ships no emoji list.", NULL);
    return;
  }
  for (guint i = 0; i < G_N_ELEMENTS (EMOJI_GROUPS); i++)
    gtk_container_add (GTK_CONTAINER (flow), button (app, EMOJI_GROUPS[i].label, (int) i == state.emoji_group ? "on" : NULL,
                                                     G_CALLBACK (on_emoji_group), GINT_TO_POINTER (i)));
  gtk_flow_box_set_max_children_per_line (GTK_FLOW_BOX (grid), 10);
  gtk_flow_box_set_min_children_per_line (GTK_FLOW_BOX (grid), 7);
  gtk_flow_box_set_homogeneous (GTK_FLOW_BOX (grid), TRUE);
  gtk_flow_box_set_selection_mode (GTK_FLOW_BOX (grid), GTK_SELECTION_NONE);
  g_signal_connect (grid, "child-activated", G_CALLBACK (on_emoji), app);

  g_variant_iter_init (&iter, data);
  while ((item = g_variant_iter_next_value (&iter))) {
    g_autoptr (GVariant) codes = g_variant_get_child_value (item, 0);
    g_autoptr (GString) text = g_string_new (NULL);
    guint32 group;
    GtkWidget *label;

    g_variant_get_child (item, 3, "u", &group);
    g_variant_unref (item);
    if (group != EMOJI_GROUPS[state.emoji_group].from)
      continue;
    for (gsize i = 0; i < g_variant_n_children (codes); i++) {
      guint32 code;
      g_variant_get_child (codes, i, "u", &code);
      if (code) /* 0 marks where a skin tone goes */
        g_string_append_unichar (text, code);
    }
    label = gtk_label_new (text->str);
    style (label, "emoji");
    gtk_container_add (GTK_CONTAINER (grid), label);
  }
  gtk_container_add (GTK_CONTAINER (box), grid);
}

void
kk_panel_fill (KkApp *app, KkPanel panel, GtkWidget *box)
{
  static void (*const fill[KK_N_PANELS]) (KkApp *, GtkWidget *) = {
    [KK_PANEL_CLIP] = fill_clip, [KK_PANEL_CMD] = fill_cmd, [KK_PANEL_TOOLS] = fill_tools, [KK_PANEL_EDIT] = fill_edit,
    [KK_PANEL_KAERU] = fill_kaeru, [KK_PANEL_SETTINGS] = fill_settings, [KK_PANEL_EMOJI] = fill_emoji,
  };

  if (fill[panel])
    fill[panel] (app, box);
}
