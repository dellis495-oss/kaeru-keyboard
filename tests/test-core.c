/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The cases from KaeruKeyboard's core/test, plus the ones the C port needs. */
#include "kk-clips.h"
#include "kk-snips.h"
#include "kk-term.h"
#include "kk-tools.h"
#include "kk-words.h"
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static gint64 fake_now;
static gint64 clock_fake (gpointer data) { return fake_now; }

static char *
clips_text (KkClips *clips, KkClipFilter filter)
{
  g_autoptr (GPtrArray) list = kk_clips_list (clips, filter);
  GString *out = g_string_new (NULL);

  for (guint i = 0; i < list->len; i++)
    g_string_append_printf (out, "%s%s", i ? "|" : "", ((KkClip *) g_ptr_array_index (list, i))->text);
  return g_string_free (out, FALSE);
}

#define ASSERT_CLIPS(clips, filter, expected) G_STMT_START { \
  g_autofree char *got = clips_text (clips, filter); g_assert_cmpstr (got, ==, expected); } G_STMT_END

static void
test_clips_order (void)
{
  KkClips *c = kk_clips_new (20, KK_TTL_5M, NULL, NULL);

  kk_clips_offer (c, "a");
  kk_clips_offer (c, "b");
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "b|a");
  kk_clips_offer (c, "a");
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "a|b");
  kk_clips_offer (c, "   \n\t ");
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "a|b");
  kk_clips_clear (c);
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "");
  for (int i = 1; i <= 25; i++) {
    g_autofree char *text = g_strdup_printf ("item-%d", i);
    kk_clips_offer (c, text);
  }
  {
    g_autoptr (GPtrArray) list = kk_clips_list (c, KK_CLIPS_ALL);
    g_assert_cmpuint (list->len, ==, 20);
    g_assert_cmpstr (((KkClip *) list->pdata[0])->text, ==, "item-25");
    g_assert_cmpstr (((KkClip *) list->pdata[19])->text, ==, "item-6");
  }
  kk_clips_free (c);
}

static void
test_clips_expiry (void)
{
  KkClips *c = kk_clips_new (3, KK_TTL_1M, clock_fake, NULL);

  fake_now = 0;
  kk_clips_offer (c, "a");
  fake_now = 59 * G_USEC_PER_SEC;
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "a");
  g_assert_cmpint (kk_clips_next_expiry_ms (c), >, 0);
  {
    g_autofree char *countdown = kk_clips_format_expiry (c);
    g_assert_nonnull (countdown);
    g_assert_true (g_str_has_prefix (countdown, "Next wipe:"));
  }
  fake_now = 60 * G_USEC_PER_SEC;
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "");
  g_assert_null (kk_clips_format_expiry (c));

  kk_clips_set_ttl (c, KK_TTL_LOCK);
  kk_clips_offer (c, "stay");
  fake_now += 3600LL * G_USEC_PER_SEC;
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "stay");
  g_assert_cmpint (kk_clips_next_expiry_ms (c), ==, -1);
  {
    g_autofree char *stay_txt = kk_clips_format_expiry (c);
    g_assert_cmpstr (stay_txt, ==, "Kept until lock");
  }
  kk_clips_clear (c);

  kk_clips_set_ttl (c, KK_TTL_1M);
  kk_clips_offer (c, "keep");
  g_assert_true (kk_clips_toggle_pin (c, "keep"));
  kk_clips_offer (c, "e1");
  kk_clips_offer (c, "e2");
  kk_clips_offer (c, "e3");
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "keep|e3|e2");
  kk_clips_offer (c, "keep");
  fake_now += 120 * G_USEC_PER_SEC;
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "keep");
  g_assert_cmpint (kk_clips_next_expiry_ms (c), ==, -1);
  kk_clips_clear (c);
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "");
  kk_clips_free (c);
}

static void
test_clips_filters (void)
{
  KkClips *c = kk_clips_new (20, KK_TTL_5M, NULL, NULL);
  g_autofree char *line = kk_text_single_line ("  line one\n  line two\r\n ");

  kk_clips_offer (c, "plain note");
  kk_clips_offer (c, "https://example.org/test?x=1");
  kk_clips_offer (c, "git status -sb");
  kk_clips_toggle_pin (c, "plain note");
  ASSERT_CLIPS (c, KK_CLIPS_URLS, "https://example.org/test?x=1");
  ASSERT_CLIPS (c, KK_CLIPS_CODE, "git status -sb");
  ASSERT_CLIPS (c, KK_CLIPS_PINNED, "plain note");
  g_assert_true (kk_clips_remove (c, "git status -sb"));
  g_assert_false (kk_clips_remove (c, "nonexistent"));
  ASSERT_CLIPS (c, KK_CLIPS_ALL, "plain note|https://example.org/test?x=1");
  g_assert_cmpstr (line, ==, "line one line two");
  kk_clips_free (c);
}

static void
test_term_rows (void)
{
  for (int p = 0; p < KK_N_PROFILES; p++) {
    const KkTermKey *keys = kk_profile_keys (p);
    for (int i = 0; i < KK_TERM_KEYS; i++) {
      g_assert_nonnull (keys[i].label);
      g_assert_true (keys[i].sticky || keys[i].keysym);
      g_assert_true (!keys[i].long_label == !keys[i].long_keysym);
    }
  }
  g_assert_cmpint (kk_profile_next (KK_PROFILE_TMUX), ==, KK_PROFILE_SHELL);
}

static void
test_term_mods (void)
{
  KkMods m = { 0 };

  kk_mods_tap (&m, KK_CTRL, FALSE);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_ONCE);
  kk_mods_consume (&m);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_OFF);
  kk_mods_tap (&m, KK_CTRL, FALSE);
  kk_mods_tap (&m, KK_CTRL, TRUE);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_LOCKED);
  kk_mods_consume (&m);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_LOCKED);
  kk_mods_tap (&m, KK_CTRL, FALSE);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_OFF);
  kk_mods_tap (&m, KK_ALT, FALSE);
  kk_mods_tap (&m, KK_ALT, FALSE);
  g_assert_cmpint (m.alt, ==, KK_MOD_OFF);
}

static void
test_term_encode (void)
{
  const KkTermKey *shell = kk_profile_keys (KK_PROFILE_SHELL);
  const KkTermKey *tmux = kk_profile_keys (KK_PROFILE_TMUX);
  KkMods m = { 0 };
  KkOutput o;

  g_assert_false (kk_term_encode (&shell[0], FALSE, &m, &o));
  g_assert_true (kk_term_encode (&shell[2], FALSE, &m, &o));
  g_assert_cmpuint (o.keysym, ==, XKB_KEY_Escape);
  g_assert_true (kk_term_encode (&shell[8], FALSE, &m, &o));
  g_assert_cmpstr (o.text, ==, "|");
  g_assert_true (kk_term_encode (&shell[8], TRUE, &m, &o));
  g_assert_cmpstr (o.text, ==, "&");
  g_assert_true (kk_term_encode (&shell[4], TRUE, &m, &o));
  g_assert_cmpuint (o.keysym, ==, XKB_KEY_Home);

  m.ctrl = KK_MOD_ONCE;
  g_assert_true (kk_term_encode (&shell[4], FALSE, &m, &o));
  g_assert_cmpuint (o.keysym, ==, XKB_KEY_Left);
  g_assert_cmpuint (o.mods, ==, KK_CTRL);
  g_assert_cmpint (m.ctrl, ==, KK_MOD_OFF);

  g_assert_true (kk_term_encode (&tmux[9], FALSE, &m, &o));
  g_assert_cmpuint (o.keysym, ==, 'c');
  g_assert_cmpuint (o.mods, ==, KK_CTRL);
  g_assert_cmpstr (o.text, ==, "");

  m.ctrl = KK_MOD_ONCE;
  kk_char_encode ('C', &m, &o);
  g_assert_cmpuint (o.keysym, ==, 'c');
  m.alt = KK_MOD_ONCE;
  kk_char_encode ('B', &m, &o);
  g_assert_cmpuint (o.keysym, ==, 'B');
  g_assert_cmpuint (o.mods, ==, KK_ALT);
  kk_char_encode (0x1f438, &m, &o);
  g_assert_cmpstr (o.text, ==, "🐸");
}

static void
ok (KkTool tool, const char *in, const char *expected)
{
  g_autofree char *error = NULL;
  g_autofree char *out = kk_tool_apply (tool, in, &error);

  g_assert_cmpstr (error, ==, NULL);
  g_assert_cmpstr (out, ==, expected);
}

static void
err (KkTool tool, const char *in)
{
  g_autofree char *error = NULL;
  g_autofree char *out = kk_tool_apply (tool, in, &error);

  g_assert_cmpstr (out, ==, NULL);
  g_assert_nonnull (error);
}

static void
test_tools_codec (void)
{
  ok (KK_TOOL_BASE64_ENC, "hello world", "aGVsbG8gd29ybGQ=");
  ok (KK_TOOL_BASE64_DEC, "aGVsbG8gd29ybGQ=", "hello world");
  ok (KK_TOOL_BASE64_DEC, "aGVsbG8g\nd29ybGQ", "hello world");
  ok (KK_TOOL_BASE64_ENC, "Ryū Kaeru 🐸", "UnnFqyBLYWVydSDwn5C4");
  ok (KK_TOOL_BASE64_DEC, "UnnFqyBLYWVydSDwn5C4", "Ryū Kaeru 🐸");
  ok (KK_TOOL_BASE64_DEC, "Pz8_", "???");
  err (KK_TOOL_BASE64_DEC, "!!!invalid!!!");
  err (KK_TOOL_BASE64_DEC, "aG=sbG8=");
  err (KK_TOOL_BASE64_DEC, "aGVsb");
  err (KK_TOOL_BASE64_DEC, "/////w==");
  err (KK_TOOL_BASE64_DEC, "AAAA");
  err (KK_TOOL_BASE64_DEC, "====");

  ok (KK_TOOL_URL_ENC, "hello world&a=1", "hello%20world%26a%3D1");
  ok (KK_TOOL_URL_ENC, "ū~/", "%C5%AB~%2F");
  ok (KK_TOOL_URL_DEC, "hello%20world%26a%3D1", "hello world&a=1");
  ok (KK_TOOL_URL_DEC, "a+b", "a b");
  err (KK_TOOL_URL_DEC, "bad%2");
  err (KK_TOOL_URL_DEC, "bad%ZZ");
  err (KK_TOOL_URL_DEC, "nul%00");

  ok (KK_TOOL_HEX_ENC, "kaeru", "6b61657275");
  ok (KK_TOOL_HEX_DEC, "6b61657275", "kaeru");
  ok (KK_TOOL_HEX_DEC, "0x6B:61:65:72:75", "kaeru");
  err (KK_TOOL_HEX_DEC, "abc");
  err (KK_TOOL_HEX_DEC, "zzzz");
  ok (KK_TOOL_SHA256, "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  err (KK_TOOL_SHA256, "");
}

static void
test_tools_privacy (void)
{
  const char *ioc = "https://malicious.example.org/path?a=1 and admin@evil.org";
  const char *fanged = "hxxps[://]malicious[.]example[.]org/path?a=1 and admin[@]evil[.]org";

  ok (KK_TOOL_STRIP_TRACKERS,
      "https://example.com/post?id=42&utm_source=x&fbclid=abc123&gclid=xyz&si=99&igsh=foo&page=2#top",
      "https://example.com/post?id=42&page=2#top");
  ok (KK_TOOL_STRIP_TRACKERS, "https://example.com/clean?utm_medium=social&mc_cid=123#sec",
      "https://example.com/clean#sec");
  ok (KK_TOOL_STRIP_TRACKERS, "Check https://ex.io/a?utm_campaign=q1&k=v.", "Check https://ex.io/a?k=v.");
  ok (KK_TOOL_STRIP_TRACKERS, "ex.io/a?utm_source=x&k=v", "ex.io/a?k=v");
  ok (KK_TOOL_STRIP_TRACKERS, "no link here", "no link here");
  ok (KK_TOOL_DEFANG, ioc, fanged);
  ok (KK_TOOL_DEFANG, fanged, fanged);
  ok (KK_TOOL_REFANG, fanged, ioc);
}

static void
test_tools_format (void)
{
  const char *mini = "{\"b\":[1,true,null,\"hi\\n\"],\"a\":{\"k\":3.14}}";
  g_autofree char *deep = g_strnfill (5000, '[');

  ok (KK_TOOL_JSON_MINIFY, "{\"b\": [1, true, null, \"hi\\n\"], \"a\": {\"k\": 3.14}}", mini);
  ok (KK_TOOL_JSON_PRETTY, mini,
      "{\n  \"b\": [\n    1,\n    true,\n    null,\n    \"hi\\n\"\n  ],\n  \"a\": {\n    \"k\": 3.14\n  }\n}");
  ok (KK_TOOL_JSON_PRETTY, "{ \"a\" : [ ] , \"b\":{} }", "{\n  \"a\": [],\n  \"b\": {}\n}");
  ok (KK_TOOL_JSON_MINIFY, "1.50e+10", "1.50e+10");
  ok (KK_TOOL_JSON_MINIFY, "\"\\u00e9\"", "\"\\u00e9\"");
  err (KK_TOOL_JSON_PRETTY, "{bad json");
  err (KK_TOOL_JSON_PRETTY, "[1,]");
  err (KK_TOOL_JSON_PRETTY, "[01]");
  err (KK_TOOL_JSON_PRETTY, "\"open");
  err (KK_TOOL_JSON_PRETTY, "\"\\u12");
  err (KK_TOOL_JSON_PRETTY, "\"\\");
  err (KK_TOOL_JSON_PRETTY, "[1] x");
  err (KK_TOOL_JSON_PRETTY, deep);
  ok (KK_TOOL_UPPER, "Kaeru Ops", "KAERU OPS");
  ok (KK_TOOL_LOWER, "Kaeru Ops", "kaeru ops");
  ok (KK_TOOL_TRIM_LINES, "  one  \n\n\t two\r\n   \nthree  ", "one\ntwo\nthree");
}

static void
test_snips_builtin (void)
{
  guint sizes[KK_N_SNIP_SETS] = { 10, 10, 8 }, n;
  const char **words = kk_gen_words (&n);
  g_autoptr (GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);

  for (int s = 0; s < KK_N_SNIP_SETS; s++) {
    guint count = 0;
    for (const KkSnip *snip = kk_snips_builtin (s); snip->title; snip++, count++)
      g_assert_nonnull (snip->body);
    g_assert_cmpuint (count, ==, sizes[s]);
  }
  for (guint i = 0; i < n; i++)
    g_hash_table_add (seen, (gpointer) words[i]);
  g_assert_cmpuint (g_hash_table_size (seen), ==, 256);
}

static void
test_snips_generate (void)
{
  g_autofree char *iso = kk_gen_run (KK_GEN_ISO_TIME, 1797346800);
  g_autofree char *epoch = kk_gen_run (KK_GEN_EPOCH, 1797346800);

  g_assert_cmpstr (iso, ==, "2026-12-15T15:00:00Z");
  g_assert_cmpstr (epoch, ==, "1797346800");
  for (int i = 0; i < 200; i++) {
    g_autofree char *uuid = kk_gen_run (KK_GEN_UUID, 0);
    g_autofree char *pw = kk_gen_run (KK_GEN_PASSWORD, 0);
    g_autofree char *phrase = kk_gen_run (KK_GEN_PASSPHRASE, 0);
    g_autofree char *hex = kk_gen_run (KK_GEN_HEX_TOKEN, 0);
    g_assert_true (g_regex_match_simple ("^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$", uuid, 0, 0));
    g_assert_true (g_regex_match_simple ("^(?=.*[A-Z])(?=.*[a-z])(?=.*[0-9])(?=.*[^A-Za-z0-9]).{20}$", pw, 0, 0));
    g_assert_true (g_regex_match_simple ("^[a-z]+(-[a-z]+){3}$", phrase, 0, 0));
    g_assert_true (g_regex_match_simple ("^[0-9a-f]{32}$", hex, 0, 0));
  }
}

static void
test_snips_user (void)
{
  g_autoptr (GPtrArray) snips = kk_user_snips_decode (NULL);
  g_autoptr (GPtrArray) again = NULL, junk = kk_user_snips_decode ("corrupt-line\n\t\t\nx\ty\tz");
  g_autofree char *raw = NULL;
  KkUserSnip *snip;

  g_assert_cmpuint (junk->len, ==, 0);
  g_assert_cmpuint (snips->len, ==, 0);
  g_assert_true (kk_user_snips_add (snips, "Multiline\tSQL", "SELECT *\nFROM logs\nWHERE msg = 'ok';"));
  g_assert_true (kk_user_snips_add (snips, "", "\n echo \"Ryū Kaeru\" and a good deal more 🐸"));
  g_assert_false (kk_user_snips_add (snips, "x", " \n"));
  raw = kk_user_snips_encode (snips);
  again = kk_user_snips_decode (raw);
  g_assert_cmpuint (again->len, ==, 2);
  snip = again->pdata[1];
  g_assert_cmpstr (snip->title, ==, "Multiline\tSQL");
  g_assert_cmpstr (snip->body, ==, "SELECT *\nFROM logs\nWHERE msg = 'ok';");
  snip = again->pdata[0];
  g_assert_cmpstr (snip->title, ==, "echo \"Ryū Kaeru\" and a go...");
  while (snips->len < KK_USER_SNIPS_MAX)
    g_assert_true (kk_user_snips_add (snips, "t", "b"));
  g_assert_false (kk_user_snips_add (snips, "t", "b"));
}

static gboolean
suggests (KkWords *words, const char *typed, const char *expected)
{
  g_auto (GStrv) got = kk_words_suggest (words, typed, 3);
  g_autofree char *all = g_strjoinv (", ", got);

  g_test_message ("%s -> %s", typed, all);
  return g_strv_contains ((const char *const *) got, expected);
}

static void
test_words (void)
{
  g_autofree char *path = g_test_build_filename (G_TEST_DIST, "..", "data", "words.tsv", NULL);
  g_autoptr (GError) error = NULL;
  KkWords *words = kk_words_new (path, &error);
  g_auto (GStrv) none = NULL, odd = NULL;
  gint64 start;

  g_assert_no_error (error);
  g_assert_cmpuint (kk_words_count (words), >, 150000);
  g_assert_true (kk_words_contains (words, "hello"));
  g_assert_true (kk_words_contains (words, "THE"));
  g_assert_false (kk_words_contains (words, "helloo"));
  g_assert_true (suggests (words, "hel", "help"));
  g_assert_true (suggests (words, "teh", "the"));
  g_assert_true (suggests (words, "Teh", "The"));
  g_assert_true (suggests (words, "dont", "don't"));
  g_assert_true (suggests (words, "becuase", "because"));
  g_assert_true (suggests (words, "keybiard", "keyboard"));
  g_assert_true (suggests (words, "HEL", "HELP"));
  none = kk_words_suggest (words, "", 3);
  g_assert_cmpuint (g_strv_length (none), ==, 0);
  odd = kk_words_suggest (words, "🐸", 3);
  g_assert_cmpstr (kk_words_tail ("say hel"), ==, "hel");
  g_assert_cmpstr (kk_words_tail ("don't"), ==, "don't");
  g_assert_cmpstr (kk_words_tail ("done. "), ==, "");
  g_assert_cmpstr (kk_words_tail (""), ==, "");

  start = g_get_monotonic_time ();
  for (int i = 0; i < 20; i++) {
    g_auto (GStrv) a = kk_words_suggest (words, "s", 3);
    g_auto (GStrv) b = kk_words_suggest (words, "keybiard", 3);
  }
  g_test_message ("average %.2f ms per suggestion", (g_get_monotonic_time () - start) / 40000.0);
  kk_words_free (words);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/clips/order", test_clips_order);
  g_test_add_func ("/clips/expiry", test_clips_expiry);
  g_test_add_func ("/clips/filters", test_clips_filters);
  g_test_add_func ("/term/rows", test_term_rows);
  g_test_add_func ("/term/mods", test_term_mods);
  g_test_add_func ("/term/encode", test_term_encode);
  g_test_add_func ("/tools/codec", test_tools_codec);
  g_test_add_func ("/tools/privacy", test_tools_privacy);
  g_test_add_func ("/tools/format", test_tools_format);
  g_test_add_func ("/snips/builtin", test_snips_builtin);
  g_test_add_func ("/snips/generate", test_snips_generate);
  g_test_add_func ("/snips/user", test_snips_user);
  g_test_add_func ("/words", test_words);
  return g_test_run ();
}
