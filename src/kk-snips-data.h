/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Same tables as KaeruKeyboard's SnippetBank.kt. */
#pragma once
#include "kk-snips.h"

static const char *DICEWARE_WORDS[] = {
  "acorn", "agate", "alder", "amber", "anchor", "anise", "anvil", "apex",
  "arbor", "arrow", "aspen", "atlas", "atoll", "audio", "aurora", "axiom",
  "badge", "bamboo", "banjo", "barge", "basalt", "basin", "beacon", "beech",
  "belfry", "beryl", "bison", "blade", "blaze", "bloom", "bluff", "boulder",
  "bramble", "brass", "breeze", "briar", "bridge", "brook", "brush", "buoy",
  "cabin", "cactus", "cairn", "calyx", "camel", "canal", "canopy", "canyon",
  "caper", "carob", "carve", "cedar", "chalk", "charm", "chasm", "chime",
  "cider", "cinder", "cipher", "citron", "clasp", "cliff", "cloak", "clover",
  "cobalt", "cobra", "comet", "compass", "condor", "copper", "coral", "cornet",
  "cosmos", "cougar", "crane", "crater", "creek", "crest", "cricket", "crocus",
  "crown", "crypt", "crystal", "cypress", "dagger", "dahlia", "delta", "denim",
  "desert", "diode", "ditch", "dolphin", "domino", "dragon", "drift", "drum",
  "dune", "eagle", "earth", "ebony", "echo", "eddy", "egret", "elder",
  "elm", "ember", "emerald", "epoch", "equinox", "ermine", "estuary", "ether",
  "fable", "falcon", "fennel", "fern", "ferret", "fiddle", "field", "finch",
  "fjord", "flame", "flint", "flora", "flute", "forest", "forge", "fossil",
  "fox", "frond", "frost", "fungi", "gable", "galaxy", "garnet", "gecko",
  "geyser", "ginger", "glacier", "glade", "glint", "globe", "glyph", "gopher",
  "gorge", "grain", "granite", "gravel", "griffin", "grove", "gull", "harbor",
  "hawk", "hazel", "hearth", "heather", "helix", "hemlock", "heron", "hickory",
  "hill", "hollow", "honey", "horizon", "hornet", "husky", "hydra", "ibis",
  "icicle", "iguana", "indigo", "ingot", "inlet", "iris", "iron", "island",
  "ivory", "jackal", "jade", "jaguar", "jasper", "juniper", "kaeru", "kayak",
  "kelp", "kestrel", "kettle", "kiln", "kite", "knoll", "koala", "lagoon",
  "larch", "lark", "laser", "laurel", "lava", "ledge", "lemur", "lichen",
  "lilac", "linden", "linen", "linnet", "lizard", "locust", "lotus", "lumen",
  "lunar", "lupine", "lynx", "magnet", "magpie", "mallow", "mango", "mantis",
  "maple", "marble", "marsh", "marten", "meadow", "mesa", "meteor", "mica",
  "millet", "mint", "mirage", "mistral", "monarch", "moose", "moss", "moth",
  "mulch", "myrtle", "narwhal", "nebula", "nectar", "needle", "nettle", "newt",
  "nickel", "nimbus", "nomad", "north", "nutmeg", "oak", "oasis", "obsidian",
  "ochre", "olive", "onyx", "opal", "orbit", "orchid", "osprey", "otter",
};

static const KkSnip SHELL_SNIPPETS[] = {
  { "Listening Ports", "ss -tulnp" },
  { "Disk Usage (Top)", "du -xhd1 . | sort -hr | head -n 20" },
  { "Modified Last 24h", "find . -type f -mtime -1" },
  { "Tail Follow Logs", "tail -F -n 100 " },
  { "Grep Recursive", "grep -rnI --color=auto \"\" ." },
  { "Tar Gzip Archive", "tar -czvf archive.tar.gz " },
  { "Process Filter", "ps auxf | grep -i " },
  { "SHA-256 Checksum", "sha256sum " },
  { "SSH Local Forward", "ssh -N -L 8080:127.0.0.1:8080 user@host" },
  { "Tmux Attach / New", "tmux new -As main" },
  { NULL, NULL },
};

static const KkSnip GIT_DEV_SNIPPETS[] = {
  { "Git Status Short", "git status -sb" },
  { "Git Graph Log", "git log --oneline --graph --decorate -n 20" },
  { "Git Diff Staged", "git diff --staged" },
  { "Git Amend No-Edit", "git commit --amend --no-edit" },
  { "Git Stash Untracked", "git stash push -u -m \"\"" },
  { "Git Blame Range", "git blame -L 1,40 " },
  { "ADB Logcat Errors", "adb logcat -v time *:E" },
  { "JQ Pretty Print", "jq '.'" },
  { "Unified Diff", "diff -ruN a b" },
  { "Python Local Server", "python3 -m http.server 8000 --bind 127.0.0.1" },
  { NULL, NULL },
};

static const KkSnip REGEX_SQL_SNIPPETS[] = {
  { "IPv4 Regex", "\\b(?:(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)\\.){3}(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)\\b" },
  { "Email Regex", "[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}" },
  { "ISO Date Regex", "\\d{4}-\\d{2}-\\d{2}" },
  { "SHA-256 Hex Regex", "\\b[a-fA-F0-9]{64}\\b" },
  { "URL Regex", "https?://[^\\s\"'<>]+" },
  { "SQL Select Filter", "SELECT * FROM table_name WHERE col = '' ORDER BY id DESC LIMIT 50;" },
  { "SQL Group Count", "SELECT col, COUNT(*) AS cnt FROM table_name GROUP BY col ORDER BY cnt DESC;" },
  { "SQLite List Tables", "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name;" },
  { NULL, NULL },
};
