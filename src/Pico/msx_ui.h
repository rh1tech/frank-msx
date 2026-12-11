/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_ui.h — the F11 file manager (cartridges, disks, tape, save
 *            states) and the F12 settings, drawn as MSX SCREEN 0
 *            (msx_text.h).
 *
 * The menus are modal: while one is open the MSX stands still
 * (platform.c runs the menu loop inside Joystick()), and every key goes
 * to `msx_ui_handle_key()` instead of the MSX keyboard.
 *
 * F11 opens the file manager. Its state machine:
 *
 *   SELECT_TARGET → SLOT_ACTION → SELECT_FILE (→ SELECT_MAPPER)
 *     (target = Cart A/B, Disk A/B, Tape; save/load state → STATES)
 */
#ifndef MSX_UI_H
#define MSX_UI_H

#include <stdint.h>
#include <stdbool.h>

/* Call once during InitMachine(): the menus' palette. */
void msx_ui_init(void);

/* True while a menu is open. */
bool msx_ui_is_visible(void);

/* F11 toggles the file manager; F12 toggles the settings. */
void msx_ui_toggle(void);
void msx_ui_toggle_settings(void);
void msx_ui_show(void);
void msx_ui_show_settings(void);
void msx_ui_hide(void);

/* A key for the open menu: the XK_*-style virtual keys platform.c maps
 * (Escape, Enter, arrows, PageUp/Down, Tab, Delete). True if consumed. */
bool msx_ui_handle_key(unsigned int xk);

/* Draws the open menu into `fb` (256x228); returns the border colour's
 * palette index. */
uint8_t msx_ui_render(uint8_t *fb);

/* Shows a "please wait" box at once, for the long SD / PSRAM work
 * (a 4 MB MegaROM, a 720 kB disk image). */
void msx_ui_show_busy(const char *message);

#endif /* MSX_UI_H */
