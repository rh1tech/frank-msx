/*
 * frank-msx — the menu over the paused MSX (F12, a pad's Select + Start or
 * Home): resume, the files, the saved states, restart, settings.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SHOT_W 256
#define SHOT_H 228

typedef struct {
    const uint8_t *shot;          /* SHOT_W x SHOT_H palette indices: the paused MSX */
    uint8_t border;               /* the colour round it */
    const uint8_t (*rgb)[3];      /* its 256 colours */
    const char *title;            /* what is in: the cartridge, the disk, the tape, or the model */
    const char *note;             /* what did not work, or NULL */
    int slots;                    /* the saved states' slots */
    uint32_t used;                /* a bit for each that holds one */
    int *slot;                    /* the one chosen, 0.. */
} ingame_ctx_t;

typedef enum { IG_RESUME, IG_FILES, IG_SAVE, IG_LOAD, IG_RESET, IG_SETTINGS, IG_ITEMS } ig_result_t;

/* Shown over the paused MSX (the screen in its 640x480 mode), until one of
 * those is chosen; faded out. */
ig_result_t ingame_menu(const ingame_ctx_t *c);
