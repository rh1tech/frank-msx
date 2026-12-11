/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * ui_font.h — the built-in 6x8 font (ASCII 32..126), used by the menus
 *             until the MSX BIOS font is read from the SD card.
 */
#ifndef UI_FONT_H
#define UI_FONT_H

#include <stdint.h>

#define UI_FONT_GLYPHS       95   /* ASCII 32..126 */
#define UI_FONT_GLYPH_BYTES   8   /* 8 rows, the left 6 bits of each */

extern const uint8_t ui_font_6x8[UI_FONT_GLYPHS][UI_FONT_GLYPH_BYTES];

#endif /* UI_FONT_H */
