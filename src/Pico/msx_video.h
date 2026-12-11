/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_video.h — the MSX picture on frank-sdk's video.
 *
 * fMSX draws 256x228 8-bit frames (NARROW: no side borders in the
 * buffer). frank-sdk shows 320x240: each frame is centred, and the 32
 * columns left and right and the 6 rows above and below are filled with
 * the border colour given at msx_video_present(), as on a real MSX.
 *
 * Three frame buffers in SRAM: one shown, one finished and waiting for the
 * next vertical blank, one being drawn. Core 0 draws, core 1 runs the
 * output (its line interrupt and the vsync callback).
 *
 * Palette entries 0..239 belong to the emulator (platform.c), 240..255 to
 * the menus and the boot screens (MSX_UI_PAL + TMS9918 colour number).
 */
#ifndef MSX_VIDEO_H
#define MSX_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#define MSX_FB_WIDTH   256
#define MSX_FB_HEIGHT  228

/* The menus' palette: MSX_UI_PAL + n is TMS9918 colour n (0..15). */
#define MSX_UI_PAL     240

/* Frame buffers, palette and the output on core 1. After frank_init(). */
void msx_video_init(void);

/* The buffer to draw the next frame into (MSX_FB_WIDTH bytes a row). */
uint8_t *msx_video_back(void);
/* The back buffer is finished: shown from the next vertical blank with
 * `border` (a palette index) around it. A frame still waiting is dropped. */
void msx_video_present(uint8_t border);
/* Wait until the frame given to msx_video_present() is on the screen. */
void msx_video_wait_shown(void);

/* Palette entry `idx` = 0xRRGGBB, sent with the next msx_video_commit(). */
void msx_video_set_rgb(uint8_t idx, uint32_t rgb);
/* Changed entries go out from the next vertical blank. */
void msx_video_commit(void);

uint32_t msx_video_frames(void);

#endif /* MSX_VIDEO_H */
