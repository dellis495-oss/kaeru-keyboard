/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-tools.h"
#include <string.h>

#define JSON_MAX_DEPTH 256

static const char *LABELS[KK_N_TOOLS] = {
  "Base64 Enc", "Base64 Dec", "URL Enc", "URL Dec", "Hex Enc", "Hex Dec", "SHA-256",
  "Strip Trackers", "Defang", "Refang",
  "JSON Pretty", "JSON Minify", "UPPER", "lower", "Trim Lines",
};

const char *
kk_tool_label (KkTool tool)
{
  return LABELS[tool % KK_N_TOOLS];
}

static char *
fail (char **error, const char *format, ...)
{
  va_list args;

  va_start (args, format);
  *error = g_strdup_vprintf (format, args);
  va_end (args);
  return NULL;
}

/* Decoded bytes can be anything; the keyboard can only type text. */
static char *
as_text (GByteArray *bytes, char **error)
{
  g_autoptr (GByteArray) owned = bytes;

  if (memchr (bytes->data, 0, bytes->len) || !g_utf8_validate ((char *) bytes->data, bytes->len, NULL))
    return fail (error, "The result is not text");
  return g_strndup ((char *) bytes->data, bytes->len);
}

static int
b64_value (char c)
{
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

static char *
base64_decode (const char *input, char **error)
{
  g_autoptr (GString) clean = g_string_new (NULL);
  GByteArray *out;

  for (const char *p = input; *p; p++)
    if (!g_ascii_isspace (*p))
      g_string_append_c (clean, *p);
  if (!clean->len)
    return fail (error, "Empty Base64 input");
  if (clean->len % 4 == 1)
    return fail (error, "Invalid Base64 length");
  while (clean->len % 4)
    g_string_append_c (clean, '=');

  for (gsize i = 0; i < clean->len; i++) {
    gboolean pad = clean->str[i] == '=';
    if (pad && (i < clean->len - 2 || (i == clean->len - 2 && clean->str[i + 1] != '=')))
      return fail (error, "Malformed Base64 padding");
    if (!pad && b64_value (clean->str[i]) < 0)
      return fail (error, "Invalid Base64 character");
  }

  out = g_byte_array_new ();
  for (gsize i = 0; i < clean->len; i += 4) {
    const char *c = clean->str + i;
    guint pads = (c[2] == '=') + (c[3] == '=');
    guint v = b64_value (c[0]) << 18 | b64_value (c[1]) << 12 |
              (c[2] == '=' ? 0 : b64_value (c[2])) << 6 | (c[3] == '=' ? 0 : b64_value (c[3]));
    guint8 bytes[3] = { v >> 16, v >> 8, v };
    g_byte_array_append (out, bytes, 3 - pads);
  }
  return as_text (out, error);
}

static char *
url_encode (const char *input)
{
  return g_uri_escape_string (input, NULL, FALSE);
}

static char *
url_decode (const char *input, char **error)
{
  g_autoptr (GByteArray) out = g_byte_array_new ();

  for (const char *p = input; *p; p++) {
    guint8 byte = *p == '+' ? ' ' : *p;
    if (*p == '%') {
      if (!p[1] || !p[2])
        return fail (error, "Truncated %% escape");
      if (!g_ascii_isxdigit (p[1]) || !g_ascii_isxdigit (p[2]))
        return fail (error, "Invalid %% escape");
      byte = g_ascii_xdigit_value (p[1]) << 4 | g_ascii_xdigit_value (p[2]);
      p += 2;
    }
    g_byte_array_append (out, &byte, 1);
  }
  return as_text (g_steal_pointer (&out), error);
}

static char *
hex_encode (const char *input)
{
  GString *out = g_string_new (NULL);

  for (const char *p = input; *p; p++)
    g_string_append_printf (out, "%02x", (guint8) *p);
  return g_string_free (out, FALSE);
}

static char *
hex_decode (const char *input, char **error)
{
  g_autoptr (GString) clean = g_string_new (NULL);
  GByteArray *out;

  while (g_ascii_isspace (*input))
    input++;
  if (g_ascii_strncasecmp (input, "0x", 2) == 0)
    input += 2;
  for (const char *p = input; *p; p++) {
    if (g_ascii_isspace (*p) || *p == ':' || *p == '-')
      continue;
    if (!g_ascii_isxdigit (*p))
      return fail (error, "Invalid hex character");
    g_string_append_c (clean, *p);
  }
  if (!clean->len)
    return fail (error, "Empty hex input");
  if (clean->len % 2)
    return fail (error, "Hex string must have even length");
  out = g_byte_array_new ();
  for (gsize i = 0; i < clean->len; i += 2) {
    guint8 byte = g_ascii_xdigit_value (clean->str[i]) << 4 | g_ascii_xdigit_value (clean->str[i + 1]);
    g_byte_array_append (out, &byte, 1);
  }
  return as_text (out, error);
}

static gboolean
is_tracker (const char *param)
{
  static const char *exact[] = {
    "fbclid", "gclid", "dclid", "gbraid", "wbraid", "msclkid", "yclid", "twclid", "ttclid",
    "li_fat_id", "si", "igsh", "igshid", "mkt_tok", "vero_id", "oly_enc_id", "oly_anon_id",
    "_hsenc", "_hsmi", "hsctatracking", "scid", "s_cid", "icid", "zanpid", "epik", "guccounter",
    "guce_referrer", "guce_referrer_sig", "spm", "ref_src", "ref_url", "fb_action_ids",
    "fb_action_types", "fb_source", "fb_ref", "wickedid", NULL
  };
  static const char *prefixes[] = { "utm_", "mc_", "hsa_", "ga_", "pk_", "mtm_" };
  g_autofree char *name = g_ascii_strdown (param, strcspn (param, "="));

  if (g_strv_contains (exact, name))
    return TRUE;
  for (guint i = 0; i < G_N_ELEMENTS (prefixes); i++)
    if (g_str_has_prefix (name, prefixes[i]))
      return TRUE;
  return FALSE;
}

static void
append_clean_url (GString *out, const char *url, gsize len)
{
  g_autofree char *copy = g_strndup (url, len);
  char *query = strchr (copy, '?'), *fragment;
  g_auto (GStrv) params = NULL;
  char separator = '?';

  if (!query) {
    g_string_append (out, copy);
    return;
  }
  *query++ = '\0';
  g_string_append (out, copy);
  fragment = strchr (query, '#');
  if (fragment)
    *fragment++ = '\0';
  params = g_strsplit (query, "&", -1);
  for (guint i = 0; params[i]; i++) {
    if (!*params[i] || is_tracker (params[i]))
      continue;
    g_string_append_c (out, separator);
    g_string_append (out, params[i]);
    separator = '&';
  }
  if (fragment)
    g_string_append_printf (out, "#%s", fragment);
}

static gboolean
clean_url_match (const GMatchInfo *match, GString *out, gpointer data)
{
  g_autofree char *url = g_match_info_fetch (match, 0);
  gsize len = strlen (url);

  while (len && strchr (".,;)]", url[len - 1]))
    len--;
  append_clean_url (out, url, len);
  g_string_append (out, url + len);
  return FALSE;
}

static char *
strip_trackers (const char *input)
{
  g_autoptr (GRegex) regex = g_regex_new ("\\bhttps?://[^\\s<>\"']+", G_REGEX_CASELESS, 0, NULL);
  GString *out;

  if (g_regex_match (regex, input, 0, NULL))
    return g_regex_replace_eval (regex, input, -1, 0, 0, clean_url_match, NULL, NULL);
  out = g_string_new (NULL);
  append_clean_url (out, input, strlen (input));
  return g_string_free (out, FALSE);
}

typedef struct { const char *pattern, *replacement; } Swap;

static char *
swap_all (const char *input, const Swap *swaps, guint n)
{
  char *text = g_strdup (input);

  for (guint i = 0; i < n; i++) {
    g_autoptr (GRegex) regex = g_regex_new (swaps[i].pattern, G_REGEX_CASELESS, 0, NULL);
    g_autofree char *old = text;
    text = g_regex_replace_literal (regex, old, -1, 0, swaps[i].replacement, 0, NULL);
  }
  return text;
}

static char *
defang (const char *input)
{
  static const Swap swaps[] = {
    { "https://", "hxxps[://]" }, { "http://", "hxxp[://]" }, { "ftp://", "fxp[://]" },
    { "(?<!\\[)\\.(?!\\])", "[.]" }, { "(?<!\\[)@(?!\\])", "[@]" },
  };
  return swap_all (input, swaps, G_N_ELEMENTS (swaps));
}

static char *
refang (const char *input)
{
  static const Swap swaps[] = {
    { "hxxps(\\[://\\]|://)", "https://" }, { "hxxp(\\[://\\]|://)", "http://" },
    { "fxp(\\[://\\]|://)", "ftp://" }, { "\\[://\\]", "://" },
    { "\\[\\.\\]|\\(\\.\\)", "." }, { "\\[@\\]|\\(@\\)", "@" },
  };
  return swap_all (input, swaps, G_N_ELEMENTS (swaps));
}

static char *
trim_lines (const char *input)
{
  g_auto (GStrv) lines = g_strsplit (input, "\n", -1);
  GString *out = g_string_new (NULL);

  for (guint i = 0; lines[i]; i++) {
    g_strstrip (lines[i]);
    if (!*lines[i])
      continue;
    if (out->len)
      g_string_append_c (out, '\n');
    g_string_append (out, lines[i]);
  }
  return g_string_free (out, FALSE);
}

/* JSON is checked and re-spaced, never rebuilt: numbers, escapes and key order stay as typed. */
typedef struct {
  const char *start, *p;
  GString    *out;
  gboolean    pretty;
  guint       depth;
  char      **error;
} Json;

static gboolean
json_fail (Json *j, const char *what)
{
  if (!*j->error)
    *j->error = g_strdup_printf ("%s at position %ld", what,
                                 g_utf8_pointer_to_offset (j->start, j->p) + 1);
  return FALSE;
}

static void
json_space (Json *j)
{
  while (*j->p && strchr (" \t\r\n", *j->p))
    j->p++;
}

static void
json_newline (Json *j)
{
  if (j->pretty)
    g_string_append_printf (j->out, "\n%*s", (int) j->depth * 2, "");
}

static gboolean
json_string (Json *j)
{
  const char *from = j->p;

  if (*j->p != '"')
    return json_fail (j, "Expected a string");
  for (j->p++; *j->p != '"'; j->p++) {
    if ((guint8) *j->p < 0x20)
      return json_fail (j, *j->p ? "Control character in string" : "Unterminated string");
    if (*j->p != '\\')
      continue;
    j->p++;
    if (*j->p == 'u') {
      for (int i = 0; i < 4; i++)
        if (!g_ascii_isxdigit (*++j->p))
          return json_fail (j, "Invalid \\u escape");
    } else if (!*j->p || !strchr ("\"\\/bfnrt", *j->p)) {
      return json_fail (j, "Invalid escape");
    }
  }
  j->p++;
  g_string_append_len (j->out, from, j->p - from);
  return TRUE;
}

static gboolean
json_digits (Json *j)
{
  if (!g_ascii_isdigit (*j->p))
    return json_fail (j, "Invalid number");
  while (g_ascii_isdigit (*j->p))
    j->p++;
  return TRUE;
}

static gboolean
json_number (Json *j)
{
  const char *from = j->p;

  if (*j->p == '-')
    j->p++;
  if (*j->p == '0')
    j->p++;
  else if (!json_digits (j))
    return FALSE;
  if (*j->p == '.' && (j->p++, !json_digits (j)))
    return FALSE;
  if (*j->p == 'e' || *j->p == 'E') {
    j->p++;
    if (*j->p == '+' || *j->p == '-')
      j->p++;
    if (!json_digits (j))
      return FALSE;
  }
  g_string_append_len (j->out, from, j->p - from);
  return TRUE;
}

static gboolean
json_value (Json *j)
{
  static const char *words[] = { "true", "false", "null" };
  char open = *j->p, close = open == '{' ? '}' : ']';

  if (open == '"')
    return json_string (j);
  if (open == '-' || g_ascii_isdigit (open))
    return json_number (j);
  for (guint i = 0; i < G_N_ELEMENTS (words); i++)
    if (g_str_has_prefix (j->p, words[i])) {
      g_string_append (j->out, words[i]);
      j->p += strlen (words[i]);
      return TRUE;
    }
  if (open != '{' && open != '[')
    return json_fail (j, open ? "Unexpected character" : "Unexpected end");
  if (j->depth >= JSON_MAX_DEPTH)
    return json_fail (j, "Nested too deeply");

  j->p++;
  g_string_append_c (j->out, open);
  json_space (j);
  if (*j->p == close) {
    j->p++;
    g_string_append_c (j->out, close);
    return TRUE;
  }
  j->depth++;
  for (;;) {
    json_newline (j);
    if (open == '{') {
      if (!json_string (j))
        return FALSE;
      json_space (j);
      if (*j->p != ':')
        return json_fail (j, "Expected ':'");
      j->p++;
      g_string_append (j->out, j->pretty ? ": " : ":");
      json_space (j);
    }
    if (!json_value (j))
      return FALSE;
    json_space (j);
    if (*j->p == close)
      break;
    if (*j->p != ',')
      return json_fail (j, "Expected ',' or a closing bracket");
    j->p++;
    g_string_append_c (j->out, ',');
    json_space (j);
  }
  j->p++;
  j->depth--;
  json_newline (j);
  g_string_append_c (j->out, close);
  return TRUE;
}

static char *
format_json (const char *input, gboolean pretty, char **error)
{
  g_autoptr (GString) out = g_string_new (NULL);
  Json j = { input, input, out, pretty, 0, error };

  json_space (&j);
  if (!json_value (&j))
    return NULL;
  json_space (&j);
  if (*j.p) {
    json_fail (&j, "Extra text");
    return NULL;
  }
  return g_string_free (g_steal_pointer (&out), FALSE);
}

char *
kk_tool_apply (KkTool tool, const char *input, char **error)
{
  g_autofree char *unused = NULL;

  if (!error)
    error = &unused;
  *error = NULL;
  if (!input || !*input)
    return fail (error, "Input is empty");
  switch (tool) {
  case KK_TOOL_BASE64_ENC: return g_base64_encode ((const guchar *) input, strlen (input));
  case KK_TOOL_BASE64_DEC: return base64_decode (input, error);
  case KK_TOOL_URL_ENC: return url_encode (input);
  case KK_TOOL_URL_DEC: return url_decode (input, error);
  case KK_TOOL_HEX_ENC: return hex_encode (input);
  case KK_TOOL_HEX_DEC: return hex_decode (input, error);
  case KK_TOOL_SHA256: return g_compute_checksum_for_string (G_CHECKSUM_SHA256, input, -1);
  case KK_TOOL_STRIP_TRACKERS: return strip_trackers (input);
  case KK_TOOL_DEFANG: return defang (input);
  case KK_TOOL_REFANG: return refang (input);
  case KK_TOOL_JSON_PRETTY: return format_json (input, TRUE, error);
  case KK_TOOL_JSON_MINIFY: return format_json (input, FALSE, error);
  case KK_TOOL_UPPER: return g_utf8_strup (input, -1);
  case KK_TOOL_LOWER: return g_utf8_strdown (input, -1);
  case KK_TOOL_TRIM_LINES: return trim_lines (input);
  case KK_N_TOOLS: break;
  }
  return fail (error, "Unknown tool");
}
