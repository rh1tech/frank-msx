/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_video.c — the MSX picture on frank-sdk's video (see msx_video.h).
 */

#include "msx_video.h"

#include <string.h>

#include "pico.h"
#include "pico/time.h"
#include "hardware/sync.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "msx_mem.h"

#define OUT_W   FRANK_VIDEO_W                        /* 320 */
#define OUT_H   FRANK_VIDEO_H                        /* 240 */
#define SIDE    ((OUT_W - MSX_FB_WIDTH) / 2)         /* 32 */
#define TOP     ((OUT_H - MSX_FB_HEIGHT) / 2)        /* 6 */

#define FRAME_BYTES (MSX_FB_WIDTH * MSX_FB_HEIGHT)

/* Three frame buffers from the SRAM heap; two without PSRAM, where the
 * heap holds the MSX1 itself (then a frame goes on the screen at once,
 * mid-picture, as before frank-sdk). */
static uint8_t *frames[3];
static int nframes;

/* front: on the screen; ready: finished, shown from the next vblank (-1:
 * none); back: being drawn. Both cores change them under `lock`. */
static volatile int front, ready = -1, back = 1;
static volatile uint8_t front_border, ready_border;
static spin_lock_t *lock;

static uint8_t palette[256 * 3];
static volatile bool palette_dirty;
static volatile uint32_t shown_frames;

/* One output row: the backends turn it into pixels inside the callback. */
static uint8_t line[OUT_W] __attribute__((aligned(4)));

/* the menus' 640x480: their rows are msx_mem.c's; an output without
 * 640x480 shows them halved, each pixel the brightest of its 2x2 */
#define UI_W 640
#define UI_H 480
static volatile bool ui_on, ui_half;
static uint8_t ui_lum[256];
static uint8_t half_row[2][UI_W / 2] __attribute__((aligned(4)));

static const uint8_t *__not_in_flash_func(ui_row)(uint32_t row) {
    if (!ui_half) return row < UI_H ? msx_mem_row((int)row) : NULL;
    if (row >= UI_H / 2) return NULL;
    const uint8_t *a = msx_mem_row(2 * (int)row), *b = msx_mem_row(2 * (int)row + 1);
    uint8_t *d = half_row[row & 1];
    for (int x = 0; x < UI_W / 2; x++, a += 2, b += 2) {
        uint8_t p = a[0], q = a[1], r = b[0], t = b[1];
        if (ui_lum[q] > ui_lum[p]) p = q;
        if (ui_lum[t] > ui_lum[r]) r = t;
        d[x] = ui_lum[r] > ui_lum[p] ? r : p;
    }
    return d;
}

static const uint8_t *__not_in_flash_func(msx_row)(uint32_t row) {
    if (ui_on) return ui_row(row);
    const uint32_t fill = front_border * 0x01010101u;
    uint32_t *d = (uint32_t *)line;
    const int y = (int)row - TOP;
    if (y < 0 || y >= MSX_FB_HEIGHT) {
        for (int i = 0; i < OUT_W / 4; i++) d[i] = fill;
        return line;
    }
    const uint32_t *s = (const uint32_t *)(frames[front] + y * MSX_FB_WIDTH);
    for (int i = 0; i < SIDE / 4; i++) d[i] = fill;
    d += SIDE / 4;
    for (int i = 0; i < MSX_FB_WIDTH / 4; i += 4) {
        d[i] = s[i];
        d[i + 1] = s[i + 1];
        d[i + 2] = s[i + 2];
        d[i + 3] = s[i + 3];
    }
    d += MSX_FB_WIDTH / 4;
    for (int i = 0; i < SIDE / 4; i++) d[i] = fill;
    return line;
}

/* core 1, at the end of every frame: the waiting frame goes on the screen */
static void __not_in_flash_func(msx_vsync)(void) {
    uint32_t save = spin_lock_blocking(lock);
    if (ready >= 0) {
        front = ready;
        front_border = ready_border;
        ready = -1;
    }
    spin_unlock(lock, save);
    shown_frames++;
}

static void core1_main(void) {
    frank_video_run(NULL);
}

void msx_video_init(void) {
    lock = spin_lock_init(spin_lock_claim_unused(true));
    nframes = frank_psram_size() ? 3 : 2;
    for (int i = 0; i < nframes; i++) {
        frames[i] = frank_sram_malloc(FRAME_BYTES);
        if (!frames[i]) {   /* the third is a luxury */
            nframes = i;
            break;
        }
        memset(frames[i], 0, FRAME_BYTES);
    }
    if (nframes < 2) panic("msx: no SRAM for the frame buffers");
    frank_video_init();
    frank_video_set_row_callback(msx_row);
    frank_video_set_vsync_callback(msx_vsync);
    frank_video_set_palette(palette, 3);
    frank_launch_core1(core1_main);
}

uint8_t *msx_video_back(void) { return frames[back]; }

void msx_video_present(uint8_t border) {
    uint32_t save = spin_lock_blocking(lock);
    if (nframes == 3) {
        ready = back;
        ready_border = border;
        /* the one buffer neither shown nor waiting */
        back = 3 - front - ready;
    } else {
        const int shown = front;
        front = back;
        front_border = border;
        back = shown;
    }
    spin_unlock(lock, save);
    if (palette_dirty) msx_video_commit();
}

void msx_video_wait_shown(void) {
    if (nframes == 3) {
        while (ready >= 0) tight_loop_contents();
    } else {
        /* shown at once: wait for a vertical blank, for the pacing */
        const uint32_t f = shown_frames;
        while (shown_frames == f) tight_loop_contents();
    }
}

void msx_video_set_rgb(uint8_t idx, uint32_t rgb) {
    uint8_t *p = palette + idx * 3;
    uint8_t r = (uint8_t)(rgb >> 16), g = (uint8_t)(rgb >> 8), b = (uint8_t)rgb;
    if (p[0] == r && p[1] == g && p[2] == b) return;
    p[0] = r;
    p[1] = g;
    p[2] = b;
    palette_dirty = true;
}

void msx_video_commit(void) {
    palette_dirty = false;
    if (!ui_on) frank_video_set_palette(palette, 3);
}

uint32_t msx_video_frames(void) { return shown_frames; }

uint8_t *msx_video_frame(int i, size_t *n) {
    if (n) *n = FRAME_BYTES;
    return i >= 0 && i < nframes ? frames[i] : NULL;
}

void msx_video_wait_vsync(void) {
    const uint32_t f = shown_frames;
    const absolute_time_t until = make_timeout_time_ms(40);
    while (shown_frames == f && !time_reached(until)) tight_loop_contents();
}

/* ---- the menus' 640x480 ---- */

bool msx_video_set_menus(bool on) {
    if (on == ui_on) return true;
    static const uint8_t black[256 * 3];
    frank_video_set_palette(black, 3);
    msx_video_wait_vsync();
    bool half = false;
    if (!frank_video_set_mode(on ? UI_W : FRANK_VIDEO_W, on ? UI_H : FRANK_VIDEO_H)) {
        if (!on || !frank_video_set_mode(FRANK_VIDEO_W, FRANK_VIDEO_H)) {
            frank_video_set_palette(palette, 3);
            return false;
        }
        half = true;
    }
    ui_half = half;
    ui_on = on;
    msx_video_wait_vsync();
    msx_video_wait_vsync();   /* PIO HDMI takes the mode at a frame's start: done with its tables */
    if (!on) {
        palette_dirty = false;
        frank_video_set_palette(palette, 3);
    }
    return true;
}

void msx_video_set_menus_rgb(const uint8_t *pal) {
    for (int i = 0; i < 256; i++) {
        const uint8_t *c = pal + i * 3;
        ui_lum[i] = (uint8_t)((c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8);
    }
    if (ui_on) frank_video_set_palette(pal, 3);
}

/* the frame on the screen, wherever it is (msx_mem.c), with its border */
const uint8_t *msx_video_shot(uint8_t *border) {
    if (border) *border = front_border;
    return msx_mem_aside(frames[front]);
}

const uint8_t *msx_video_rgb(void) { return palette; }

bool msx_video_crt_available(void) {
#if FRANK_VIDEO_CRT
    return !strcmp(frank_video_backend(), "hstx");
#else
    return false;
#endif
}

void msx_video_set_crt(int mode, int strength) {
#if FRANK_VIDEO_CRT
    if (msx_video_crt_available()) {
        frank_video_set_crt(mode, strength);
        if (!ui_on) frank_video_set_palette(palette, 3);
    }
#else
    (void)mode, (void)strength;
#endif
}

/* PIO HDMI's 640x480 tables: the last frame's tail, kept out of the menus' rows */
void *frank_video_hires_memory(size_t n) {
    size_t have = 0;
    void *p = msx_mem_spare(&have);
    return have >= n ? p : NULL;
}
