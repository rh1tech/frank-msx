/*
 * frank-msx — the file browser: the card's folders, cartridges, disks and
 * tapes; the chosen one as an MSX would show it beside the list.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "browser_view.h"

typedef enum { BROWSER_PICKED, BROWSER_BACK, BROWSER_MENU } browser_result_t;

typedef struct {
    char path[300];
    bv_place_t place;
    bool start;     /* the MSX restarted to start it: a cartridge always, a disk when asked for */
} browser_pick_t;

typedef struct {
    const char *board, *version;
    char *dir;                 /* the folder shown first, and the one left in */
    size_t dir_size;
    const char *in[BV_PLACES]; /* the file names of what is in the slots, the drives and the recorder, or NULL */
} browser_ctx_t;

/* Faded in, until a file is chosen (Enter: a cartridge into slot A, a disk
 * into drive A and started, a tape in; Insert asks where to), B (back to
 * the MSX) or the menu is asked for; faded out. */
browser_result_t browser_run(const browser_ctx_t *c, browser_pick_t *pick);
