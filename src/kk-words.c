/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-words.h"
#include <string.h>

#define MAX_WORD 48 /* bytes */

struct _KkWords {
  char    *data;
  guint32 *starts; /* offsets of the lines, in file order: sorted by lower-cased word */
  guint    n;
};

typedef struct { guint line; int score; } Hit;

/* "word\tfrequency" with the tab turned into a NUL at load time. */
static const char *
word_at (KkWords *self, guint i)
{
  return self->data + self->starts[i];
}

static int
freq_at (KkWords *self, guint i)
{
  const char *word = word_at (self, i);
  return atoi (word + strlen (word) + 1);
}

/* Lower-case one character at a time, independent of the locale. */
static void
lower (const char *in, char *out, gsize size)
{
  gsize len = 0;

  for (; *in; in = g_utf8_next_char (in)) {
    char buf[6];
    int n = g_unichar_to_utf8 (g_unichar_tolower (g_utf8_get_char (in)), buf);
    if (len + n >= size)
      break;
    memcpy (out + len, buf, n);
    len += n;
  }
  out[len] = '\0';
}

/* First line whose lower-cased word is >= key. */
static guint
lower_bound (KkWords *self, const char *key)
{
  guint lo = 0, hi = self->n;

  while (lo < hi) {
    guint mid = lo + (hi - lo) / 2;
    char word[MAX_WORD * 2];
    lower (word_at (self, mid), word, sizeof word);
    if (strcmp (word, key) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}

KkWords *
kk_words_new (const char *path, GError **error)
{
  g_autofree char *data = NULL;
  g_autoptr (GArray) starts = g_array_new (FALSE, FALSE, sizeof (guint32));
  KkWords *self;

  if (!g_file_get_contents (path, &data, NULL, error))
    return NULL;
  for (char *p = data; *p;) {
    guint32 start = p - data;
    char *tab = strchr (p, '\t'), *end = strchr (p, '\n');
    if (!end || !tab || tab > end || !g_utf8_validate (p, tab - p, NULL)) {
      g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "%s: bad line %u", path, starts->len + 1);
      return NULL;
    }
    *tab = *end = '\0';
    g_array_append_val (starts, start);
    p = end + 1;
  }
  self = g_new0 (KkWords, 1);
  self->n = starts->len;
  self->data = g_steal_pointer (&data);
  self->starts = (guint32 *) g_array_free (g_steal_pointer (&starts), FALSE);
  return self;
}

void
kk_words_free (KkWords *self)
{
  if (!self)
    return;
  g_free (self->data);
  g_free (self->starts);
  g_free (self);
}

guint
kk_words_count (KkWords *self)
{
  return self->n;
}

static void
add_hit (KkWords *self, GArray *hits, guint line, int score)
{
  for (guint i = 0; i < hits->len; i++) {
    Hit *hit = &g_array_index (hits, Hit, i);
    if (g_ascii_strcasecmp (word_at (self, hit->line), word_at (self, line)) == 0) {
      if (score > hit->score)
        *hit = (Hit) { line, score };
      return;
    }
  }
  g_array_append_vals (hits, &(Hit) { line, score }, 1);
}

/* Every line that matches key exactly, ignoring case. */
static gboolean
add_exact (KkWords *self, GArray *hits, const char *key, int penalty)
{
  gboolean found = FALSE;

  for (guint i = lower_bound (self, key); i < self->n; i++) {
    char word[MAX_WORD * 2];
    lower (word_at (self, i), word, sizeof word);
    if (strcmp (word, key) != 0)
      break;
    add_hit (self, hits, i, freq_at (self, i) - penalty);
    found = TRUE;
  }
  return found;
}

gboolean
kk_words_contains (KkWords *self, const char *word)
{
  g_autoptr (GArray) hits = g_array_new (FALSE, FALSE, sizeof (Hit));
  char key[MAX_WORD * 2];

  lower (word, key, sizeof key);
  return add_exact (self, hits, key, 0);
}

static gboolean
is_neighbour (char a, char b)
{
  static const char *rows[] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
  int ax = -9, ay = 0, bx = -9, by = 0;

  for (int y = 0; y < 3; y++) {
    const char *pa = strchr (rows[y], a), *pb = strchr (rows[y], b);
    if (pa) { ax = pa - rows[y]; ay = y; }
    if (pb) { bx = pb - rows[y]; by = y; }
  }
  return ax >= 0 && bx >= 0 && ABS (ax - bx) <= 1 && ABS (ay - by) <= 1;
}

/* One slip away: wrong key, swapped pair, missing or extra letter. */
static void
add_corrections (KkWords *self, GArray *hits, const char *key)
{
  gsize len = strlen (key);
  char buf[MAX_WORD * 2 + 2];

  for (gsize i = 0; i < len; i++) {
    if (i + 1 < len && key[i] != key[i + 1]) {
      strcpy (buf, key);
      buf[i] = key[i + 1];
      buf[i + 1] = key[i];
      add_exact (self, hits, buf, 40);
    }
    if (len > 2) {
      memcpy (buf, key, i);
      strcpy (buf + i, key + i + 1);
      add_exact (self, hits, buf, 60);
    }
    for (char c = 'a'; c <= 'z'; c++) {
      if (c == key[i])
        continue;
      strcpy (buf, key);
      buf[i] = c;
      add_exact (self, hits, buf, is_neighbour (c, key[i]) ? 45 : 90);
    }
  }
  for (gsize i = 1; i <= len; i++)
    for (char c = 'a' - 1; c <= 'z'; c++) {
      memcpy (buf, key, i);
      buf[i] = c < 'a' ? '\'' : c;
      strcpy (buf + i + 1, key + i);
      add_exact (self, hits, buf, c < 'a' ? 20 : 55);
    }
}

static int
by_score (gconstpointer a, gconstpointer b)
{
  const Hit *x = a, *y = b;
  return y->score != x->score ? y->score - x->score : (int) x->line - (int) y->line;
}

static char *
match_case (const char *typed, const char *word)
{
  gunichar first = g_utf8_get_char (typed);
  gboolean all_upper = g_utf8_strlen (typed, -1) > 1;

  for (const char *p = typed; *p; p = g_utf8_next_char (p))
    if (g_unichar_isalpha (g_utf8_get_char (p)) && !g_unichar_isupper (g_utf8_get_char (p)))
      all_upper = FALSE;
  if (all_upper)
    return g_utf8_strup (word, -1);
  if (g_unichar_isupper (first)) {
    GString *out = g_string_new (NULL);
    g_string_append_unichar (out, g_unichar_toupper (g_utf8_get_char (word)));
    g_string_append (out, g_utf8_next_char (word));
    return g_string_free (out, FALSE);
  }
  return g_strdup (word);
}

GStrv
kk_words_suggest (KkWords *self, const char *typed, guint n)
{
  g_autoptr (GArray) hits = g_array_new (FALSE, FALSE, sizeof (Hit));
  g_autoptr (GStrvBuilder) out = g_strv_builder_new ();
  char key[MAX_WORD * 2];
  gsize len;
  Hit best[8] = { 0 };
  guint n_best = 0;
  gboolean known;

  if (!*typed || strlen (typed) > MAX_WORD || !g_utf8_validate (typed, -1, NULL))
    return g_strv_builder_end (out);
  lower (typed, key, sizeof key);
  len = strlen (key);
  known = add_exact (self, hits, key, 0);

  /* Best completions: short prefixes match thousands of lines, so keep only the top few. */
  for (guint i = lower_bound (self, key); i < self->n; i++) {
    char word[MAX_WORD * 2];
    guint at;
    Hit hit = { i, 0 };

    lower (word_at (self, i), word, sizeof word);
    if (strncmp (word, key, len) != 0)
      break;
    if (!word[len])
      continue;
    hit.score = freq_at (self, i) - 10;
    for (at = n_best; at > 0 && best[at - 1].score < hit.score; at--)
      if (at < G_N_ELEMENTS (best))
        best[at] = best[at - 1];
    if (at < G_N_ELEMENTS (best)) {
      best[at] = hit;
      n_best = MIN (n_best + 1, G_N_ELEMENTS (best));
    }
  }
  for (guint i = 0; i < n_best; i++)
    add_hit (self, hits, best[i].line, best[i].score);
  if (len > 1 && g_str_is_ascii (key) && (!known || hits->len < n))
    add_corrections (self, hits, key);

  g_array_sort (hits, by_score);
  for (guint i = 0, given = 0; i < hits->len && given < n; i++) {
    g_autofree char *word = match_case (typed, word_at (self, g_array_index (hits, Hit, i).line));
    if (g_str_equal (word, typed))
      continue;
    g_strv_builder_add (out, word);
    given++;
  }
  return g_strv_builder_end (out);
}

const char *
kk_words_tail (const char *text)
{
  const char *start = text + strlen (text);

  while (start > text) {
    const char *prev = g_utf8_prev_char (start);
    gunichar c = g_utf8_get_char (prev);
    if (!g_unichar_isalpha (c) && c != '\'' && c != 0x2019)
      break;
    start = prev;
  }
  while (*start == '\'')
    start++;
  return start;
}
