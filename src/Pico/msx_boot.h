/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_boot.h — the power-on screen and the "cannot start" screens.
 *
 * They run before InitMachine(), drawn as MSX SCREEN 0 (msx_text.h) into
 * msx_video's frame buffers: the logo slides in as on an MSX2, then a
 * BASIC screen types what this board will run.
 */
#ifndef MSX_BOOT_H
#define MSX_BOOT_H

#include <stdbool.h>
#include <stdint.h>

/* The power-on screen: about `timeout_ms`; any key or pad button cuts it
 * short. */
void msx_boot_welcome(uint32_t timeout_ms);

/* The SD card, /MSX and the BIOS of `model` (1 MSX1, 2 MSX2, 3 MSX2+).
 * Returns when all are there; until then it says what is missing, as an
 * MSX BASIC error, and tries again at every key (a card put in, a file
 * uploaded over the console). `sd_mounted` is updated. */
void msx_boot_require_bios(bool *sd_mounted, int model);

#endif /* MSX_BOOT_H */
