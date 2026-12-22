/*
 * frank-msx — the menus' pixel font (see pixfont.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "pixfont.h"

#include <string.h>

#include "gfx.h"

static const uint8_t *font;

void pix_set_font(const uint8_t *glyphs) { font = glyphs; }

static inline bool dot(uint8_t bits, int k) { return (bits & (0x80 >> k)) != 0; }

int pix_width(const char *s, int scale) { return (int)strlen(s) * PIX_W * scale; }

void pix_draw_code(int x, int y, uint8_t code, int xs, int ys, uint8_t c) {
    if (!font) return;
    const uint8_t *g = font + code * 8;
    for (int j = 0; j < PIX_H; j++)
        for (int i = 0; i < PIX_W; i++)
            if (dot(g[j], i)) gfx_fill(x + i * xs, y + j * ys, xs, ys, c);
}

static int draw_pass(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows) {
    if (!font) return x;
    for (; *s; s++, x += PIX_W * xs) {
        const uint8_t *g = font + (uint8_t)*s * 8;
        for (int j = 0; j < PIX_H; j++) {
            const uint8_t col = rows ? rows[j] : c;
            for (int i = 0; i < PIX_W; i++)
                if (dot(g[j], i)) gfx_fill(x + i * xs, y + j * ys, xs, ys, col);
        }
    }
    return x;
}

int pix_draw_xy(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows, int shadow) {
    if (shadow >= 0) draw_pass(x + xs, y + ys, s, xs, ys, (uint8_t)shadow, NULL);
    return draw_pass(x, y, s, xs, ys, c, rows);
}

int pix_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    return pix_draw_xy(x, y, s, scale, scale, c, rows, shadow);
}

void pix_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    pix_draw(cx - pix_width(s, scale) / 2, y, s, scale, c, rows, shadow);
}
