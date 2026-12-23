/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Terminal row: key sets, sticky Ctrl/Alt and what each key sends.
 * Port of KaeruKeyboard's TerminalKeys, ModifierState and KeyEncoder. On Android the
 * keyboard had to fake escape sequences; here it sends the real key, which every app gets. */
#pragma once
#include <glib.h>

typedef enum { KK_MOD_OFF, KK_MOD_ONCE, KK_MOD_LOCKED } KkModLevel;

enum { KK_CTRL = 1 << 0, KK_ALT = 1 << 1, KK_SHIFT = 1 << 2 };

typedef struct {
  KkModLevel ctrl, alt;
} KkMods;

typedef enum { KK_PROFILE_SHELL, KK_PROFILE_CODE, KK_PROFILE_TMUX, KK_N_PROFILES } KkProfile;

/* What a key press produces: text to type, or a key symbol with modifiers. */
typedef struct {
  char  text[8];
  guint keysym;
  guint mods;
} KkOutput;

typedef struct {
  const char *label;
  const char *long_label; /* NULL: no second key */
  guint       keysym, long_keysym;
  guint       mods;       /* added to both, for ^C style keys */
  guint       sticky;     /* KK_CTRL or KK_ALT for the modifier keys themselves */
} KkTermKey;

#define KK_TERM_KEYS 12

const KkTermKey *kk_profile_keys (KkProfile profile);
const char      *kk_profile_name (KkProfile profile);
const char      *kk_profile_badge (KkProfile profile);
KkProfile        kk_profile_next (KkProfile profile);

void     kk_mods_tap (KkMods *mods, guint which, gboolean double_tap);
void     kk_mods_consume (KkMods *mods);
guint    kk_mods_active (const KkMods *mods);

/* FALSE for Ctrl and Alt, which only change state. */
gboolean kk_term_encode (const KkTermKey *key, gboolean long_press, KkMods *mods, KkOutput *out);
/* A character typed on the main keys while Ctrl or Alt may be held. */
void     kk_char_encode (gunichar c, KkMods *mods, KkOutput *out);
