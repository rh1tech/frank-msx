/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * frank-msx — MSX emulator for RP2350
 *
 * frank-sdk brought up the clocks, PSRAM and the heap before main().
 * main() mounts the SD card, reads the settings (a saved CPU clock is
 * applied before anything else starts), starts the picture on core 1,
 * the input and the sound, shows the power-on screen, checks the BIOS
 * and then hands control to fMSX by calling StartMSX().
 */

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>

#include "frank/input.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "ff.h"

#include "MSX.h"
#include "EMULib.h"
#include "msx_boot.h"
#include "msx_loader.h"
#include "msx_menu.h"
#include "msx_platform.h"
#include "msx_psram.h"
#include "msx_settings.h"
#include "msx_text.h"
#include "msx_ui.h"
#include "msx_video.h"

#ifndef FRANK_MSX_MODEL
#define FRANK_MSX_MODEL 3   /* default: MSX2+ */
#endif

extern int InitMachine(void);
extern void TrashMachine(void);
extern int StartMSX(int NewMode, int NewRAMPages, int NewVRAMPages);
extern void TrashMSX(void);

/* ---- console commands (the bench: frank-sdk's "~C cmd~") ------------- */

static void cmd_perf(const char *args) { (void)args; platform_perf_report(); }
static void cmd_audio(const char *args) { (void)args; platform_audio_report(); }
static void cmd_perf_reset(const char *args) {
    (void)args;
    platform_perf_reset();
    printf("msx: performance counters reset\n");
}

/* "msx-key NAME [down|up]": a key as if typed (a tap held for three
 * frames without the second word). NAME: f11 f12 up down left right enter
 * escape space tab delete insert home backspace pgup pgdn, a letter or a digit, or a HID usage as 0xNN. */
static void cmd_key(const char *args) {
    char name[16] = "", edge[8] = "";
    if (sscanf(args, "%15s %7s", name, edge) < 1) {
        printf("msx: key name required\n");
        return;
    }
    static const struct { const char *name; uint8_t hid; } keys[] = {
        {"f11", 0x44}, {"f12", 0x45}, {"up", 0x52}, {"down", 0x51}, {"left", 0x50},
        {"right", 0x4F}, {"enter", 0x28}, {"escape", 0x29}, {"esc", 0x29},
        {"space", 0x2C}, {"tab", 0x2B}, {"delete", 0x4C}, {"insert", 0x49},
        {"home", 0x4A}, {"backspace", 0x2A}, {"pgup", 0x4B},
        {"pgdn", 0x4E}, {"f1", 0x3A}, {"f2", 0x3B}, {"f3", 0x3C}, {"f4", 0x3D},
        {"f5", 0x3E}, {"shift", 0xE1}, {"ctrl", 0xE0}, {"graph", 0xE2},
    };
    uint8_t hid = 0;
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (!strcasecmp(name, keys[i].name)) hid = keys[i].hid;
    if (!hid && name[0] == '0' && name[1] == 'x') hid = (uint8_t)strtoul(name, NULL, 16);
    if (!hid && !name[1]) {
        char c = name[0];
        if (c >= 'a' && c <= 'z') hid = (uint8_t)(0x04 + c - 'a');
        else if (c >= 'A' && c <= 'Z') hid = (uint8_t)(0x04 + c - 'A');
        else if (c >= '1' && c <= '9') hid = (uint8_t)(0x1E + c - '1');
        else if (c == '0') hid = 0x27;
    }
    if (!hid) {
        printf("msx: unknown key %s\n", name);
        return;
    }
    if (!edge[0]) platform_key_tap(hid);
    else platform_key(hid, !strcmp(edge, "down"));
    printf("msx: key 0x%02x %s\n", hid, edge[0] ? edge : "pressed");
}

/* "msx-cart /dir/game.rom": into cartridge slot A, the MSX reset */
static void cmd_cart(const char *args) {
    if (msx_ui_is_visible() || msx_menu_is_open()) { printf("msx: close the menu first\n"); return; }
    const char *slash = strrchr(args, '/');
    if (!slash || !slash[1] || (size_t)(slash - args) >= sizeof(msx_current_dir)) {
        printf("msx: expected /directory/game.rom\n");
        return;
    }
    size_t n = (size_t)(slash - args);
    if (!n) strcpy(msx_current_dir, "/");
    else { memcpy(msx_current_dir, args, n); msx_current_dir[n] = 0; }
    int count = msx_rescan();
    for (int i = 0; i < count; i++)
        if (!strcasecmp(msx_entries[i].name, slash + 1)) {
            int rc = msx_mount_entry(i, MSX_TARGET_CART_A, true);
            printf("msx: %s %s\n", args, rc ? "failed" : "in slot A");
            return;
        }
    printf("msx: %s not found\n", args);
}

/* "msx-ls [/dir]": a folder of the card */
static void cmd_ls(const char *args) {
    const char *dir = *args ? args : "/MSX";
    FFDIR d;
    FILINFO fi;
    if (f_opendir(&d, dir) != FR_OK) {
        printf("msx: cannot open %s\n", dir);
        return;
    }
    int n = 0;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_DIR) printf("  <dir>     %s\n", fi.fname);
        else printf("  %9lu %s\n", (unsigned long)fi.fsize, fi.fname);
        n++;
    }
    f_closedir(&d);
    printf("msx: %d entries\n", n);
}

int main(void) {
    frank_init("frank-msx", FRANK_MSX_VERSION);

    /* The SD card and the settings first: a saved CPU clock is applied
     * before the picture and the sound start. */
    bool sd_mounted = frank_sd_mount() == FR_OK;
    if (!sd_mounted) printf("msx: no SD card\n");

    /* The machine at the first start; /MSX/msx.ini has the user's. */
#if FRANK_MSX_MODEL == 3
    /* MSX2+ defaults: PAL region, 512 kB main RAM, 512 kB VRAM.
     * Some MegaROMs (e.g. Castlevania ROM hack of Vampire Killer)
     * hang on NTSC-60 Hz or <512 kB configs — their H.TIMI handler
     * assumes European PAL timing and mapper regions beyond bank 3. */
    Mode      = MSX_MSX2P | MSX_PAL | MSX_GUESSA | MSX_GUESSB;
    RAMPages  = 32;  /* 512 kB main RAM  */
    VRAMPages = 32;  /* 512 kB VRAM      */
#elif FRANK_MSX_MODEL == 2
    Mode      = MSX_MSX2 | MSX_PAL | MSX_GUESSA | MSX_GUESSB;
    RAMPages  = 32;  /* 512 kB main RAM (matches Philips NMS-8280)   */
    VRAMPages = 8;   /* 128 kB VRAM                                  */
#else
    Mode      = MSX_MSX1 | MSX_PAL | MSX_GUESSA | MSX_GUESSB;
    RAMPages  = 4;   /* 64 kB main RAM */
    VRAMPages = 2;   /* 32 kB VRAM     */
#endif
    /* Single BIOS / ROM directory on the SD card — MSX.ROM,
     * MSX2.ROM/MSX2EXT.ROM, MSX2P.ROM/MSX2PEXT.ROM and optional
     * DISK.ROM side by side under /MSX/. */
    ProgDir = "/MSX";

    msx_settings_init_from_bootstate();
    if (sd_mounted) msx_settings_load();
    if (msx_settings_boot_clock() && sd_mounted) {
        f_unmount("");
        sd_mounted = frank_sd_mount() == FR_OK;   /* clk_peri moved with clk_sys */
    }
    {
        int m, r, v;
        msx_settings_compose(&m, &r, &v);
        Mode = m; RAMPages = r; VRAMPages = v;
        if (!psram_present()) {
            /* SRAM holds only an MSX1: 64 kB RAM, 32 kB VRAM. */
            Mode = (Mode & ~MSX_MODEL) | MSX_MSX1;
            RAMPages = 4; VRAMPages = 2;
        }
    }
    printf("msx: PSRAM %u kB, clk_sys %lu MHz\n", (unsigned)(frank_psram_size() >> 10),
           (unsigned long)(clock_get_hz(clk_sys) / 1000000));

    /* The picture on core 1, the menus' colours and the MSX font */
    msx_video_init();
    mt_install_palette();
    if (sd_mounted) mt_load_font();

    frank_input_init();
    if (!msx_settings_audio_start()) printf("msx: no sound output\n");

    frank_console_add("msx-perf", cmd_perf, "MSX frame timing");
    frank_console_add("msx-perf-reset", cmd_perf_reset, "reset MSX frame timing");
    frank_console_add("msx-key", cmd_key, "NAME [down|up]: a key to the MSX or the menu");
    frank_console_add("msx-cart", cmd_cart, "/DIR/GAME.ROM: into slot A, reset");
    frank_console_add("msx-ls", cmd_ls, "[/DIR]: a folder of the SD card");
    frank_console_add("msx-audio", cmd_audio, "sound frames written, dropped, played");

    /* the 640x480 menus (with PSRAM), else the SCREEN 0 ones */
    if (msx_menu_init()) msx_menu_welcome();
    else msx_boot_welcome(8000);

    /* Without PSRAM only MSX1 runs (see ResetMSX), so only MSX.ROM is
     * required. */
    int model = (Mode & MSX_MODEL) == MSX_MSX1 ? 1 : (Mode & MSX_MODEL) == MSX_MSX2 ? 2 : 3;
    msx_boot_require_bios(&sd_mounted, model);

    Verbose = 1;
    if (!InitMachine()) {
        printf("InitMachine() FAILED\n");
        frank_reboot(false);
    }

    /* Apply live bits (frame skip / palette / cheat mask) once the
     * machine is up. */
    msx_settings_apply_visual();

    frank_boot_ok();
    msx_settings_boot_ok();
    frank_watchdog_start(10000);
    platform_perf_reset();

    /* Enter emulation — runs the Z80 until ExitNow is raised. */
    StartMSX(Mode, RAMPages, VRAMPages);

    TrashMSX();
    TrashMachine();
    printf("Emulation ended.\n");
    frank_reboot_clean(false);
}
