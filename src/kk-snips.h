/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Built-in snippets, generators and the user's saved snippets.
 * Port of KaeruKeyboard's SnippetBank; saved snippets use the same file format. */
#pragma once
#include <glib.h>

typedef enum { KK_SNIPS_SHELL, KK_SNIPS_GIT, KK_SNIPS_REGEX, KK_N_SNIP_SETS } KkSnipSet;
typedef struct { const char *title, *body; } KkSnip;

typedef enum {
  KK_GEN_ISO_TIME, KK_GEN_EPOCH, KK_GEN_UUID, KK_GEN_PASSWORD, KK_GEN_PASSPHRASE, KK_GEN_HEX_TOKEN,
  KK_N_GENS
} KkGen;

typedef struct { char *id, *title, *body; } KkUserSnip;

#define KK_USER_SNIPS_MAX 64

/* Ends with a NULL title. */
const KkSnip *kk_snips_builtin (KkSnipSet set);
const char   *kk_gen_label (KkGen gen);
const char   *kk_gen_description (KkGen gen);
gboolean      kk_gen_is_secret (KkGen gen);
char         *kk_gen_run (KkGen gen, gint64 now_seconds);
const char  **kk_gen_words (guint *n);

GPtrArray    *kk_user_snips_decode (const char *raw);
char         *kk_user_snips_encode (GPtrArray *snips);
gboolean      kk_user_snips_add (GPtrArray *snips, const char *title, const char *body);
