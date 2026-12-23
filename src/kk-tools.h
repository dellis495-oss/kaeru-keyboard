/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Offline text tools. Port of KaeruKeyboard's TextTools. */
#pragma once
#include <glib.h>

typedef enum {
  KK_TOOL_BASE64_ENC, KK_TOOL_BASE64_DEC, KK_TOOL_URL_ENC, KK_TOOL_URL_DEC,
  KK_TOOL_HEX_ENC, KK_TOOL_HEX_DEC, KK_TOOL_SHA256,
  KK_TOOL_STRIP_TRACKERS, KK_TOOL_DEFANG, KK_TOOL_REFANG,
  KK_TOOL_JSON_PRETTY, KK_TOOL_JSON_MINIFY, KK_TOOL_UPPER, KK_TOOL_LOWER, KK_TOOL_TRIM_LINES,
  KK_N_TOOLS
} KkTool;

const char *kk_tool_label (KkTool tool);
/* The result, or NULL with *error set to a sentence for the user. Both are newly allocated. */
char       *kk_tool_apply (KkTool tool, const char *input, char **error);
