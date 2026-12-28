/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Everything the keyboard says to the compositor: text field state (input-method-v2), key
 * presses (virtual-keyboard-v1), clipboard (ext-data-control-v1), active app (wlr-foreign-toplevel). */
#pragma once
#include <gtk/gtk.h>

/* Values from text-input-v3 content_purpose and content_hint. */
enum { KK_PURPOSE_NORMAL = 0, KK_PURPOSE_DIGITS = 2, KK_PURPOSE_NUMBER = 3, KK_PURPOSE_PHONE = 4,
       KK_PURPOSE_URL = 5, KK_PURPOSE_EMAIL = 6, KK_PURPOSE_NAME = 7, KK_PURPOSE_PASSWORD = 8,
       KK_PURPOSE_PIN = 9, KK_PURPOSE_TERMINAL = 13 };
enum { KK_HINT_AUTO_CAPS = 0x4, KK_HINT_LOWERCASE = 0x8, KK_HINT_HIDDEN = 0x40, KK_HINT_SENSITIVE = 0x80 };

typedef struct {
  gboolean active;
  guint    purpose, hint;
  gboolean has_surrounding;
  char    *before;    /* text before the cursor or selection; never NULL */
  char    *selection; /* never NULL */
} KkField;

typedef struct {
  void (*field) (gboolean refocused, gpointer data);  /* KkField changed */
  void (*app) (const char *app_id, gpointer data);    /* "" when unknown */
  void (*clip) (const char *text, gpointer data);     /* something was copied */
  void (*lost) (gpointer data);                       /* another keyboard owns the text fields */
} KkWlFuncs;

typedef struct _KkWl KkWl;

KkWl          *kk_wl_new (GdkDisplay *display, const KkWlFuncs *funcs, gpointer data, GError **error);
void           kk_wl_free (KkWl *self);
const KkField *kk_wl_field (KkWl *self);
gboolean kk_wl_is_kwin (KkWl *self); /* input-method-v1 is in use */
/* mods: KK_CTRL, KK_ALT, KK_SHIFT */
void           kk_wl_key (KkWl *self, guint keysym, guint mods);
void           kk_wl_text (KkWl *self, const char *text, gboolean as_keys);
/* Replace old, the text right before the cursor, with text. */
void           kk_wl_replace (KkWl *self, const char *old, const char *text);
void           kk_wl_copy (KkWl *self, const char *text);
void           kk_wl_clear_selection (KkWl *self);
