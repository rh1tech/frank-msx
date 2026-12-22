/*
 * frank-msx — the welcome screen: an MSX in wireframe, turning, on BASIC's
 * blue, a cartridge going into its first slot, under FRANK MSX in the MSX's
 * own letters.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>

typedef struct {
    const char *board, *version;
    const char *clocks;     /* "504 / 168 / 126 MHz" (CPU, PSRAM, flash) */
    const char *machine;    /* what the MSX is: "MSX2+ 512K" */
    const char *notice;     /* a line in red under it, or NULL */
} welcome_ctx_t;

/* Until a button or about seven seconds; faded out. True: a button ended it */
bool welcome_run(const welcome_ctx_t *c);
