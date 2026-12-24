/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "kk-clips.h"
#include "kk-snips.h"
#include "kk-term.h"
#include "kk-tools.h"
#include "kk-view.h"
#include "kk-wl.h"
#include "kk-words.h"

#define KK_APP_ID "org.froggerpro.kaerukeyboard"

typedef enum {
  KK_PANEL_NONE, KK_PANEL_CLIP, KK_PANEL_CMD, KK_PANEL_TOOLS, KK_PANEL_EDIT, KK_PANEL_KAERU,
  KK_PANEL_SETTINGS, KK_PANEL_EMOJI, KK_N_PANELS
} KkPanel;

typedef enum { KK_TERM_AUTO, KK_TERM_ON, KK_TERM_OFF, KK_N_TERM_CHOICES } KkTermChoice;

typedef struct {
  gboolean vibrate, number_row, suggestions, auto_caps, clip_previews;
  int      height; /* percent */
  int      ttl;
  int      profile;
} KkSettings;

typedef struct {
  GMainLoop  *loop;
  KkWl       *wl;
  KkView     *view;
  KkWords    *words;
  KkClips    *clips;
  GPtrArray  *snips; /* KkUserSnip */
  KkSettings  settings;
  GKeyFile   *config;
  char       *config_dir;

  GtkWidget  *window, *toolbar, *stack, *panel_box;
  GtkWidget  *chip_term, *chip_profile;
  GtkWidget  *chips[KK_N_PANELS];
  KkPanel     panel;

  GString    *before;      /* text before the cursor, as far as known */
  gboolean    auto_space;  /* the last space came with a suggestion */
  char       *app_id;
  char       *ignore_clip; /* suppress self-echo during multi-line terminal paste */
  KkTermChoice session_term; /* session-local override when app_id is empty */
  GdkMonitor *monitor;
  gulong      monitor_sig;
  gboolean    terminal, locked, visible;
  guint       hide_timer, expiry_timer;
  guint       feedback;
  GSettings  *a11y;
  GDBusConnection *bus;
  guint       osk_object;
  int         status;
} KkApp;

/* main.c */
void     kk_app_insert (KkApp *app, const char *text); /* also closes the panel */
void     kk_app_paste (KkApp *app, const char *text);  /* keeps the panel */
void     kk_app_show_panel (KkApp *app, KkPanel panel);
void     kk_app_save_settings (KkApp *app);
void     kk_app_apply_height (KkApp *app);
void     kk_app_update_typing (KkApp *app);
void     kk_app_update_mode (KkApp *app);
void     kk_app_save_snips (KkApp *app);
void     kk_app_clips_changed (KkApp *app);
void     kk_app_buzz (KkApp *app);
gboolean kk_app_field_is_private (KkApp *app);

/* kk-panels.c */
void       kk_panel_fill (KkApp *app, KkPanel panel, GtkWidget *box);
void       kk_panel_forget (void); /* drop everything a panel remembers about text */
gboolean   kk_panel_has_kaeru_apps (void);
