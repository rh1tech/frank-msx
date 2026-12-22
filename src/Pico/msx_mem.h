/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_mem.h — the emulator's SRAM lent to the menus' 640x480 screen.
 *
 * The menus' screen is 300 KB, more than the SRAM has free while the MSX
 * runs. Its rows are the emulator's own SRAM instead (frank-build's,
 * frank-c64's, frank-cpc's and frank-micro's way): the three frames, the
 * cheats' tables, and fMSX's hot code (FMSX_FAST, ld/frank_post_data.ld).
 * What they do not cover is a block of the SRAM heap for as long as the
 * menus are shown. msx_mem_out() puts the data aside in PSRAM and
 * msx_mem_in() brings it back and loads the code again from flash:
 * nothing of the emulator may run meanwhile.
 *
 * On PIO HDMI the 640x480 mode's tables (27 KB, frank_video_hires_memory)
 * are the last frame's tail, kept out of the rows: the driver keeps their
 * address from the first time.
 *
 * Only with PSRAM: without it the old SCREEN 0 menus are shown (msx_ui.h).
 */
#ifndef MSX_MEM_H
#define MSX_MEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* After msx_video_init(): the stretches it may lend */
void msx_mem_init(void);
/* A stretch of the emulator's SRAM it may lend (put aside while lent) */
void msx_mem_add(void *p, size_t n);
/* Row y (0..479) of the screen while it is out; in SRAM */
uint8_t *msx_mem_row(int y);
/* PIO HDMI's tables */
void *msx_mem_spare(size_t *n);

/* The emulator out of the way and back */
bool msx_mem_out(void);
void msx_mem_in(void);
bool msx_mem_is_out(void);
/* Where a lent stretch is meanwhile (its copy in PSRAM), or p itself */
const void *msx_mem_aside(const void *p);

#endif /* MSX_MEM_H */
