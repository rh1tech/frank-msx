/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_text.h — the menus and boot screens drawn as MSX SCREEN 0.
 *
 * A 40x26 text screen of 6x8 characters in the MSX character set (the
 * BIOS font read from the BIOS ROM on the SD card; a built-in one until
 * then or without it), in the TMS9918 colours, framed by the border
 * colour, with the function-key bar on the last row. Everything draws
 * into a 256x228 frame buffer (msx_video.h).
 */
#ifndef MSX_TEXT_H
#define MSX_TEXT_H

#include <stdbool.h>
#include <stdint.h>

#define MT_COLS   40
#define MT_ROWS   26
#define MT_X0     8                 /* pixel x of column 0 */
#define MT_Y0     10                /* pixel y of row 0 */
#define MT_CW     6
#define MT_CH     8

/* TMS9918 colour numbers */
enum {
    MT_TRANSPARENT, MT_BLACK, MT_GREEN, MT_LT_GREEN, MT_DK_BLUE, MT_LT_BLUE,
    MT_DK_RED, MT_CYAN, MT_RED, MT_LT_RED, MT_DK_YELLOW, MT_LT_YELLOW,
    MT_DK_GREEN, MT_MAGENTA, MT_GREY, MT_WHITE,
};

/* MSX graphic characters (the BIOS font's 0x11..0x1B) */
#define MT_H      0x17   /* ─ */
#define MT_V      0x16   /* │ */
#define MT_TL     0x18   /* ┌ */
#define MT_TR     0x19   /* ┐ */
#define MT_BL     0x1A   /* └ */
#define MT_BR     0x1B   /* ┘ */
#define MT_TEE_L  0x14   /* ├ */
#define MT_TEE_R  0x13   /* ┤ */
#define MT_BLOCK  0xDB   /* █ */

/* The UI colours into palette entries MSX_UI_PAL.. (TMS9918 values). */
void mt_install_palette(void);
/* The MSX font from the first BIOS ROM found in /MSX; false: built-in. */
bool mt_load_font(void);
/* That font: 256 characters of 8 rows, bit 7 on the left, 6 pixels wide */
const uint8_t *mt_font(void);

/* Start a screen in `fb`: all border, the 212-line text area in `bg`. */
void mt_begin(uint8_t *fb, int fg, int bg, int border);

void mt_putc(int col, int row, uint8_t ch, int fg, int bg);
/* Prints at most `max` characters (max < 0: all); returns the count. */
int mt_print(int col, int row, const char *s, int fg, int bg);
int mt_printn(int col, int row, const char *s, int max, int fg, int bg);
/* Strings are UTF-8 (the card's long names): letters the MSX font has
 * are shown as such, other accented ones as their plain letter. */
int mt_len(const char *s);                     /* in characters */
const char *mt_tail(const char *s, int max);   /* its last `max` characters */
/* `s` in a field of `w` columns, cut with ".." when longer, padded. */
void mt_field(int col, int row, const char *s, int w, int fg, int bg);
void mt_center(int row, const char *s, int fg, int bg);
void mt_fill(int col, int row, int w, int h, uint8_t ch, int fg, int bg);
/* A frame of graphic characters, the inside cleared to bg; title on top. */
void mt_box(int col, int row, int w, int h, const char *title, int fg, int bg);
/* The function-key bar on the last row, MSX BASIC style: each label in
 * reverse video, n fields across the 40 columns. */
void mt_fkeys(const char *const labels[], int n);
/* The block cursor at (col, row), shown or not. */
void mt_cursor(int col, int row, bool on);

/* Pixel-addressed glyphs for the boot screens: `ch` at (x, y), each dot
 * scale x scale, only the set dots drawn. */
void mt_glyph(int x, int y, uint8_t ch, int scale, uint8_t pal);
int mt_text_px(int x, int y, const char *s, int scale, uint8_t pal);
void mt_rect(int x, int y, int w, int h, uint8_t pal);
/* The same in dots of (scale - gap) pixels, dot row r in row_pal[r] */
void mt_glyph_rows(int x, int y, uint8_t ch, int scale, int gap, const uint8_t row_pal[8]);

#endif /* MSX_TEXT_H */
