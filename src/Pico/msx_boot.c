/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_boot.c — the power-on screen and the "cannot start" screens.
 *
 * The power-on screen is an MSX2 starting up: the logo slides in from the
 * right on the blue screen, its colours running through the TMS9918
 * palette, then the screen clears to BASIC, which prints what this board
 * will run, "Ok" and the cursor. The key line at the bottom names the
 * keys of the menus. A missing card or BIOS is reported the same way, as
 * an MSX BASIC error ("Disk offline", "File not found").
 */

#include "msx_boot.h"
#include "msx_settings.h"
#include "msx_text.h"
#include "msx_video.h"
#include "msx_psram.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "ff.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/storage.h"

static const char *const KEYS[] = { "F11 Files", "F12 Settings", "Key: Start" };
#define KEY_COUNT 3

/* ---- input ---------------------------------------------------------- */

/* A key went down or a pad button was pressed since the last call. */
static bool any_input(void) {
    static uint32_t last_pad;
    frank_input_poll();
    bool hit = false;
    frank_key_t ev;
    while (frank_input_key(&ev))
        if (ev.down) hit = true;
    uint32_t pad = frank_input_pad(0) | frank_input_pad(1);
    if (pad & ~last_pad) hit = true;
    last_pad = pad;
    return hit;
}

/* Between frames: the watchdog, the console, then the next vertical blank */
static void next_frame(uint8_t border) {
    msx_video_present((uint8_t)(MSX_UI_PAL + border));
    frank_watchdog_feed();
    frank_crumb_tick();
    frank_console_poll(NULL, NULL);
    msx_video_wait_shown();
}

/* ---- what this board runs ------------------------------------------ */

static const char *video_name(void) {
#if FRANK_VIDEO_OUT_VGA
    return "VGA";
#elif FRANK_VIDEO_OUT_COMPOSITE
    return "Composite";
#elif FRANK_VIDEO_OUT_CVBS
    return "Composite, one pin";
#elif FRANK_VIDEO_HDMI_MURM
    return "DVI";
#else
    return "HDMI";
#endif
}

#define INFO_LINES 12
static char info[INFO_LINES][MT_COLS + 1];
static int info_count;

static void info_add(const char *fmt, const char *a, const char *b, const char *c) {
    if (info_count < INFO_LINES)
        snprintf(info[info_count++], MT_COLS + 1, fmt, a, b, c);
}

static void build_info(void) {
    char clk[16], mem[24], model[40];
    info_count = 0;
    info_add("FRANK MSX BASIC version %s%s%s", FRANK_MSX_VERSION, "", "");
    info_add("Copyright 2026 by Mikhail Matveev%s%s%s", "", "", "");
    info_add("fMSX 6.0 (C) Marat Fayzullin%s%s%s", "", "", "");
    info_add("%s%s%s", "", "", "");
    snprintf(clk, sizeof(clk), "%lu MHz", (unsigned long)(clock_get_hz(clk_sys) / 1000000));
    info_add("Board    FRANK %s, %s%s", FRANK_BOARD_ID, clk, "");
    if (psram_present())
        snprintf(mem, sizeof(mem), "PSRAM %u MB", (unsigned)(frank_psram_size() >> 20));
    else
        snprintf(mem, sizeof(mem), "no PSRAM: MSX1 only");
    info_add("Memory   %s%s%s", mem, "", "");
    info_add("Video    %s, sound %s%s", video_name(), msx_settings_audio_name(), "");
    snprintf(model, sizeof(model), "%s %s",
             msx_settings_value_label(MSX_SETTING_MODEL),
             msx_settings_value_label(MSX_SETTING_REGION));
    info_add("Machine  %s, RAM %s%s", model, msx_settings_value_label(MSX_SETTING_RAM), "");
    info_add("         VRAM %s%s%s", msx_settings_value_label(MSX_SETTING_VRAM), "", "");
    info_add("%s%s%s", "", "", "");
    info_add("Ok%s%s%s", "", "", "");
}

/* ---- the logo -------------------------------------------------------- */

/* The colours the logo runs through: the TMS9918's bright ones */
static const uint8_t RAINBOW[] = {
    MT_LT_RED, MT_RED, MT_DK_YELLOW, MT_LT_YELLOW, MT_LT_GREEN, MT_GREEN,
    MT_CYAN, MT_LT_BLUE, MT_MAGENTA, MT_WHITE,
};
#define RAINBOW_N ((int)(sizeof(RAINBOW) / sizeof(RAINBOW[0])))

/* `s` in big dots: each font dot a (scale-1)-square with a gap, so it
 * reads as the dot matrix it is; each dot row in its own colour */
static void logo_text(int x, int y, const char *s, int scale, int phase, bool shadow) {
    uint8_t rows[8];
    for (int r = 0; r < 8; r++)
        rows[r] = shadow ? (uint8_t)(MSX_UI_PAL + MT_BLACK)
                         : (uint8_t)(MSX_UI_PAL + RAINBOW[(r + phase) % RAINBOW_N]);
    for (int i = 0; s[i]; i++)
        mt_glyph_rows(x + i * 6 * scale, y, (uint8_t)s[i], scale, 1, rows);
}

/* ---- the power-on screen ---------------------------------------------- */

void msx_boot_welcome(uint32_t timeout_ms) {
    build_info();
    const uint64_t t0 = time_us_64();
    const uint32_t logo_ms = 2600;
    (void)any_input();   /* whatever the keyboard said at power-on */
    for (uint32_t frame = 0;; frame++) {
        const uint32_t ms = (uint32_t)((time_us_64() - t0) / 1000);
        if (ms >= timeout_ms) break;
        if (frame > 15 && any_input()) break;
        uint8_t *fb = msx_video_back();
        if (ms < logo_ms) {
            /* the MSX2's start: the logo comes in from the right and stops */
            mt_begin(fb, MT_WHITE, MT_DK_BLUE, MT_DK_BLUE);
            const int scale = 8, w = 3 * 6 * scale;
            const int x_end = (MSX_FB_WIDTH - w) / 2 + 4;
            int x = x_end;
            if (ms < 900) {
                /* ease out: fast at first, slowing to a stop */
                const int left = 900 - (int)ms;
                x = x_end + (MSX_FB_WIDTH - x_end) * left * left / (900 * 900);
            }
            const int phase = (int)(ms / 70);
            logo_text(x + 3, 62 + 3, "MSX", scale, 0, true);
            logo_text(x, 62, "MSX", scale, phase, false);
            if (ms >= 1000) {
                mt_text_px((MSX_FB_WIDTH - 5 * 6 * 2) / 2, 34, "FRANK", 2,
                           (uint8_t)(MSX_UI_PAL + MT_WHITE));
                mt_center(17, "MSX emulator for the RP2350", MT_WHITE, MT_DK_BLUE);
                char line[MT_COLS + 1];
                snprintf(line, sizeof(line), "version %s", FRANK_MSX_VERSION);
                mt_center(19, line, MT_CYAN, MT_DK_BLUE);
                mt_center(22, "Copyright 2026 by Mikhail Matveev", MT_GREY, MT_DK_BLUE);
            }
            next_frame(MT_DK_BLUE);
            continue;
        }
        /* BASIC: the lines printed fast, as the BIOS prints them, then the
         * blinking cursor under "Ok" */
        mt_begin(fb, MT_WHITE, MT_DK_BLUE, MT_DK_BLUE);
        int budget = (int)(ms - logo_ms) / 3;   /* characters so far */
        int row = 0, col = 0;
        for (int i = 0; i < info_count; i++) {
            int len = (int)strlen(info[i]);
            int n = budget < len ? budget : len;
            if (n > 0) mt_printn(0, i, info[i], n, MT_WHITE, MT_DK_BLUE);
            budget -= len;
            row = i;
            col = n;
            if (budget < 0) break;
            /* every line takes a moment, the empty ones too */
            budget -= 2;
            if (budget < 0) break;
            row = i + 1;
            col = 0;
        }
        mt_fkeys(KEYS, KEY_COUNT);
        mt_cursor(col, row, budget >= 0 ? ((ms / 300) & 1) == 0 : true);
        next_frame(MT_DK_BLUE);
    }
    /* back to the emulator's black until fMSX draws its first frame */
    memset(msx_video_back(), 0, MSX_FB_WIDTH * MSX_FB_HEIGHT);
    msx_video_present(0);
    msx_video_wait_shown();
}

/* ---- the card and the BIOS ------------------------------------------- */

typedef enum { BOOT_OK, BOOT_NO_SD, BOOT_NO_DIR, BOOT_NO_BIOS } boot_check_t;

static bool file_exists(const char *path) {
    FILINFO fno;
    return f_stat(path, &fno) == FR_OK && !(fno.fattrib & AM_DIR);
}

static bool dir_exists(const char *path) {
    FILINFO fno;
    return f_stat(path, &fno) == FR_OK && (fno.fattrib & AM_DIR);
}

/* The BIOS files of `model`, fMSX's names in /MSX */
static void bios_files(int model, const char **a, const char **b) {
    *a = model == 1 ? "MSX.ROM" : model == 2 ? "MSX2.ROM" : "MSX2P.ROM";
    *b = model == 1 ? NULL : model == 2 ? "MSX2EXT.ROM" : "MSX2PEXT.ROM";
}

static boot_check_t check(bool sd, int model, const char **missing) {
    *missing = NULL;
    if (!sd) return BOOT_NO_SD;
    if (!dir_exists("/MSX")) return BOOT_NO_DIR;
    const char *a, *b;
    bios_files(model, &a, &b);
    char path[32];
    snprintf(path, sizeof(path), "/MSX/%s", a);
    if (!file_exists(path)) { *missing = a; return BOOT_NO_BIOS; }
    if (b) {
        snprintf(path, sizeof(path), "/MSX/%s", b);
        if (!file_exists(path)) { *missing = b; return BOOT_NO_BIOS; }
    }
    return BOOT_OK;
}

static void error_screen(boot_check_t why, int model, const char *missing, bool cursor) {
    mt_begin(msx_video_back(), MT_WHITE, MT_DK_BLUE, MT_DK_BLUE);
    char line[MT_COLS + 1];
    snprintf(line, sizeof(line), "FRANK MSX BASIC version %s", FRANK_MSX_VERSION);
    mt_print(0, 0, line, MT_WHITE, MT_DK_BLUE);
    mt_print(0, 1, "Copyright 2026 by Mikhail Matveev", MT_WHITE, MT_DK_BLUE);
    /* the error as MSX BASIC words it */
    const char *err = why == BOOT_NO_SD ? "Disk offline" :
                      why == BOOT_NO_DIR ? "Path not found" : "File not found";
    mt_print(0, 3, err, MT_WHITE, MT_DK_BLUE);
    mt_print(0, 4, "Ok", MT_WHITE, MT_DK_BLUE);
    int row = 6;
    const char *a, *b;
    bios_files(model, &a, &b);
    switch (why) {
    case BOOT_NO_SD:
        mt_print(0, row++, "No SD card. Insert a FAT32 or exFAT", MT_LT_YELLOW, MT_DK_BLUE);
        mt_print(0, row++, "card with the MSX BIOS ROMs in /MSX.", MT_LT_YELLOW, MT_DK_BLUE);
        break;
    case BOOT_NO_DIR:
        mt_print(0, row++, "The card has no /MSX folder. Make one", MT_LT_YELLOW, MT_DK_BLUE);
        mt_print(0, row++, "and copy the MSX BIOS ROMs into it.", MT_LT_YELLOW, MT_DK_BLUE);
        break;
    default:
        snprintf(line, sizeof(line), "/MSX/%s is missing.", missing ? missing : "?");
        mt_print(0, row++, line, MT_LT_YELLOW, MT_DK_BLUE);
        mt_print(0, row++, "This machine needs, in /MSX:", MT_LT_YELLOW, MT_DK_BLUE);
        snprintf(line, sizeof(line), "  %s  %s", a, b ? b : "");
        mt_print(0, row++, line, MT_LT_YELLOW, MT_DK_BLUE);
        break;
    }
    row++;
    mt_print(0, row++, "Press any key to try again.", MT_WHITE, MT_DK_BLUE);
    mt_cursor(0, row, cursor);
}

void msx_boot_require_bios(bool *sd_mounted, int model) {
    bool reported = false;
    for (;;) {
        const char *missing;
        boot_check_t why = check(*sd_mounted, model, &missing);
        if (why == BOOT_OK) return;
        if (!reported) {
            printf("boot: cannot start the MSX: %s%s\n",
                   why == BOOT_NO_SD ? "no SD card" : why == BOOT_NO_DIR ? "no /MSX" : "missing /MSX/",
                   missing ? missing : "");
            /* a stable screen, not a failed boot: the boot guard may rest */
            frank_boot_ok();
            reported = true;
        }
        /* wait for a key, the cursor blinking */
        (void)any_input();
        for (uint32_t frame = 0;; frame++) {
            error_screen(why, model, missing, (frame / 18) & 1 ? false : true);
            next_frame(MT_DK_BLUE);
            if (any_input()) break;
        }
        if (!*sd_mounted) *sd_mounted = frank_sd_mount() == FR_OK;
        if (*sd_mounted) mt_load_font();
    }
}
