/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Clipboard history, in memory only. Port of KaeruKeyboard's ClipHistory. */
#pragma once
#include <glib.h>

typedef enum { KK_TTL_1M, KK_TTL_5M, KK_TTL_15M, KK_TTL_LOCK, KK_N_TTLS } KkTtl;
typedef enum { KK_CLIPS_ALL, KK_CLIPS_URLS, KK_CLIPS_CODE, KK_CLIPS_PINNED, KK_N_CLIP_FILTERS } KkClipFilter;

typedef struct {
  char    *text;
  gint64   created; /* microseconds */
  gboolean pinned;
} KkClip;

typedef struct _KkClips KkClips;
typedef gint64 (*KkClock) (gpointer data);

/* clock NULL: g_get_monotonic_time */
KkClips    *kk_clips_new (guint max, KkTtl ttl, KkClock clock, gpointer clock_data);
void        kk_clips_free (KkClips *self);
void        kk_clips_offer (KkClips *self, const char *text);
gboolean    kk_clips_toggle_pin (KkClips *self, const char *text);
gboolean    kk_clips_remove (KkClips *self, const char *text);
void        kk_clips_clear (KkClips *self);
KkTtl       kk_clips_get_ttl (KkClips *self);
void        kk_clips_set_ttl (KkClips *self, KkTtl ttl);
/* Pinned first, then newest first. Holds const KkClip*, valid until the next change. */
GPtrArray  *kk_clips_list (KkClips *self, KkClipFilter filter);
/* -1 when nothing will expire. */
gint64      kk_clips_next_expiry_ms (KkClips *self);
/* Human-readable live auto-expire countdown (e.g. "Expires 45s"), or NULL if empty. */
char       *kk_clips_format_expiry (KkClips *self);
const char *kk_ttl_label (KkTtl ttl);
const char *kk_clip_filter_label (KkClipFilter filter);
gboolean    kk_text_is_url (const char *text);
gboolean    kk_text_is_code (const char *text);
char       *kk_text_single_line (const char *text);
