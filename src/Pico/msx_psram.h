/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_psram.h — the MSX machine's big blocks (RAM, VRAM, cartridges,
 * disks, tapes, save states) on frank-sdk's heap.
 *
 * With PSRAM they go to it; without it (no-PSRAM mode: an MSX1 in SRAM,
 * cartridges in flash) to the SRAM heap.
 */
#ifndef MSX_PSRAM_H
#define MSX_PSRAM_H

#include <stdbool.h>
#include <stdlib.h>

#include "frank/platform.h"

static inline bool psram_present(void) { return frank_psram_size() != 0; }

static inline void *psram_malloc(size_t n) {
    return psram_present() ? frank_psram_malloc(n) : malloc(n);
}

static inline void psram_free(void *p) { free(p); }

#endif /* MSX_PSRAM_H */
