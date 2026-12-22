/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_text.c — the menus and boot screens drawn as MSX SCREEN 0
 *              (see msx_text.h).
 */

#include "msx_text.h"
#include "msx_video.h"
#include "ui_font.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"

/* The TMS9918 palette (the MSX1 colours: SCREEN 0's blue and white) */
static const uint32_t tms_rgb[16] = {
    0x000000, 0x000000, 0x21C842, 0x5EDC78, 0x5455ED, 0x7D76FC, 0xD4524D, 0x42EBF5,
    0xFC5554, 0xFF7978, 0xD4C154, 0xE6CE80, 0x21B03B, 0xC95BBA, 0xCCCCCC, 0xFFFFFF,
};

static uint8_t font[256][8];
static bool font_ready;
static bool font_international;   /* 0x80.. are CP437's accented letters */
static uint8_t *fb;
static int cur_fg = MT_WHITE, cur_bg = MT_DK_BLUE;

/* ---- UTF-8 (the card's long file names) to the MSX character set ---- */

/* 0x80..0xAF of the international MSX font are CP437's: these code points */
static const uint16_t msx_high[48] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB
};

/* U+00C0..U+017F without an MSX glyph: their plain letter */
static const char latin_fold[192] = {
    'A', 'A', 'A', 'A', 'A', 'A', 'A', 'C', 'E', 'E', 'E', 'E', 'I', 'I', 'I', 'I',
    'D', 'N', 'O', 'O', 'O', 'O', 'O', 'x', 'O', 'U', 'U', 'U', 'U', 'Y', 'T', 's',
    'a', 'a', 'a', 'a', 'a', 'a', 'a', 'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i',
    'd', 'n', 'o', 'o', 'o', 'o', 'o', '/', 'o', 'u', 'u', 'u', 'u', 'y', 't', 'y',
    'A', 'a', 'A', 'a', 'A', 'a', 'C', 'c', 'C', 'c', 'C', 'c', 'C', 'c', 'D', 'd',
    'D', 'd', 'E', 'e', 'E', 'e', 'E', 'e', 'E', 'e', 'E', 'e', 'G', 'g', 'G', 'g',
    'G', 'g', 'G', 'g', 'H', 'h', 'H', 'h', 'I', 'i', 'I', 'i', 'I', 'i', 'I', 'i',
    'I', 'i', 'J', 'j', 'J', 'j', 'K', 'k', 'k', 'L', 'l', 'L', 'l', 'L', 'l', 'L',
    'l', 'L', 'l', 'N', 'n', 'N', 'n', 'N', 'n', 'n', 'N', 'n', 'O', 'o', 'O', 'o',
    'O', 'o', 'O', 'o', 'R', 'r', 'R', 'r', 'R', 'r', 'S', 's', 'S', 's', 'S', 's',
    'S', 's', 'T', 't', 'T', 't', 'T', 't', 'U', 'u', 'U', 'u', 'U', 'u', 'U', 'u',
    'U', 'u', 'U', 'u', 'W', 'w', 'Y', 'y', 'Y', 'Z', 'z', 'Z', 'z', 'Z', 'z', 's',
};

/* The next character of the UTF-8 string at *s, as an MSX character code */
static uint8_t next_char(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t cp = p[0];
    int n = 1;
    if (cp >= 0xF0 && p[1] && p[2] && p[3]) {
        cp = (cp & 0x07) << 18 | (p[1] & 0x3F) << 12 | (p[2] & 0x3F) << 6 | (p[3] & 0x3F);
        n = 4;
    } else if (cp >= 0xE0 && p[1] && p[2]) {
        cp = (cp & 0x0F) << 12 | (p[1] & 0x3F) << 6 | (p[2] & 0x3F);
        n = 3;
    } else if (cp >= 0xC0 && p[1]) {
        cp = (cp & 0x1F) << 6 | (p[1] & 0x3F);
        n = 2;
    } else if (cp >= 0x80) {
        cp = '?';   /* a stray byte */
    }
    *s += n;
    if (cp < 0x80) return (uint8_t)cp;
    if (font_international)
        for (int i = 0; i < 48; i++)
            if (msx_high[i] == cp) return (uint8_t)(0x80 + i);
    if (cp >= 0xC0 && cp < 0x180) return (uint8_t)latin_fold[cp - 0xC0];
    return '?';
}

/* Characters (not bytes) in a UTF-8 string */
static int text_len(const char *s) {
    int n = 0;
    while (*s) { next_char(&s); n++; }
    return n;
}

int mt_len(const char *s) { return text_len(s); }

const char *mt_tail(const char *s, int max) {
    int skip = text_len(s) - max;
    while (skip-- > 0) next_char(&s);
    return s;
}

void mt_install_palette(void) {
    for (int i = 0; i < 16; i++) msx_video_set_rgb((uint8_t)(MSX_UI_PAL + i), tms_rgb[i]);
    msx_video_commit();
}

/* The built-in font: ASCII from ui_font.c, the graphic characters the menus
 * use drawn as the MSX BIOS draws them. */
static void builtin_font(void) {
    memset(font, 0, sizeof(font));
    for (int c = 32; c < 127; c++) memcpy(font[c], ui_font_6x8[c - 32], 8);
    static const uint8_t box[][2] = {
        /* char, segments: 1 up, 2 down, 4 left, 8 right */
        {0x11, 1 | 4 | 8}, {0x12, 2 | 4 | 8}, {0x13, 1 | 2 | 4}, {0x14, 1 | 2 | 8},
        {0x15, 1 | 2 | 4 | 8}, {0x16, 1 | 2}, {0x17, 4 | 8}, {0x18, 2 | 8},
        {0x19, 2 | 4}, {0x1A, 1 | 8}, {0x1B, 1 | 4},
    };
    for (unsigned i = 0; i < sizeof(box) / sizeof(box[0]); i++) {
        uint8_t *g = font[box[i][0]];
        unsigned seg = box[i][1];
        for (int r = 0; r < 8; r++) {
            if ((seg & 1) && r <= 3) g[r] |= 0x10;
            if ((seg & 2) && r >= 3) g[r] |= 0x10;
        }
        if (seg & 4) g[3] |= 0xF0;
        if (seg & 8) g[3] |= 0x1F;
    }
    memset(font[MT_BLOCK], 0xFF, 8);
}

bool mt_load_font(void) {
    if (!font_ready) {
        builtin_font();
        font_ready = true;
    }
    /* International ROMs first: their 0x5C is a backslash, not a yen sign */
    static const char *const roms[] = { "/MSX/MSX2.ROM", "/MSX/MSX.ROM", "/MSX/MSX2P.ROM" };
    for (unsigned i = 0; i < sizeof(roms) / sizeof(roms[0]); i++) {
        FIL f;
        if (f_open(&f, roms[i], FA_READ) != FR_OK) continue;
        uint8_t hdr[6];
        UINT got = 0;
        bool ok = f_read(&f, hdr, sizeof(hdr), &got) == FR_OK && got == sizeof(hdr);
        /* CGTABL: the font's address, at 0x0004 of every MSX BIOS */
        uint32_t cgtabl = hdr[4] | (uint32_t)hdr[5] << 8;
        static uint8_t buf[sizeof(font)];
        ok = ok && cgtabl + sizeof(buf) <= f_size(&f) && f_lseek(&f, cgtabl) == FR_OK &&
             f_read(&f, buf, sizeof(buf), &got) == FR_OK && got == sizeof(buf);
        f_close(&f);
        /* a font has a blank space and a non-blank 'A' */
        static const uint8_t blank[8];
        if (ok && !memcmp(buf + ' ' * 8, blank, 8) && memcmp(buf + 'A' * 8, blank, 8)) {
            memcpy(font, buf, sizeof(font));
            /* the Japanese BIOS (MSX2P.ROM) has kana up there */
            font_international = i < 2;
            printf("ui: MSX font from %s\n", roms[i]);
            return true;
        }
    }
    return false;
}

const uint8_t *mt_font(void) {
    if (!font_ready) {
        builtin_font();
        font_ready = true;
    }
    return font[0];
}

void mt_begin(uint8_t *buffer, int fg, int bg, int border) {
    if (!font_ready) {
        builtin_font();
        font_ready = true;
    }
    fb = buffer;
    cur_fg = fg;
    cur_bg = bg;
    /* the text area: 212 lines, as an MSX2's SCREEN 0 with SET ADJUST at 0 */
    const int top = MT_Y0 - 2, h = MT_ROWS * MT_CH + 4;
    memset(fb, MSX_UI_PAL + border, (size_t)MSX_FB_WIDTH * top);
    memset(fb + MSX_FB_WIDTH * top, MSX_UI_PAL + bg, (size_t)MSX_FB_WIDTH * h);
    memset(fb + MSX_FB_WIDTH * (top + h), MSX_UI_PAL + border,
           (size_t)MSX_FB_WIDTH * (MSX_FB_HEIGHT - top - h));
}

void mt_putc(int col, int row, uint8_t ch, int fg, int bg) {
    if (!fb || col < 0 || col >= MT_COLS || row < 0 || row >= MT_ROWS) return;
    const uint8_t f = (uint8_t)(MSX_UI_PAL + fg), b = (uint8_t)(MSX_UI_PAL + bg);
    uint8_t *p = fb + (MT_Y0 + row * MT_CH) * MSX_FB_WIDTH + MT_X0 + col * MT_CW;
    const uint8_t *g = font[ch];
    for (int y = 0; y < MT_CH; y++, p += MSX_FB_WIDTH) {
        const uint8_t bits = g[y];
        p[0] = bits & 0x80 ? f : b;
        p[1] = bits & 0x40 ? f : b;
        p[2] = bits & 0x20 ? f : b;
        p[3] = bits & 0x10 ? f : b;
        p[4] = bits & 0x08 ? f : b;
        p[5] = bits & 0x04 ? f : b;
    }
}

/* `s` is UTF-8; the graphic characters (< 0x20) pass as they are */
int mt_printn(int col, int row, const char *s, int max, int fg, int bg) {
    int n = 0;
    while (s && *s && (max < 0 || n < max)) mt_putc(col + n++, row, next_char(&s), fg, bg);
    return n;
}

int mt_print(int col, int row, const char *s, int fg, int bg) { return mt_printn(col, row, s, -1, fg, bg); }

void mt_field(int col, int row, const char *s, int w, int fg, int bg) {
    int len = text_len(s);
    if (len > w && w >= 3) {
        mt_printn(col, row, s, w - 2, fg, bg);
        mt_print(col + w - 2, row, "..", fg, bg);
        return;
    }
    int n = mt_printn(col, row, s, w, fg, bg);
    for (; n < w; n++) mt_putc(col + n, row, ' ', fg, bg);
}

void mt_center(int row, const char *s, int fg, int bg) {
    int len = text_len(s);
    if (len > MT_COLS) len = MT_COLS;
    mt_printn((MT_COLS - len) / 2, row, s, len, fg, bg);
}

void mt_fill(int col, int row, int w, int h, uint8_t ch, int fg, int bg) {
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++) mt_putc(col + c, row + r, ch, fg, bg);
}

void mt_box(int col, int row, int w, int h, const char *title, int fg, int bg) {
    mt_putc(col, row, MT_TL, fg, bg);
    mt_putc(col + w - 1, row, MT_TR, fg, bg);
    mt_putc(col, row + h - 1, MT_BL, fg, bg);
    mt_putc(col + w - 1, row + h - 1, MT_BR, fg, bg);
    mt_fill(col + 1, row, w - 2, 1, MT_H, fg, bg);
    mt_fill(col + 1, row + h - 1, w - 2, 1, MT_H, fg, bg);
    mt_fill(col, row + 1, 1, h - 2, MT_V, fg, bg);
    mt_fill(col + w - 1, row + 1, 1, h - 2, MT_V, fg, bg);
    mt_fill(col + 1, row + 1, w - 2, h - 2, ' ', fg, bg);
    if (title && *title) {
        int len = text_len(title);
        if (len > w - 4) len = w - 4;
        mt_putc(col + 1, row, ' ', fg, bg);
        mt_printn(col + 2, row, title, len, fg, bg);
        mt_putc(col + 2 + len, row, ' ', fg, bg);
    }
}

void mt_fkeys(const char *const labels[], int n) {
    /* MSX BASIC's key line ("color auto goto list run"): each key's word
     * in reverse video, a column apart */
    const int row = MT_ROWS - 1;
    mt_fill(0, row, MT_COLS, 1, ' ', cur_fg, cur_bg);
    if (n <= 0) return;
    const int pitch = MT_COLS / n;
    for (int k = 0; k < n; k++) {
        if (!labels[k] || !labels[k][0]) continue;
        mt_field(k * pitch, row, labels[k], pitch - 1, cur_bg, cur_fg);
    }
}

void mt_cursor(int col, int row, bool on) {
    mt_putc(col, row, on ? MT_BLOCK : ' ', cur_fg, cur_bg);
}

void mt_rect(int x, int y, int w, int h, uint8_t pal) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > MSX_FB_WIDTH) w = MSX_FB_WIDTH - x;
    if (y + h > MSX_FB_HEIGHT) h = MSX_FB_HEIGHT - y;
    if (!fb || w <= 0 || h <= 0) return;
    for (int r = 0; r < h; r++) memset(fb + (y + r) * MSX_FB_WIDTH + x, pal, (size_t)w);
}

void mt_glyph(int x, int y, uint8_t ch, int scale, uint8_t pal) {
    const uint8_t *g = font[ch];
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 6; c++)
            if (g[r] & (0x80 >> c)) mt_rect(x + c * scale, y + r * scale, scale, scale, pal);
}

int mt_text_px(int x, int y, const char *s, int scale, uint8_t pal) {
    int n = 0;
    while (*s) mt_glyph(x + n++ * 6 * scale, y, next_char(&s), scale, pal);
    return n * 6 * scale;
}

void mt_glyph_rows(int x, int y, uint8_t ch, int scale, int gap, const uint8_t row_pal[8]) {
    const uint8_t *g = font[ch];
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 6; c++)
            if (g[r] & (0x80 >> c))
                mt_rect(x + c * scale, y + r * scale, scale - gap, scale - gap, row_pal[r]);
}
