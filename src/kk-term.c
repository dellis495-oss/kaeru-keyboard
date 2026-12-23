/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-term.h"
#include <xkbcommon/xkbcommon.h>

#define CTRL_KEY { "Ctrl", NULL, 0, 0, 0, KK_CTRL }
#define ALT_KEY { "Alt", NULL, 0, 0, 0, KK_ALT }
#define ESC_KEY { "Esc", NULL, XKB_KEY_Escape, 0, 0, 0 }
#define TAB_KEY { "Tab", NULL, XKB_KEY_Tab, 0, 0, 0 }

static const KkTermKey PROFILES[KK_N_PROFILES][KK_TERM_KEYS] = {
  [KK_PROFILE_SHELL] = {
    CTRL_KEY, ALT_KEY, ESC_KEY, TAB_KEY,
    { "←", "Home", XKB_KEY_Left, XKB_KEY_Home, 0, 0 },
    { "↓", "PgDn", XKB_KEY_Down, XKB_KEY_Next, 0, 0 },
    { "↑", "PgUp", XKB_KEY_Up, XKB_KEY_Prior, 0, 0 },
    { "→", "End", XKB_KEY_Right, XKB_KEY_End, 0, 0 },
    { "|", "&", '|', '&', 0, 0 },
    { "~", "`", '~', '`', 0, 0 },
    { "/", "\\", '/', '\\', 0, 0 },
    { "-", "_", '-', '_', 0, 0 },
  },
  [KK_PROFILE_CODE] = {
    CTRL_KEY, ESC_KEY, TAB_KEY,
    { "{", "}", '{', '}', 0, 0 },
    { "[", "]", '[', ']', 0, 0 },
    { "(", ")", '(', ')', 0, 0 },
    { "<", ">", '<', '>', 0, 0 },
    { "$", "@", '$', '@', 0, 0 },
    { "\"", "'", '"', '\'', 0, 0 },
    { ";", ":", ';', ':', 0, 0 },
    { "=", "+", '=', '+', 0, 0 },
    { "!", "#", '!', '#', 0, 0 },
  },
  [KK_PROFILE_TMUX] = {
    CTRL_KEY, ALT_KEY, ESC_KEY,
    { "F1", "F7", XKB_KEY_F1, XKB_KEY_F7, 0, 0 },
    { "F2", "F8", XKB_KEY_F2, XKB_KEY_F8, 0, 0 },
    { "F3", "F9", XKB_KEY_F3, XKB_KEY_F9, 0, 0 },
    { "F4", "F10", XKB_KEY_F4, XKB_KEY_F10, 0, 0 },
    { "F5", "F11", XKB_KEY_F5, XKB_KEY_F11, 0, 0 },
    { "F6", "F12", XKB_KEY_F6, XKB_KEY_F12, 0, 0 },
    { "^C", "^D", 'c', 'd', KK_CTRL, 0 },
    { "^Z", "^R", 'z', 'r', KK_CTRL, 0 },
    { "^B", "^A", 'b', 'a', KK_CTRL, 0 },
  },
};

const KkTermKey *
kk_profile_keys (KkProfile profile)
{
  g_return_val_if_fail (profile < KK_N_PROFILES, PROFILES[0]);
  return PROFILES[profile];
}

const char *
kk_profile_name (KkProfile profile)
{
  static const char *names[] = { "Shell", "Code", "Tmux / Fn" };
  return names[profile % KK_N_PROFILES];
}

const char *
kk_profile_badge (KkProfile profile)
{
  static const char *badges[] = { "SH", "CODE", "FN" };
  return badges[profile % KK_N_PROFILES];
}

KkProfile
kk_profile_next (KkProfile profile)
{
  return (profile + 1) % KK_N_PROFILES;
}

void
kk_mods_tap (KkMods *mods, guint which, gboolean double_tap)
{
  KkModLevel *level = which == KK_CTRL ? &mods->ctrl : &mods->alt;

  if (*level == KK_MOD_LOCKED)
    *level = KK_MOD_OFF;
  else if (double_tap)
    *level = KK_MOD_LOCKED;
  else
    *level = *level == KK_MOD_OFF ? KK_MOD_ONCE : KK_MOD_OFF;
}

void
kk_mods_consume (KkMods *mods)
{
  if (mods->ctrl == KK_MOD_ONCE)
    mods->ctrl = KK_MOD_OFF;
  if (mods->alt == KK_MOD_ONCE)
    mods->alt = KK_MOD_OFF;
}

guint
kk_mods_active (const KkMods *mods)
{
  return (mods->ctrl ? KK_CTRL : 0) | (mods->alt ? KK_ALT : 0);
}

static void
encode (guint keysym, gunichar c, guint extra, KkMods *mods, KkOutput *out)
{
  *out = (KkOutput) { .mods = kk_mods_active (mods) | extra };
  kk_mods_consume (mods);
  if (c && !out->mods)
    out->text[g_unichar_to_utf8 (c, out->text)] = '\0';
  else
    out->keysym = keysym;
}

gboolean
kk_term_encode (const KkTermKey *key, gboolean long_press, KkMods *mods, KkOutput *out)
{
  guint keysym = long_press && key->long_keysym ? key->long_keysym : key->keysym;

  if (key->sticky)
    return FALSE;
  encode (keysym, keysym < 0x7f ? keysym : 0, key->mods, mods, out);
  return TRUE;
}

void
kk_char_encode (gunichar c, KkMods *mods, KkOutput *out)
{
  /* Ctrl+C is the key "c" with Ctrl, whatever the shift state shows. */
  gunichar base = kk_mods_active (mods) & KK_CTRL ? g_unichar_tolower (c) : c;

  encode (xkb_utf32_to_keysym (base), c, 0, mods, out);
}
