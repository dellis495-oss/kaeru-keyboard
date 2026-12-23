/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Word suggestions from KaeruKeyboard's English word list. Never learns or stores anything. */
#pragma once
#include <glib.h>

typedef struct _KkWords KkWords;

KkWords *kk_words_new (const char *path, GError **error);
void     kk_words_free (KkWords *self);
guint    kk_words_count (KkWords *self);
gboolean kk_words_contains (KkWords *self, const char *word);
/* Up to n suggestions for the word being typed, best first; NULL-terminated. */
GStrv    kk_words_suggest (KkWords *self, const char *typed, guint n);
/* The word that ends at the end of text ("" if none). Points into text. */
const char *kk_words_tail (const char *text);
