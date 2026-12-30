/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only */
#include "kk-view.h"
#include <math.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define LONG_PRESS_MS 380
#define REPEAT_MS 45
#define DOUBLE_TAP_US (320 * 1000)
#define SLIDE_STEP 14
#define SLIDE_START 18
#define TERM_HEIGHT 40
#define NUMBER_HEIGHT 44
#define ROW_HEIGHT 52
#define PAD_X 8
#define PAD_BOTTOM 10
#define MAX_KEYS 64
#define MAX_ALTS 20
#define MAX_PRESSES 5

typedef enum { KEY_CHAR, KEY_SHIFT, KEY_BACKSPACE, KEY_SPACE, KEY_ENTER, KEY_PAGE, KEY_TERM, KEY_SUGGESTION } KeyType;
typedef enum { PAGE_LETTERS, PAGE_SYMBOLS, PAGE_MORE } Page;
typedef enum { SHIFT_OFF, SHIFT_ONCE, SHIFT_LOCKED } Shift;

typedef struct {
  KeyType     type;
  const char *label;
  const char *alts;      /* long-press characters, space separated */
  int         arg;       /* page, terminal key or suggestion number */
  double      x, y, w, h;
} Key;

typedef struct {
  gboolean used;
  gpointer sequence;     /* NULL: mouse */
  int      key;
  double   x0, y0, x, y;
  guint    timer;
  gboolean done;         /* already acted; release does nothing */
  gboolean sliding;
  int      slid;
  int      n_alts, alt;  /* open bubble */
} Press;

struct _KkView {
  KkViewFuncs funcs;
  gpointer    data;
  GtkWidget  *area, *popup;

  Key         keys[MAX_KEYS];
  guint       n_keys;
  Press       presses[MAX_PRESSES];

  Page        page;
  gboolean    back_to_letters; /* a symbol was typed: space returns to the letters */
  Shift       shift;
  gboolean    shift_auto;
  gint64      shift_tapped, mod_tapped;
  guint       mod_tapped_which;

  gboolean    terminal, number_row;
  KkProfile   profile;
  KkMods      mods;
  double      factor;
  char       *words[KK_SUGGESTIONS];
};

static const char *PAGE_LABELS[] = { "ABC", "?123", "=\\<" };

static const struct { const char *key, *alts; } ALTS[] = {
  { "a", "à á â ä æ ã å ā" }, { "o", "ó ô ö ò œ ø ō õ" }, { "e", "é è ê ë ē" }, { "u", "ú û ü ù ū" },
  { "i", "í î ï ī ì" }, { "n", "ñ" }, { "c", "ç" }, { "s", "ß" },
  { ".", ", ? ! # ) ( / ; ' @ : - \" + % &" },
  { "1", "¹ ½ ⅓ ¼ ⅛" }, { "2", "² ⅔" }, { "3", "³ ¾ ⅜" }, { "4", "⁴" }, { "5", "⅝" }, { "7", "⅞" }, { "0", "ⁿ ∅" },
  { "$", "€ £ ¥ ¢ ₱" }, { "-", "_ – — ·" }, { "+", "±" }, { "(", "< { [" }, { ")", "> } ]" }, { "*", "† ‡ ★" },
  { "\"", "“ ” « »" }, { "'", "‘ ’ ‹ ›" }, { "!", "¡" }, { "?", "¿" }, { "%", "‰" }, { "#", "№" }, { "=", "∞ ≠ ≈" },
  { "•", "♪ ♥ ♠ ♦ ♣" }, { "<", "‹ ≤ «" }, { ">", "› ≥ »" }, { "¶", "§" }, { "°", "′ ″" }, { "^", "↑ ↓ ← →" }, { "π", "Π" },
};

static void
set_colour (cairo_t *cr, guint rgb)
{
  cairo_set_source_rgb (cr, (rgb >> 16 & 255) / 255.0, (rgb >> 8 & 255) / 255.0, (rgb & 255) / 255.0);
}

static void
rounded (cairo_t *cr, double x, double y, double w, double h, double r)
{
  cairo_new_sub_path (cr);
  cairo_arc (cr, x + w - r, y + r, r, -G_PI_2, 0);
  cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI_2);
  cairo_arc (cr, x + r, y + h - r, r, G_PI_2, G_PI);
  cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI_2);
  cairo_close_path (cr);
}

static void
draw_text (KkView *self, cairo_t *cr, const char *text, double size, gboolean bold,
           double x, double y, double w, double h)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (self->area, text);
  g_autoptr (PangoFontDescription) font = pango_font_description_from_string ("Sans");
  int tw, th;

  pango_font_description_set_absolute_size (font, size * PANGO_SCALE);
  if (bold)
    pango_font_description_set_weight (font, PANGO_WEIGHT_BOLD);
  pango_layout_set_font_description (layout, font);
  pango_layout_get_pixel_size (layout, &tw, &th);
  if (tw > w) {
    pango_layout_set_width (layout, w * PANGO_SCALE);
    pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_MIDDLE);
    tw = w;
  }
  cairo_move_to (cr, x + (w - tw) / 2, y + (h - th) / 2);
  pango_cairo_show_layout (cr, layout);
}

/* Layout */

static double
row_height (KkView *self, double base)
{
  return round (base * self->factor);
}

static int
total_height (KkView *self)
{
  return row_height (self, TERM_HEIGHT) + (self->number_row ? row_height (self, NUMBER_HEIGHT) : 0) +
         4 * row_height (self, ROW_HEIGHT) + PAD_BOTTOM;
}

static double
add (KkView *self, KeyType type, const char *label, int arg, double x, double y, double w, double h)
{
  Key *key = &self->keys[self->n_keys++];

  g_assert (self->n_keys <= MAX_KEYS);
  *key = (Key) { type, label, NULL, arg, x, y, w, h };
  if (type == KEY_CHAR)
    for (guint i = 0; i < G_N_ELEMENTS (ALTS); i++)
      if (g_str_equal (ALTS[i].key, label))
        key->alts = ALTS[i].alts;
  return x + w;
}

/* One character key per character of chars. Labels must outlive the layout, so intern them. */
static double
add_chars (KkView *self, const char *chars, double x, double y, double w, double h)
{
  for (; *chars; chars = g_utf8_next_char (chars)) {
    char label[7] = { 0 };
    g_unichar_to_utf8 (g_utf8_get_char (chars), label);
    x = add (self, KEY_CHAR, g_intern_string (label), 0, x, y, w, h);
  }
  return x;
}

static void
cancel_presses (KkView *self)
{
  for (guint i = 0; i < MAX_PRESSES; i++) {
    g_clear_handle_id (&self->presses[i].timer, g_source_remove);
    self->presses[i].used = FALSE;
  }
  gtk_widget_queue_draw (self->popup);
}

static double
side_pad (double w)
{
  return w > 640 ? MAX ((double) PAD_X, (w - 620.0) / 2.0) : PAD_X;
}

static void
build (KkView *self)
{
  double w = gtk_widget_get_allocated_width (self->area);
  double pad_x = side_pad (w);
  double inner = MAX (1.0, w - 2 * pad_x), u = inner / 10, y = 0, x;
  double row = row_height (self, ROW_HEIGHT), h = row_height (self, TERM_HEIGHT);

  cancel_presses (self);
  self->n_keys = 0;
  if (self->terminal) {
    const KkTermKey *keys = kk_profile_keys (self->profile);
    for (int i = 0; i < KK_TERM_KEYS; i++)
      add (self, KEY_TERM, keys[i].label, i, pad_x + i * inner / KK_TERM_KEYS, y, inner / KK_TERM_KEYS, h);
  } else {
    for (int i = 0; i < KK_SUGGESTIONS; i++)
      add (self, KEY_SUGGESTION, self->words[i] ? self->words[i] : "", i, pad_x + i * inner / KK_SUGGESTIONS, y, inner / KK_SUGGESTIONS, h);
  }
  y += h;

  if (self->number_row) {
    h = row_height (self, NUMBER_HEIGHT);
    add_chars (self, "1234567890", pad_x, y, u, h);
    y += h;
  }
  if (self->page == PAGE_LETTERS) {
    add_chars (self, "qwertyuiop", pad_x, y, u, row);
    add_chars (self, "asdfghjkl", pad_x + u / 2, y + row, u, row);
    x = add (self, KEY_SHIFT, "⇧", 0, pad_x, y + 2 * row, 1.5 * u, row);
    x = add_chars (self, "zxcvbnm", x, y + 2 * row, u, row);
  } else {
    gboolean symbols = self->page == PAGE_SYMBOLS;
    add_chars (self, symbols && !self->number_row ? "1234567890" : "~`|•√π÷×¶∆", pad_x, y, u, row);
    add_chars (self, symbols ? "@#$_&-+()/" : "£¢€¥^°={}\\", pad_x, y + row, u, row);
    x = add (self, KEY_PAGE, PAGE_LABELS[symbols ? PAGE_MORE : PAGE_SYMBOLS],
             symbols ? PAGE_MORE : PAGE_SYMBOLS, pad_x, y + 2 * row, 1.5 * u, row);
    x = add_chars (self, symbols ? "*\"':;!?" : "%©®™℅[]", x, y + 2 * row, u, row);
  }
  add (self, KEY_BACKSPACE, "⌫", 0, x, y + 2 * row, pad_x + inner - x, row);

  y += 3 * row;
  x = self->page == PAGE_LETTERS
    ? add (self, KEY_PAGE, PAGE_LABELS[PAGE_SYMBOLS], PAGE_SYMBOLS, pad_x, y, 1.5 * u, row)
    : add (self, KEY_PAGE, PAGE_LABELS[PAGE_LETTERS], PAGE_LETTERS, pad_x, y, 1.5 * u, row);
  x = add_chars (self, self->page == PAGE_MORE ? "<" : ",", x, y, u, row);
  x = add (self, KEY_SPACE, "", 0, x, y, 5 * u, row);
  x = add_chars (self, self->page == PAGE_MORE ? ">" : ".", x, y, u, row);
  add (self, KEY_ENTER, "⏎", 0, x, y, pad_x + inner - x, row);
  gtk_widget_queue_draw (self->area);
}

static void
rebuild (KkView *self)
{
  gtk_widget_set_size_request (self->area, -1, total_height (self));
  build (self);
}

static void
on_size (GtkWidget *area, GdkRectangle *rect, KkView *self)
{
  build (self);
}

/* The nearest key, so a tap between two keys is never lost. */
static int
key_at (KkView *self, double x, double y)
{
  double best = G_MAXDOUBLE;
  int found = -1;

  for (guint i = 0; i < self->n_keys; i++) {
    Key *key = &self->keys[i];
    double dx = MAX (MAX (key->x - x, x - (key->x + key->w)), 0);
    double dy = MAX (MAX (key->y - y, y - (key->y + key->h)), 0);
    double d = dx * dx + dy * dy;
    if (d < best) {
      best = d;
      found = i;
    }
  }
  return best <= 30 * 30 ? found : -1;
}

/* What a character key types right now. */
static char *
shown (KkView *self, const char *label)
{
  gunichar c = g_utf8_get_char (label);
  char out[7] = { 0 };

  if (self->shift != SHIFT_OFF && self->page == PAGE_LETTERS && g_unichar_islower (c))
    c = g_unichar_toupper (c);
  g_unichar_to_utf8 (c, out);
  return g_strdup (out);
}

/* Drawing */

static gboolean
is_pressed (KkView *self, guint key)
{
  for (guint i = 0; i < MAX_PRESSES; i++)
    if (self->presses[i].used && self->presses[i].key == (int) key)
      return TRUE;
  return FALSE;
}

static void
draw_key (KkView *self, cairo_t *cr, guint i)
{
  Key *key = &self->keys[i];
  gboolean down = is_pressed (self, i);

  if (key->type == KEY_SUGGESTION) {
    if (!*key->label)
      return;
    if (down) {
      rounded (cr, key->x + 4, key->y + 4, key->w - 8, key->h - 8, 8);
      set_colour (cr, 0x172230);
      cairo_fill (cr);
    }
    if (key->arg > 0) {
      set_colour (cr, 0x1D2938);
      cairo_set_line_width (cr, 1);
      cairo_move_to (cr, floor (key->x) + .5, key->y + key->h * 0.24);
      cairo_line_to (cr, floor (key->x) + .5, key->y + key->h * 0.76);
      cairo_stroke (cr);
    }
    set_colour (cr, key->arg == 0 ? 0xF1F5F9 : 0xB6C3D2);
    draw_text (self, cr, key->label, 14.5, key->arg == 0, key->x + 6, key->y, key->w - 12, key->h);
    return;
  }

  double gx = key->type == KEY_TERM ? 2.5 : 3.0, gy = MIN (4.0, MAX (1.5, key->h * 0.08));
  double x = key->x + gx, y = key->y + gy, w = key->w - 2 * gx, h = key->h - 2 * gy;
  double r = MIN (8.0, h * 0.28), size = MIN (20.0, h * 0.55);
  guint fill = 0x161F2A, border = 0x243243, text = 0xF1F5F9;
  g_autofree char *label = NULL;
  gboolean bold = FALSE;

  switch (key->type) {
  case KEY_CHAR:
    label = shown (self, key->label);
    if (g_str_equal (key->label, ",") || g_str_equal (key->label, ".")) {
      fill = 0x101720;
      border = 0x1D2836;
      size = MIN (19.0, h * 0.55);
    } else if (self->number_row && key->h < row_height (self, ROW_HEIGHT) - 2) {
      fill = 0x121A24;
      border = 0x1F2C3B;
      text = 0xDCE5F0;
      size = MIN (16.0, h * 0.56);
    }
    break;
  case KEY_TERM: {
    const KkTermKey *term = &kk_profile_keys (self->profile)[key->arg];
    KkModLevel level = term->sticky == KK_CTRL ? self->mods.ctrl : term->sticky == KK_ALT ? self->mods.alt : KK_MOD_OFF;
    r = 6;
    size = key->w < 38 ? 10.5 : 12.5;
    bold = TRUE;
    fill = 0x121A24;
    border = 0x202D3D;
    text = term->sticky ? 0x38BDF8 : 0xE2E8F0;
    if (term->mods) { fill = 0x161B28; border = 0x3B3459; text = 0xF59E0B; }
    if (level == KK_MOD_ONCE) { fill = 0x143826; border = 0x3DDC84; text = 0x3DDC84; }
    if (level == KK_MOD_LOCKED) { fill = 0x3DDC84; border = 0xA7F7C8; text = 0x041D10; }
    break;
  }
  case KEY_ENTER:
    fill = 0x16422C;
    border = 0x3DDC84;
    text = 0x4ADE80;
    size = MIN (19.0, h * 0.55);
    break;
  case KEY_SHIFT:
    fill = 0x101720;
    border = 0x1D2836;
    size = MIN (18.0, h * 0.52);
    if (self->shift == SHIFT_ONCE) { fill = 0x13261E; border = 0x2E7D54; text = 0x3DDC84; }
    if (self->shift == SHIFT_LOCKED) { fill = 0x3DDC84; border = 0xA7F7C8; text = 0x041D10; }
    break;
  case KEY_PAGE:
    size = MIN (13.0, h * 0.48);
    bold = TRUE;
    fill = 0x101720;
    border = 0x1D2836;
    text = 0xCBD5E1;
    break;
  case KEY_BACKSPACE:
    fill = 0x101720;
    border = 0x1D2836;
    size = MIN (18.0, h * 0.52);
    text = 0xCBD5E1;
    break;
  case KEY_SPACE:
    size = 11;
    text = 0x64748B;
    label = g_strdup ("RyuKaeru");
    break;
  case KEY_SUGGESTION:
    break;
  }
  if (down)
    fill = key->type == KEY_ENTER ? 0x1F593B : 0x233347;
  /* Subtle bottom elevation lip for tactile keycap depth */
  rounded (cr, x + .5, y + 1.5, w - 1, h - 1, r);
  set_colour (cr, 0x04070B);
  cairo_fill (cr);

  rounded (cr, x + .5, y + .5, w - 1, h - 1, r);
  set_colour (cr, fill);
  cairo_fill_preserve (cr);
  set_colour (cr, border);
  cairo_set_line_width (cr, 1);
  cairo_stroke (cr);
  set_colour (cr, text);
  double pad = key->type == KEY_TERM ? 1 : 2;
  draw_text (self, cr, label ? label : key->label, size, bold, x + pad, y, w - 2 * pad, h);

  set_colour (cr, 0x64748B);
  if (key->type == KEY_TERM && kk_profile_keys (self->profile)[key->arg].long_label)
    draw_text (self, cr, kk_profile_keys (self->profile)[key->arg].long_label, 7.5, FALSE, x + w * 0.45, y + 1, w * 0.55 - 1, 10);
  else if (key->type == KEY_CHAR && g_str_equal (key->label, ","))
    draw_text (self, cr, "☺", 9.5, FALSE, x + w - 12, y + 2, 10, 10);
}

static gboolean
on_draw (GtkWidget *area, cairo_t *cr, KkView *self)
{
  GdkRectangle clip;

  gdk_cairo_get_clip_rectangle (cr, &clip);
  set_colour (cr, 0x0A0F14);
  cairo_paint (cr);
  for (guint i = 0; i < self->n_keys; i++) {
    GdkRectangle rect = { self->keys[i].x, self->keys[i].y, self->keys[i].w + 1, self->keys[i].h + 1 };
    if (gdk_rectangle_intersect (&clip, &rect, NULL))
      draw_key (self, cr, i);
  }
  return TRUE;
}

static void
redraw_key (KkView *self, int i)
{
  Key *key = &self->keys[i];

  gtk_widget_queue_draw_area (self->area, key->x, key->y, ceil (key->w) + 1, ceil (key->h) + 1);
}

/* The bubble of alternates, in popup coordinates. */
static void
bubble (KkView *self, Press *press, GdkRectangle *out, int *columns)
{
  Key *key = &self->keys[press->key];
  int width = gtk_widget_get_allocated_width (self->popup), top;
  int rows;

  gtk_widget_translate_coordinates (self->area, self->popup, 0, key->y, NULL, &top);
  *columns = MIN (press->n_alts, 8);
  rows = (press->n_alts + *columns - 1) / *columns;
  out->width = *columns * 44 + 8;
  out->height = rows * 46 + 8;
  double px = side_pad (width);
  out->x = CLAMP (key->x + key->w / 2 - 26, px, MAX (px, width - out->width - px));
  out->y = MAX (0, top - out->height - 2);
}

static gboolean
on_draw_popup (GtkWidget *popup, cairo_t *cr, KkView *self)
{
  for (guint p = 0; p < MAX_PRESSES; p++) {
    Press *press = &self->presses[p];
    Key *key;

    if (!press->used || press->sliding)
      continue;
    key = &self->keys[press->key];
    if (press->n_alts) {
      g_auto (GStrv) alts = g_strsplit (key->alts, " ", -1);
      GdkRectangle box;
      int columns;

      bubble (self, press, &box, &columns);
      rounded (cr, box.x + .5, box.y + .5, box.width - 1, box.height - 1, 10);
      set_colour (cr, 0x161F2A);
      cairo_fill_preserve (cr);
      set_colour (cr, 0x3DDC84);
      cairo_stroke (cr);
      for (int i = 0; i < press->n_alts; i++) {
        double x = box.x + 4 + i % columns * 44, y = box.y + 4 + i / columns * 46;
        g_autofree char *label = shown (self, alts[i]);
        if (i == press->alt) {
          rounded (cr, x + 1, y + 1, 42, 44, 7);
          set_colour (cr, 0x3DDC84);
          cairo_fill (cr);
        }
        set_colour (cr, i == press->alt ? 0x041D10 : 0xEAEFF4);
        draw_text (self, cr, label, 22, FALSE, x, y, 44, 46);
      }
    } else if (key->type == KEY_CHAR && !press->done) {
      g_autofree char *label = shown (self, key->label);
      int width = gtk_widget_get_allocated_width (popup), top;
      gtk_widget_translate_coordinates (self->area, popup, 0, key->y, NULL, &top);
      double px = side_pad (width), w = MAX (key->w, 40), x = CLAMP (key->x + (key->w - w) / 2, px, MAX (px, width - w - px)), y = MAX (0, top - 48);
      rounded (cr, x + .5, y + .5, w - 1, 47, 8);
      set_colour (cr, 0x161F2A);
      cairo_fill_preserve (cr);
      set_colour (cr, 0x3DDC84);
      cairo_set_line_width (cr, 1);
      cairo_stroke (cr);
      set_colour (cr, 0xEAEFF4);
      draw_text (self, cr, label, 26, FALSE, x, y, w, 48);
    }
  }
  return FALSE;
}

/* Typing */

static void
set_shift (KkView *self, Shift shift)
{
  if (self->shift == shift)
    return;
  self->shift = shift;
  gtk_widget_queue_draw (self->area);
}

static void
set_page (KkView *self, Page page)
{
  self->page = page;
  self->back_to_letters = FALSE;
  build (self);
}

static void
type_char (KkView *self, const char *label)
{
  g_autofree char *text = shown (self, label);

  if (self->shift == SHIFT_ONCE) {
    self->shift_auto = FALSE;
    set_shift (self, SHIFT_OFF);
  }
  if (kk_mods_active (&self->mods)) {
    KkOutput out;
    kk_char_encode (g_utf8_get_char (text), &self->mods, &out);
    gtk_widget_queue_draw (self->area);
    self->funcs.key (out.keysym, out.mods, self->data);
    return;
  }
  if (self->page != PAGE_LETTERS && !g_ascii_isdigit (*label))
    self->back_to_letters = TRUE;
  self->funcs.text (text, self->data);
}

static void
press_key (KkView *self, guint keysym)
{
  guint mods = kk_mods_active (&self->mods) | (self->shift == SHIFT_ONCE && !self->shift_auto ? KK_SHIFT : 0);

  kk_mods_consume (&self->mods);
  if (mods)
    gtk_widget_queue_draw (self->area);
  if (mods & KK_SHIFT)
    set_shift (self, SHIFT_OFF);
  self->funcs.key (keysym, mods, self->data);
}

static void
tap_term (KkView *self, int arg, gboolean long_press)
{
  const KkTermKey *key = &kk_profile_keys (self->profile)[arg];
  KkOutput out;

  if (key->sticky) {
    gint64 now = g_get_monotonic_time ();
    gboolean twice = self->mod_tapped_which == key->sticky && now - self->mod_tapped < DOUBLE_TAP_US;
    kk_mods_tap (&self->mods, key->sticky, long_press || twice);
    self->mod_tapped = now;
    self->mod_tapped_which = key->sticky;
    gtk_widget_queue_draw (self->area);
    return;
  }
  if (self->shift == SHIFT_ONCE && !self->shift_auto && !long_press && key->keysym > 0xff) {
    press_key (self, key->keysym);
    return;
  }
  kk_term_encode (key, long_press, &self->mods, &out);
  gtk_widget_queue_draw (self->area);
  if (*out.text)
    self->funcs.text (out.text, self->data);
  else
    self->funcs.key (out.keysym, out.mods, self->data);
}

static void
release_key (KkView *self, Press *press)
{
  Key key = self->keys[press->key]; /* a copy: typing can rebuild the layout */

  switch (key.type) {
  case KEY_CHAR:
    type_char (self, key.label);
    break;
  case KEY_SPACE:
    if (kk_mods_active (&self->mods))
      press_key (self, XKB_KEY_space);
    else
      self->funcs.text (" ", self->data);
    if (self->back_to_letters)
      set_page (self, PAGE_LETTERS);
    break;
  case KEY_ENTER:
    press_key (self, XKB_KEY_Return);
    break;
  case KEY_SHIFT: {
    gint64 now = g_get_monotonic_time ();
    if (self->shift == SHIFT_LOCKED)
      set_shift (self, SHIFT_OFF);
    else if (now - self->shift_tapped < DOUBLE_TAP_US)
      set_shift (self, SHIFT_LOCKED);
    else
      set_shift (self, self->shift == SHIFT_OFF ? SHIFT_ONCE : SHIFT_OFF);
    self->shift_auto = FALSE;
    self->shift_tapped = now;
    break;
  }
  case KEY_PAGE:
    set_page (self, key.arg);
    break;
  case KEY_TERM:
    tap_term (self, key.arg, FALSE);
    break;
  case KEY_SUGGESTION: {
    g_autofree char *word = g_strdup (key.label);
    if (*word)
      self->funcs.suggestion (word, self->data);
    break;
  }
  case KEY_BACKSPACE:
    break;
  }
}

typedef struct { KkView *self; Press *press; } Hold;

static gboolean
on_repeat (gpointer data)
{
  Hold *hold = data;

  press_key (hold->self, XKB_KEY_BackSpace);
  return G_SOURCE_CONTINUE;
}

static gboolean
on_long_press (gpointer data)
{
  Hold *hold = data;
  KkView *self = hold->self;
  Press *press = hold->press;
  Key *key = &self->keys[press->key];

  press->timer = 0;
  switch (key->type) {
  case KEY_BACKSPACE:
    press->timer = g_timeout_add_full (G_PRIORITY_DEFAULT, REPEAT_MS, on_repeat,
                                       g_memdup2 (hold, sizeof *hold), g_free);
    return G_SOURCE_REMOVE;
  case KEY_TERM:
    if (!kk_profile_keys (self->profile)[key->arg].sticky && !kk_profile_keys (self->profile)[key->arg].long_label)
      return G_SOURCE_REMOVE;
    press->done = TRUE;
    self->funcs.buzz (self->data);
    tap_term (self, key->arg, TRUE);
    return G_SOURCE_REMOVE;
  case KEY_SHIFT:
    press->done = TRUE;
    self->funcs.buzz (self->data);
    set_shift (self, SHIFT_LOCKED);
    return G_SOURCE_REMOVE;
  case KEY_ENTER:
    press->done = TRUE;
    self->funcs.buzz (self->data);
    self->funcs.emoji (self->data);
    return G_SOURCE_REMOVE;
  case KEY_CHAR:
    if (g_str_equal (key->label, ",")) {
      press->done = TRUE;
      self->funcs.buzz (self->data);
      self->funcs.emoji (self->data);
    } else if (key->alts && !kk_mods_active (&self->mods)) {
      g_auto (GStrv) alts = g_strsplit (key->alts, " ", -1);
      press->n_alts = MIN (g_strv_length (alts), MAX_ALTS);
      press->alt = 0;
      self->funcs.buzz (self->data);
      gtk_widget_queue_draw (self->popup);
    }
    return G_SOURCE_REMOVE;
  default:
    return G_SOURCE_REMOVE;
  }
}

/* Touches */

static Press *
find_press (KkView *self, gpointer sequence)
{
  for (guint i = 0; i < MAX_PRESSES; i++)
    if (self->presses[i].used && self->presses[i].sequence == sequence)
      return &self->presses[i];
  return NULL;
}

static void
touch_end (KkView *self, Press *press, gboolean cancelled)
{
  int key = press->key;

  g_clear_handle_id (&press->timer, g_source_remove);
  press->used = FALSE;
  redraw_key (self, key);
  gtk_widget_queue_draw (self->popup);
  if (cancelled || press->done || press->sliding)
    return;
  if (press->n_alts) {
    g_auto (GStrv) alts = g_strsplit (self->keys[key].alts, " ", -1);
    if (press->alt >= 0)
      type_char (self, alts[press->alt]);
    return;
  }
  release_key (self, press);
}

static void
touch_begin (KkView *self, gpointer sequence, double x, double y)
{
  Press *press = NULL;
  Hold *hold;
  int key;

  /* Fast typing: the next finger lands before the last one lifts. Type the earlier key first. */
  for (guint i = 0; i < MAX_PRESSES; i++) {
    Press *other = &self->presses[i];
    if (other->used && !other->done && !other->sliding && !other->n_alts &&
        self->keys[other->key].type != KEY_BACKSPACE) {
      gpointer kept = other->sequence;
      touch_end (self, other, FALSE);
      if (!other->used) {
        /* Keep the slot so lifting that finger does nothing. */
        other->used = other->done = TRUE;
        other->sequence = kept;
        other->key = MIN (other->key, (int) self->n_keys - 1);
      }
    }
  }
  key = key_at (self, x, y);
  for (guint i = 0; i < MAX_PRESSES && !press; i++)
    if (!self->presses[i].used)
      press = &self->presses[i];
  if (key < 0 || !press)
    return;
  *press = (Press) { .used = TRUE, .sequence = sequence, .key = key, .x0 = x, .y0 = y, .x = x, .y = y, .alt = -1 };
  hold = g_new (Hold, 1);
  *hold = (Hold) { self, press };
  press->timer = g_timeout_add_full (G_PRIORITY_DEFAULT, LONG_PRESS_MS, on_long_press, hold, g_free);
  self->funcs.buzz (self->data);
  redraw_key (self, key);
  gtk_widget_queue_draw (self->popup);
  if (self->keys[key].type == KEY_BACKSPACE)
    press_key (self, XKB_KEY_BackSpace);
}

static void
touch_move (KkView *self, Press *press, double x, double y)
{
  Key *key = &self->keys[press->key];

  press->x = x;
  press->y = y;
  if (press->done)
    return;
  if (press->n_alts) {
    GdkRectangle box;
    int columns, px, py, column, row, alt;

    gtk_widget_translate_coordinates (self->area, self->popup, x, y, &px, &py);
    bubble (self, press, &box, &columns);
    column = CLAMP ((px - box.x - 4) / 44, 0, columns - 1);
    row = CLAMP ((py - box.y - 4) / 46, 0, (press->n_alts - 1) / columns);
    alt = MIN (row * columns + column, press->n_alts - 1);
    if (alt != press->alt) {
      press->alt = alt;
      gtk_widget_queue_draw (self->popup);
    }
    return;
  }
  if (key->type == KEY_SPACE) {
    double moved = x - press->x0;
    if (!press->sliding && fabs (moved) > SLIDE_START) {
      g_clear_handle_id (&press->timer, g_source_remove);
      press->sliding = TRUE;
      press->x0 = x;
      return;
    }
    if (press->sliding)
      for (int steps = moved / SLIDE_STEP; press->slid != steps; press->slid += press->slid < steps ? 1 : -1)
        self->funcs.key (press->slid < steps ? XKB_KEY_Right : XKB_KEY_Left, 0, self->data);
    return;
  }
  if (key->type == KEY_CHAR) {
    /* Quick-symbol flick upward reveals alternates immediately without waiting for long-press. */
    if (key->alts && !kk_mods_active (&self->mods) &&
        (press->y0 - y) >= 28.0 && fabs (x - press->x0) <= 24.0) {
      g_auto (GStrv) alts = g_strsplit (key->alts, " ", -1);
      g_clear_handle_id (&press->timer, g_source_remove);
      press->n_alts = MIN (g_strv_length (alts), MAX_ALTS);
      press->alt = 0;
      self->funcs.buzz (self->data);
      gtk_widget_queue_draw (self->popup);
      return;
    }
    /* Sliding off a key corrects the tap. */
    int other = key_at (self, x, y);
    double slack = 10;
    if (other >= 0 && other != press->key && self->keys[other].type == KEY_CHAR &&
        (x < key->x - slack || x > key->x + key->w + slack || y < key->y - slack || y > key->y + key->h + slack)) {
      redraw_key (self, press->key);
      press->key = other;
      redraw_key (self, other);
      gtk_widget_queue_draw (self->popup);
    }
  }
}

static gboolean
on_event (GtkWidget *area, GdkEvent *event, KkView *self)
{
  GdkEventSequence *sequence = gdk_event_get_event_sequence (event);
  Press *press = find_press (self, sequence);
  double x = 0, y = 0;

  gdk_event_get_coords (event, &x, &y);
  switch (event->type) {
  case GDK_TOUCH_BEGIN:
    touch_begin (self, sequence, x, y);
    return TRUE;
  case GDK_BUTTON_PRESS:
    if (event->button.button == 1 && !gdk_event_get_pointer_emulated (event))
      touch_begin (self, NULL, x, y);
    return TRUE;
  case GDK_TOUCH_UPDATE:
  case GDK_MOTION_NOTIFY:
    if (press)
      touch_move (self, press, x, y);
    return TRUE;
  case GDK_TOUCH_END:
  case GDK_TOUCH_CANCEL:
  case GDK_BUTTON_RELEASE:
    if (press)
      touch_end (self, press, event->type == GDK_TOUCH_CANCEL);
    return TRUE;
  default:
    return FALSE;
  }
}

static void
on_popup_realize (GtkWidget *popup)
{
  gdk_window_set_pass_through (gtk_widget_get_window (popup), TRUE);
}

/* Interface */

KkView *
kk_view_new (const KkViewFuncs *funcs, gpointer data)
{
  KkView *self = g_new0 (KkView, 1);

  self->funcs = *funcs;
  self->data = data;
  self->factor = 1;
  self->number_row = TRUE;
  self->area = g_object_ref_sink (gtk_drawing_area_new ());
  self->popup = g_object_ref_sink (gtk_drawing_area_new ());
  gtk_widget_add_events (self->area, GDK_TOUCH_MASK | GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                         GDK_BUTTON1_MOTION_MASK);
  gtk_widget_set_name (self->area, "keys");
  g_signal_connect (self->area, "draw", G_CALLBACK (on_draw), self);
  g_signal_connect (self->area, "size-allocate", G_CALLBACK (on_size), self);
  g_signal_connect (self->area, "event", G_CALLBACK (on_event), self);
  g_signal_connect (self->popup, "draw", G_CALLBACK (on_draw_popup), self);
  g_signal_connect (self->popup, "realize", G_CALLBACK (on_popup_realize), NULL);
  gtk_widget_set_size_request (self->area, -1, total_height (self));
  return self;
}

void
kk_view_free (KkView *self)
{
  cancel_presses (self);
  g_signal_handlers_disconnect_by_data (self->area, self);
  g_signal_handlers_disconnect_by_data (self->popup, self);
  g_object_unref (self->area);
  g_object_unref (self->popup);
  for (int i = 0; i < KK_SUGGESTIONS; i++)
    g_free (self->words[i]);
  g_free (self);
}

GtkWidget *kk_view_keys (KkView *self) { return self->area; }
GtkWidget *kk_view_popup (KkView *self) { return self->popup; }

void
kk_view_set_terminal (KkView *self, gboolean terminal, KkProfile profile)
{
  if (self->terminal == terminal && self->profile == profile)
    return;
  self->terminal = terminal;
  self->profile = profile;
  self->mods = (KkMods) { 0 };
  build (self);
}

void
kk_view_set_number_row (KkView *self, gboolean number_row)
{
  self->number_row = number_row;
  rebuild (self);
}

void
kk_view_set_height (KkView *self, double factor)
{
  self->factor = CLAMP (factor, 0.4, 1.5);
  rebuild (self);
}

void
kk_view_set_suggestions (KkView *self, const char *const *words)
{
  guint n = words ? g_strv_length ((char **) words) : 0;

  for (guint i = 0; i < KK_SUGGESTIONS; i++) {
    const char *word = i < n ? words[i] : NULL;
    if (g_strcmp0 (word, self->words[i]) == 0)
      continue;
    g_free (self->words[i]);
    self->words[i] = g_strdup (word);
    if (!self->terminal && self->n_keys) {
      /* These are always the first keys, so fingers on other keys are not disturbed. */
      self->keys[i].label = self->words[i] ? self->words[i] : "";
      redraw_key (self, i);
    }
  }
}

void
kk_view_set_auto_shift (KkView *self, gboolean shift)
{
  if (self->shift == SHIFT_LOCKED || (self->shift == SHIFT_ONCE && !self->shift_auto))
    return;
  self->shift_auto = shift;
  set_shift (self, shift ? SHIFT_ONCE : SHIFT_OFF);
}

void
kk_view_reset (KkView *self, gboolean numbers)
{
  self->mods = (KkMods) { 0 };
  self->shift = SHIFT_OFF;
  self->shift_auto = FALSE;
  set_page (self, numbers ? PAGE_SYMBOLS : PAGE_LETTERS);
}
