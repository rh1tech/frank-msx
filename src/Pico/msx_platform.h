/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_platform.h — what platform.c offers the rest of the port.
 */
#ifndef MSX_PLATFORM_H
#define MSX_PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

/* Feed a key to the emulated keyboard or the open menu, as if typed
 * (the console's msx-key): a HID usage code. */
void platform_key(uint8_t hid, bool down);
/* Pressed now, let go three frames later */
void platform_key_tap(uint8_t hid);

/* The 640x480 menus' keys (ui_hal_pico.c): while the mode is on, every key
 * (keyboards and the console's) goes to their queue, none to the MSX */
void platform_set_ui_mode(bool on);
void platform_ui_poll(void);
bool platform_ui_key(uint8_t *hid, bool *down);   /* the next event; false: none */

/* The MSX was just reset: start it without the disk ROM (SHIFT held
 * through its start-up check) */
void platform_boot_without_disk(void);

/* Frame timing for "~C msx-perf~" */
void platform_frame_drawn(void);
void platform_perf_reset(void);
void platform_perf_report(void);
void platform_audio_report(void);

/* Every palette slot again, through the colour filter */
void platform_repaint_palette(uint8_t color_filter);

#endif /* MSX_PLATFORM_H */
