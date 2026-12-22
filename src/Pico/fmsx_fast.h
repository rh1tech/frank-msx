/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * fmsx_fast.h — fMSX's hot code in SRAM.
 *
 * The Z80 core, the MSX memory and I/O handlers, the line renderers
 * and the common VDP command engines are run for every Z80 instruction
 * or scanline. From flash they are fetched through the 16 KB XIP cache,
 * which the Z80 core alone (about 40 KB) overflows. Their section
 * (ld/frank_post_data.ld) is copied to SRAM at boot, on its own: it is
 * lent to the menus' screen while they are shown (msx_mem.h) and loaded
 * from flash again after.
 */
#ifndef FMSX_FAST_H
#define FMSX_FAST_H

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define FMSX_FAST __attribute__((section(".emu_text.fmsx")))
#else
#define FMSX_FAST
#endif

#endif /* FMSX_FAST_H */
