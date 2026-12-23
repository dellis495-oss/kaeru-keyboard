/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The keys: drawing, multi-touch, long-press, slide on space. */
#pragma once
#include "kk-term.h"
#include <gtk/gtk.h>

#define KK_SUGGESTIONS 3

typedef struct {
  void (*text) (const char *text, gpointer data);       /* a character key */
  void (*key) (guint keysym, guint mods, gpointer data); /* anything else, and Ctrl/Alt combinations */
  void (*suggestion) (const char *word, gpointer data);
  void (*emoji) (gpointer data);
  void (*buzz) (gpointer data);
} KkViewFuncs;

typedef struct _KkView KkView;

KkView    *kk_view_new (const KkViewFuncs *funcs, gpointer data);
void       kk_view_free (KkView *self);
GtkWidget *kk_view_keys (KkView *self);
/* Draws the bubbles above pressed keys; lay it over the whole keyboard. */
GtkWidget *kk_view_popup (KkView *self);
void       kk_view_set_terminal (KkView *self, gboolean terminal, KkProfile profile);
void       kk_view_set_number_row (KkView *self, gboolean number_row);
void       kk_view_set_height (KkView *self, double factor);
void       kk_view_set_suggestions (KkView *self, const char *const *words);
/* Capital for the next letter only, unless the user set shift themself. */
void       kk_view_set_auto_shift (KkView *self, gboolean shift);
/* A number field opens on the symbols page. */
void       kk_view_reset (KkView *self, gboolean numbers);
