/*
 * frank-msx — the menus' pixel font: the MSX's own characters (the BIOS
 * ROM's from the card, or the firmware's stand-in), SCREEN 0's 6x8 cells:
 * the left six pixels of each glyph, each drawn as a box of xs x ys. For
 * the logo, headings, the disks' listings and the welcome screen; running
 * text is Inter (font.h).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PIX_W 6
#define PIX_H 8

/* The font: 256 glyphs of 8 bytes, bit 7 the leftmost pixel. Until it is
 * given nothing is drawn. */
void pix_set_font(const uint8_t *glyphs);

/* Width of s at scale, in pixels (every character PIX_W) */
int pix_width(const char *s, int scale);
/* s with its top at y, each pixel scale x scale; rows: PIX_H palette
 * indices, one per glyph row (a gradient down the letters), or NULL for c
 * everywhere; shadow: a palette index for a drop shadow, or -1. Returns the
 * x after it. */
int pix_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
/* the same, each pixel xs wide and ys high */
int pix_draw_xy(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows, int shadow);
/* Centred on cx */
void pix_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
/* One character by its code (0..255: the MSX's graphics too) */
void pix_draw_code(int x, int y, uint8_t code, int xs, int ys, uint8_t c);
