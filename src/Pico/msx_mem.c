/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_mem.c — the emulator's SRAM lent to the menus' screen (msx_mem.h).
 */

#include "msx_mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico.h"
#include "hardware/sync.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "msx_video.h"
#include "MSX.h"
#include "MCF.h"

/* MSX.c: the cheats file's entries and the cheats in use */
extern MCFEntry MCFEntries[MAXCHEATS];
extern CheatCode CheatCodes[MAXCHEATS];

#define ROW 640
#define ROWS 480
#define SPARE (28u * 1024u)
#define MAX_REG 8

/* ld/frank_post_data.ld's */
extern uint8_t __emu_text_start__[], __emu_text_end__[];
extern const uint8_t __emu_text_load__[];
extern void *frank_sram_malloc(size_t n);

static struct {
    uint8_t *p;
    size_t n;
    size_t rows_n;   /* of it, for rows: less than n where its tail is PIO HDMI's tables, which has to be put aside too */
} reg[MAX_REG];
static int nreg;
static uint8_t *rows[ROWS];   /* read by the line interrupt */
static uint8_t *aside, *temp;
static size_t aside_n;
static bool is_out;
static uint8_t *spare;

void msx_mem_add(void *p, size_t n) {
    if (!p || n < ROW || nreg >= MAX_REG) return;
    for (int i = 0; i < nreg; i++)
        if (reg[i].p == p) return;
    reg[nreg].p = p;
    reg[nreg].n = reg[nreg].rows_n = n;
    nreg++;
}

void msx_mem_init(void) {
    for (int i = 0; i < 3; i++) {
        size_t n;
        uint8_t *f = msx_video_frame(i, &n);
        if (!f) continue;
        const int at = nreg;
        msx_mem_add(f, n);
        if (i == 2 && !spare && !strcmp(frank_video_backend(), "pio") && n > SPARE && nreg > at) {
            reg[at].rows_n -= SPARE;
            spare = f + n - SPARE;
        }
    }
    msx_mem_add(MCFEntries, sizeof MCFEntries);
    msx_mem_add(CheatCodes, sizeof CheatCodes);
}

uint8_t *__not_in_flash_func(msx_mem_row)(int y) { return rows[y]; }

void *msx_mem_spare(size_t *n) {
    if (n) *n = spare ? SPARE : 0;
    return spare;
}

/* the rows over the stretches and the code in turn; the rest from a block
 * of the heap */
static bool build_rows(void) {
    int y = 0;
    for (int i = 0; i < nreg && y < ROWS; i++)
        for (size_t o = 0; o + ROW <= reg[i].rows_n && y < ROWS; o += ROW) rows[y++] = reg[i].p + o;
    const size_t code = (size_t)(__emu_text_end__ - __emu_text_start__);
    for (size_t o = 0; o + ROW <= code && y < ROWS; o += ROW) rows[y++] = __emu_text_start__ + o;
    if (y < ROWS) {
        temp = frank_sram_malloc((size_t)(ROWS - y) * ROW);
        if (!temp) {
            printf("menus: %d rows of the screen, no SRAM for the other %d\n", y, ROWS - y);
            return false;
        }
        for (int k = 0; y < ROWS; k++) rows[y++] = temp + k * ROW;
    }
    return true;
}

bool msx_mem_out(void) {
    if (is_out) return true;
    size_t need = 0;
    for (int i = 0; i < nreg; i++) need += reg[i].n;
    if (need > aside_n) {
        free(aside);
        aside = frank_psram_malloc(need);
        aside_n = aside ? need : 0;
    }
    if (!aside) {
        printf("menus: no PSRAM to put the emulator aside\n");
        return false;
    }
    if (!build_rows()) return false;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++) memcpy(aside + o, reg[i].p, reg[i].n);
    is_out = true;
    return true;
}

void msx_mem_in(void) {
    if (!is_out) return;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++) memcpy(reg[i].p, aside + o, reg[i].n);
    memcpy(__emu_text_start__, __emu_text_load__, (size_t)(__emu_text_end__ - __emu_text_start__));
    free(temp);
    temp = NULL;
    __dsb();
    __isb();
    is_out = false;
}

bool msx_mem_is_out(void) { return is_out; }

const void *msx_mem_aside(const void *p) {
    const uint8_t *b = p;
    if (!is_out) return p;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++)
        if (b >= reg[i].p && b < reg[i].p + reg[i].n) return aside + o + (b - reg[i].p);
    return p;
}
