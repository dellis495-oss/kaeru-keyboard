/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-snips.h"
#include "kk-snips-data.h"
#include <string.h>
#include <sys/random.h>

#define UPPER "ABCDEFGHJKLMNPQRSTUVWXYZ"
#define LOWER "abcdefghijkmnopqrstuvwxyz"
#define DIGITS "23456789"
#define SYMBOLS "!@#$%^&*-_=+?"

static const struct { const char *label, *description; gboolean secret; } GENS[KK_N_GENS] = {
  { "ISO Timestamp", "UTC time", FALSE },
  { "Unix Epoch", "Seconds since 1970", FALSE },
  { "UUID v4", "Random ID", FALSE },
  { "Password (20c)", "20 random characters", TRUE },
  { "Passphrase (4w)", "4 random words", TRUE },
  { "Hex Token (32c)", "128 random bits", TRUE },
};

const KkSnip *
kk_snips_builtin (KkSnipSet set)
{
  static const KkSnip *sets[] = { SHELL_SNIPPETS, GIT_DEV_SNIPPETS, REGEX_SQL_SNIPPETS };
  return sets[set % KK_N_SNIP_SETS];
}

const char *kk_gen_label (KkGen gen) { return GENS[gen % KK_N_GENS].label; }
const char *kk_gen_description (KkGen gen) { return GENS[gen % KK_N_GENS].description; }
gboolean kk_gen_is_secret (KkGen gen) { return GENS[gen % KK_N_GENS].secret; }

const char **
kk_gen_words (guint *n)
{
  *n = G_N_ELEMENTS (DICEWARE_WORDS);
  return DICEWARE_WORDS;
}

static void
random_bytes (guint8 *out, gsize len)
{
  if (getrandom (out, len, 0) != (gssize) len)
    g_error ("The system random generator failed");
}

static guint
random_below (guint n)
{
  guint32 v, limit = G_MAXUINT32 - G_MAXUINT32 % n;

  do
    random_bytes ((guint8 *) &v, sizeof v);
  while (v >= limit);
  return v % n;
}

static char
pick (const char *set)
{
  return set[random_below (strlen (set))];
}

static char *
random_hex (guint n)
{
  guint8 bytes[16];
  GString *out = g_string_new (NULL);

  random_bytes (bytes, n);
  for (guint i = 0; i < n; i++)
    g_string_append_printf (out, "%02x", bytes[i]);
  return g_string_free (out, FALSE);
}

static char *
password (void)
{
  char out[21] = { pick (UPPER), pick (LOWER), pick (DIGITS), pick (SYMBOLS) };

  for (int i = 4; i < 20; i++)
    out[i] = pick (UPPER LOWER DIGITS SYMBOLS);
  for (int i = 19; i > 0; i--) {
    int j = random_below (i + 1);
    char tmp = out[i];
    out[i] = out[j];
    out[j] = tmp;
  }
  return g_strdup (out);
}

char *
kk_gen_run (KkGen gen, gint64 now_seconds)
{
  switch (gen) {
  case KK_GEN_ISO_TIME: {
    g_autoptr (GDateTime) time = g_date_time_new_from_unix_utc (now_seconds);
    return g_date_time_format (time, "%Y-%m-%dT%H:%M:%SZ");
  }
  case KK_GEN_EPOCH:
    return g_strdup_printf ("%" G_GINT64_FORMAT, now_seconds);
  case KK_GEN_UUID:
    return g_uuid_string_random ();
  case KK_GEN_PASSWORD:
    return password ();
  case KK_GEN_PASSPHRASE: {
    const char *w[4];
    for (int i = 0; i < 4; i++)
      w[i] = DICEWARE_WORDS[random_below (G_N_ELEMENTS (DICEWARE_WORDS))];
    return g_strjoin ("-", w[0], w[1], w[2], w[3], NULL);
  }
  case KK_GEN_HEX_TOKEN:
    return random_hex (16);
  case KK_N_GENS:
    break;
  }
  return NULL;
}

static void
user_snip_free (gpointer data)
{
  KkUserSnip *snip = data;

  g_free (snip->id);
  g_free (snip->title);
  g_free (snip->body);
  g_free (snip);
}

static char *
derive_title (const char *body)
{
  g_auto (GStrv) lines = g_strsplit (body, "\n", -1);

  for (guint i = 0; lines[i]; i++) {
    g_strstrip (lines[i]);
    if (!*lines[i])
      continue;
    if (g_utf8_strlen (lines[i], -1) <= 28)
      return g_strdup (lines[i]);
    *g_utf8_offset_to_pointer (lines[i], 25) = '\0';
    return g_strconcat (lines[i], "...", NULL);
  }
  return g_strdup ("");
}

static char *
decode_field (const char *encoded)
{
  gsize len;
  g_autofree char *raw = (char *) g_base64_decode (encoded, &len);

  if ((*encoded && !len) || memchr (raw ? raw : "", 0, len) || !g_utf8_validate (raw ? raw : "", len, NULL))
    return NULL;
  return g_strndup (raw ? raw : "", len);
}

static gboolean
is_blank (const char *text)
{
  return !text[strspn (text, " \t\r\n")];
}

GPtrArray *
kk_user_snips_decode (const char *raw)
{
  GPtrArray *out = g_ptr_array_new_with_free_func (user_snip_free);
  g_auto (GStrv) lines = g_strsplit (raw ? raw : "", "\n", -1);

  for (guint i = 0; lines[i] && out->len < KK_USER_SNIPS_MAX; i++) {
    g_auto (GStrv) parts = g_strsplit (lines[i], "\t", -1);
    g_autofree char *id = NULL, *title = NULL, *body = NULL;
    KkUserSnip *snip;

    if (g_strv_length (parts) < 3)
      continue;
    id = decode_field (parts[0]);
    title = decode_field (parts[1]);
    body = decode_field (parts[2]);
    if (!id || !title || !body || is_blank (body))
      continue;
    snip = g_new0 (KkUserSnip, 1);
    snip->id = g_steal_pointer (&id);
    snip->title = is_blank (title) ? derive_title (body) : g_steal_pointer (&title);
    snip->body = g_steal_pointer (&body);
    g_ptr_array_add (out, snip);
  }
  return out;
}

char *
kk_user_snips_encode (GPtrArray *snips)
{
  GString *out = g_string_new (NULL);

  for (guint i = 0; i < snips->len; i++) {
    KkUserSnip *snip = g_ptr_array_index (snips, i);
    g_autofree char *id = g_base64_encode ((guchar *) snip->id, strlen (snip->id));
    g_autofree char *title = g_base64_encode ((guchar *) snip->title, strlen (snip->title));
    g_autofree char *body = g_base64_encode ((guchar *) snip->body, strlen (snip->body));
    g_string_append_printf (out, "%s%s\t%s\t%s", i ? "\n" : "", id, title, body);
  }
  return g_string_free (out, FALSE);
}

gboolean
kk_user_snips_add (GPtrArray *snips, const char *title, const char *body)
{
  KkUserSnip *snip;

  if (is_blank (body) || snips->len >= KK_USER_SNIPS_MAX)
    return FALSE;
  snip = g_new0 (KkUserSnip, 1);
  snip->id = g_uuid_string_random ();
  snip->title = title && !is_blank (title) ? g_strdup (title) : derive_title (body);
  snip->body = g_strdup (body);
  g_ptr_array_insert (snips, 0, snip);
  return TRUE;
}
