/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_menu.h — the 640x480 menus (src/ui) in the emulator's flow: the
 * welcome screen at power-on, F12's menu and F11's files over the paused
 * MSX. Only with PSRAM: without it the SCREEN 0 menus are shown (msx_ui.h).
 */
#ifndef MSX_MENU_H
#define MSX_MENU_H

#include <stdbool.h>

/* After msx_video_init() and the font; false: no menus on this board */
bool msx_menu_init(void);
bool msx_menu_available(void);
/* The welcome screen, before the MSX starts; any key cuts it short */
void msx_menu_welcome(void);
/* The MSX is stopped while it runs (platform.c's Joystick()): the menu, or
 * the files at once; what was chosen is done before it returns */
void msx_menu_run(bool files);
bool msx_menu_is_open(void);

#endif /* MSX_MENU_H */
