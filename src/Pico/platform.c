/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * platform.c — fMSX host-layer implementation for RP2350 (replaces Unix.c).
 *
 * Responsibilities:
 *   - InitMachine / TrashMachine lifecycle
 *   - Framebuffer + palette plumbing via msx_video.c (frank-sdk video)
 *   - Joystick()/Keyboard()/Mouse() hooks on frank-sdk input (USB, PS/2,
 *     NES pads)
 *   - PutImage() — hand the finished frame to the output
 *   - SetColor() — palette entries
 *   - EMULib's audio backend (InitAudio/TrashAudio/WriteAudio/
 *     GetFreeAudio/PauseAudio/SetSyncTimer) on frank-sdk audio
 *
 * RefreshLine[] screen-mode handlers live in CommonMux.h. We include it
 * here so the per-depth refresh routines get compiled into this TU;
 * CommonMux.h's first include of Common.h (without depth suffixes) also
 * provides the bare `RefreshLine0..Tx80` / `RefreshBorder` / `RefreshScreen`
 * symbols that MSX.c references directly.
 */

#include "MSX.h"
#include "EMULib.h"
#include "Sound.h"

#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/clocks.h"

#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"

#include "msx_platform.h"
#include "msx_menu.h"
#include "msx_ui.h"
#include "msx_settings.h"
#include "msx_tape.h"
#include "msx_video.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ---- Framebuffer sizing (NARROW: no WideScreen buffer) --------------- */
#define WIDTH   MSX_FB_WIDTH   /* 272 */
#define HEIGHT  MSX_FB_HEIGHT  /* 228 */

/* Globals the Common.h / Wide.h screen drivers (included via CommonMux.h)
 * expect to exist in this file. They mirror the Unix.c layout. */
Image NormScreen;              /* Main screen image */
Image WideScreen;              /* Wide screen image (unused in NARROW build) */
static pixel *XBuf;            /* NormScreen backing   (from Common.h) */
static pixel *WBuf;            /* WideScreen backing   (from Wide.h)   */
static unsigned int XPal[80];  /* Current palette (indexes into HW palette) */
static unsigned int BPal[256]; /* SCREEN8 palette */
static unsigned int XPal0;     /* Background color entry (transparent) */

volatile byte XKeyState[20];   /* Extended keyboard state */

int UseEffects  = 0;
int InMenu      = 0;
int UseZoom     = 1;
int UseSound    = 22050;
int SyncFreq    = 60;
int FastForward = 0;
int SndSwitch;
int SndVolume;
int OldScrMode  = 0;

const char *Title = "fMSX 6.0";

/* Per-port joystick mask, updated by poll_inputs().
 *   [0] = MSX joystick port A
 *   [1] = MSX joystick port B
 * NES pad 1 + USB pad 0 feed port A; NES pad 2 + USB pad 1 feed port B. */
static volatile unsigned int g_joy_mask[2] = { 0, 0 };

/* Frame pacing (60 Hz sync timer) — see SetSyncTimer / WaitSyncTimer. */
static int g_sync_hz = 0;

/* Forward decls */
void PutImage(void);
static unsigned int alloc_palette_entry(unsigned char R, unsigned char G, unsigned char B);

/* Pull in the per-depth refresh routines and screen dispatch table.
 *
 * CommonMux.h first includes Common.h + Wide.h WITHOUT depth suffixes,
 * producing bare RefreshLine0..Tx80, RefreshBorder, RefreshScreen, etc.
 * Those are the symbols MSX.c references directly. It then re-includes
 * them three times (BPP8/16/32) with suffixed names and defines
 * SetScreenDepth() to populate fMSX's RefreshLine[] table at runtime.
 */
#include "CommonMux.h"

/* ==================================================================
 * EMULib Image / Video API (replaces LibUnix.c implementations)
 * ================================================================== */

pixel *NewImage(Image *Img, int Width, int Height) {
    if (!Img) return NULL;
    size_t pix = (size_t)Width * (size_t)Height * sizeof(pixel);
    Img->Data = (pixel *)malloc(pix);
    if (!Img->Data) { Img->D = 0; return NULL; }
    memset(Img->Data, 0, pix);
    Img->W = Img->L = Width;
    Img->H = Height;
    Img->D = 8;  /* palette-indexed on RP2350 HDMI driver */
    Img->Cropped = 0;
    return Img->Data;
}

void FreeImage(Image *Img) {
    if (!Img || !Img->Data) return;
    free(Img->Data);
    Img->Data = NULL;
    Img->W = Img->H = Img->L = 0;
}

void ClearImage(Image *Img, pixel C) {
    if (!Img || !Img->Data) return;
    memset(Img->Data, (int)C, (size_t)Img->W * (size_t)Img->H * sizeof(pixel));
}

Image *VideoImg = NULL;
int VideoX = 0, VideoY = 0, VideoW = 0, VideoH = 0;

void SetVideo(Image *Img, int X, int Y, int W, int H) {
    VideoImg = Img;
    VideoX = X; VideoY = Y; VideoW = W; VideoH = H;
}

int ShowVideo(void) {
    /* Nothing to do: PutImage() hands every frame to msx_video.c. */
    return 1;
}

pixel GetColor(unsigned char R, unsigned char G, unsigned char B) {
    return (pixel)alloc_palette_entry(R, G, B);
}

/* Raw RGB cache for every palette slot we ever programmed.
 * Every path that writes the HDMI palette routes through pal_push(),
 * which stores the requested color here and re-applies the active
 * color filter before handing the value to the HDMI driver. On a
 * filter change we just iterate this table and push fresh values. */
#include "msx_settings.h"
static uint8_t  s_raw_rgb[256][3];
static uint8_t  s_pal_valid[256];        /* 1 if slot is in use */
static uint8_t  s_color_filter = MSX_COLOR_NORMAL;

static inline uint8_t clip_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Apply the current filter to (R,G,B) and return the 0xRRGGBB value. */
static uint32_t filter_rgb(uint8_t R, uint8_t G, uint8_t B) {
    /* Luminance approximation: Y = 0.299R + 0.587G + 0.114B */
    int Y = (R * 77 + G * 150 + B * 29) >> 8;
    switch (s_color_filter) {
        case MSX_COLOR_MONO:
            R = G = B = (uint8_t)Y;
            break;
        case MSX_COLOR_SEPIA: {
            /* Classic sepia matrix. */
            int nr = (R * 100 + G * 196 + B *  48) >> 8;
            int ng = (R *  89 + G * 174 + B *  43) >> 8;
            int nb = (R *  69 + G * 136 + B *  33) >> 8;
            R = clip_u8(nr); G = clip_u8(ng); B = clip_u8(nb);
            break;
        }
        case MSX_COLOR_GREEN:
            R = 0; G = (uint8_t)Y; B = 0;
            break;
        case MSX_COLOR_AMBER:
            R = (uint8_t)Y;
            G = clip_u8((Y * 3) / 4);
            B = 0;
            break;
        case MSX_COLOR_NORMAL:
        default:
            break;
    }
    return ((uint32_t)R << 16) | ((uint32_t)G << 8) | B;
}

static void pal_push(uint8_t idx, uint8_t R, uint8_t G, uint8_t B) {
    s_raw_rgb[idx][0] = R;
    s_raw_rgb[idx][1] = G;
    s_raw_rgb[idx][2] = B;
    s_pal_valid[idx]  = 1;
    msx_video_set_rgb(idx, filter_rgb(R, G, B));
}

void SetPalette(pixel N, unsigned char R, unsigned char G, unsigned char B) {
    pal_push((uint8_t)N, R, G, B);
}

/* Iterate every slot we've ever set and re-push with the new filter.
 * Called by msx_settings_apply_visual() when the Color setting changes. */
void platform_repaint_palette(uint8_t color_filter) {
    s_color_filter = color_filter;
    for (int i = 0; i < 256; ++i) {
        if (s_pal_valid[i])
            msx_video_set_rgb((uint8_t)i,
                filter_rgb(s_raw_rgb[i][0], s_raw_rgb[i][1], s_raw_rgb[i][2]));
    }
}

/* fMSX's Common.h uses X11GetColor() to map an (R,G,B) triple to an
 * entry in the hardware palette. We reserve entries 0-15 for the MSX's
 * 16-color palette (set via SetColor) and allocate entries 16..240 on
 * demand for SCREEN8 / YJK colors. */
static uint8_t s_pal_cursor = 16;

static unsigned int alloc_palette_entry(unsigned char R, unsigned char G, unsigned char B) {
    uint8_t idx = s_pal_cursor++;
    if (s_pal_cursor >= MSX_UI_PAL) s_pal_cursor = 16;  /* 240.. are the menus' */
    pal_push(idx, R, G, B);
    return idx;
}

unsigned int X11GetColor(unsigned char R, unsigned char G, unsigned char B) {
    return alloc_palette_entry(R, G, B);
}

/* ==================================================================
 * SetColor() — called by MSX.c to define 16-color palette
 * ================================================================== */
void SetColor(byte N, byte R, byte G, byte B) {
    /* Fixed-slot palette: entry 0..15 = MSX palette. */
    uint8_t idx = N;
    pal_push(idx, R, G, B);
    if (N == 0)      XPal0 = idx;
    else if (N < 80) XPal[N] = idx;
}

/* ==================================================================
 * Sync timer — wall-clock deadline pacer.
 *
 * Rather than a one-shot latch (which drifts when a frame runs long),
 * we schedule the next frame deadline as an absolute timestamp and
 * busy-wait to it. If the emulator overruns the budget we roll the
 * deadline forward so we don't try to "catch up" by running faster.
 * ================================================================== */
static uint64_t g_next_frame_us = 0;

int SetSyncTimer(int Hz) {
    g_sync_hz = Hz;
    g_next_frame_us = Hz > 0 ? (time_us_64() + (uint64_t)(1000000 / Hz)) : 0;
    return 1;
}

int WaitSyncTimer(void) {
    if (g_sync_hz <= 0) return 0;
    uint64_t period = (uint64_t)(1000000 / g_sync_hz);
    uint64_t now = time_us_64();
    if (now < g_next_frame_us) {
        /* Ahead of schedule: spin until deadline. */
        while (time_us_64() < g_next_frame_us) tight_loop_contents();
        g_next_frame_us += period;
    } else {
        /* Behind schedule: skip waiting, but rebase the deadline so
         * a single long frame doesn't cause "catch-up sprinting". */
        if (now - g_next_frame_us > 2 * period)
            g_next_frame_us = now + period;
        else
            g_next_frame_us += period;
    }
    return 0;
}

int SyncTimerReady(void) { return time_us_64() >= g_next_frame_us; }

void SetEffects(unsigned int effects) { UseEffects = effects; }

/* ==================================================================
 * Audio backend (EMULib Sound.c hooks) on frank-sdk audio.
 *
 * fMSX mixes mono at UseSound = 22050 Hz; frank-sdk plays 16-bit stereo
 * at 44100 Hz (HDMI sound runs at 44.1 kHz only), so every sample goes
 * out twice, the second one halfway to the next sample.
 * ================================================================== */
#define AUDIO_OUT_RATE  44100
#ifdef FRANK_AUDIO_RING
#define FRANK_MSX_AUDIO_RING FRANK_AUDIO_RING
#else
#define FRANK_MSX_AUDIO_RING 2048   /* frank-sdk's default */
#endif
static unsigned audio_rate_hz = 0;
static int16_t  audio_last;
static uint32_t audio_written, audio_dropped, audio_peak;

unsigned int InitAudio(unsigned int Rate, unsigned int Latency) {
    (void)Latency;
    audio_rate_hz = Rate ? Rate : 22050;
    return audio_rate_hz;
}

void TrashAudio(void) { audio_rate_hz = 0; }

unsigned int GetFreeAudio(void)  { return frank_audio_free() / 2; }
unsigned int GetTotalAudio(void) { return FRANK_MSX_AUDIO_RING / 2; }

unsigned int WriteAudio(sample *Data, unsigned int Length) {
    if (!Data || !Length) return 0;
    const bool mute = g_settings.audio_mode == MSX_AUDIO_DISABLED;
    uint32_t frames[128];
    unsigned done = 0;
    while (done < Length) {
        unsigned n = Length - done;
        if (n > 64) n = 64;
        for (unsigned i = 0; i < n; i++) {
            const int16_t s = mute ? 0 : Data[done + i];
            const uint32_t a = (uint32_t)(s < 0 ? -s : s);
            if (a > audio_peak) audio_peak = a;
            const int16_t mid = (int16_t)(((int)audio_last + s) >> 1);
            audio_last = s;
            frames[2 * i]     = (uint32_t)(uint16_t)mid << 16 | (uint16_t)mid;
            frames[2 * i + 1] = (uint32_t)(uint16_t)s << 16 | (uint16_t)s;
        }
        unsigned put = frank_audio_write(frames, 2 * n);
        done += put / 2;
        audio_written += put;
        if (put < 2 * n) break;   /* full: drop the rest, as the old ring did */
    }
    audio_dropped += Length - done;
    return done;
}

/* "~C msx-audio~": what reached the output */
void platform_audio_report(void) {
    printf("msx: audio %s, written=%lu frames dropped=%lu samples consumed=%lu free=%u peak=%lu\n",
           frank_audio_name(), (unsigned long)audio_written, (unsigned long)audio_dropped,
           (unsigned long)frank_audio_consumed(), frank_audio_free(), (unsigned long)audio_peak);
    audio_peak = 0;
}

int PauseAudio(int Switch) { (void)Switch; return 0; }

/* ==================================================================
 * Keyboard input: HID usage codes (frank-sdk: USB and PS/2 alike) →
 * MSX key matrix
 *
 * We map them directly to MSX KBD_* constants (defined in MSX.h) using
 * the KBD_SET/RES helpers, bypassing the X11-flavoured HandleKeys() path
 * from Unix.c. The PSC_* names are the keys' HID usage codes.
 * ================================================================== */

enum {
    PSC_A=0x04, PSC_B=0x05, PSC_C=0x06, PSC_D=0x07, PSC_E=0x08, PSC_F=0x09,
    PSC_G=0x0A, PSC_H=0x0B, PSC_I=0x0C, PSC_J=0x0D, PSC_K=0x0E, PSC_L=0x0F,
    PSC_M=0x10, PSC_N=0x11, PSC_O=0x12, PSC_P=0x13, PSC_Q=0x14, PSC_R=0x15,
    PSC_S=0x16, PSC_T=0x17, PSC_U=0x18, PSC_V=0x19, PSC_W=0x1A, PSC_X=0x1B,
    PSC_Y=0x1C, PSC_Z=0x1D,
    PSC_1=0x1E, PSC_2=0x1F, PSC_3=0x20, PSC_4=0x21, PSC_5=0x22, PSC_6=0x23,
    PSC_7=0x24, PSC_8=0x25, PSC_9=0x26, PSC_0=0x27,
    PSC_Return=0x28, PSC_Escape=0x29, PSC_BackSpace=0x2A, PSC_Tab=0x2B,
    PSC_Space=0x2C, PSC_Minus=0x2D, PSC_Equals=0x2E, PSC_LBr=0x2F,
    PSC_RBr=0x30, PSC_BkSlash=0x31, PSC_Semi=0x33, PSC_Quote=0x34,
    PSC_Tilde=0x35, PSC_Comma=0x36, PSC_Period=0x37, PSC_Slash=0x38,
    PSC_CapsLk=0x39,
    PSC_F1=0x3A, PSC_F2=0x3B, PSC_F3=0x3C, PSC_F4=0x3D, PSC_F5=0x3E,
    PSC_F6=0x3F, PSC_F7=0x40, PSC_F8=0x41, PSC_F9=0x42, PSC_F10=0x43,
    PSC_F11=0x44, PSC_F12=0x45,
    PSC_Insert=0x49, PSC_Home=0x4A, PSC_PgUp=0x4B, PSC_Delete=0x4C,
    PSC_End=0x4D, PSC_PgDn=0x4E, PSC_RightA=0x4F, PSC_LeftA=0x50,
    PSC_DownA=0x51, PSC_UpA=0x52, PSC_KpEnter=0x58,
    PSC_LCtrl=0xE0, PSC_LShift=0xE1, PSC_LAlt=0xE2,
    PSC_RCtrl=0xE4, PSC_RShift=0xE5, PSC_RAlt=0xE6,
};

/* Press/Release macros on XKeyState (Unix.c style) */
#define XKBD_SET(K) XKeyState[Keys[K][0]] &= ~Keys[K][1]
#define XKBD_RES(K) XKeyState[Keys[K][0]] |=  Keys[K][1]

/* Direct matrix press/release for (row,mask) — used by the PS/2 → MSX
 * layout remapper below, which needs to target cells that fMSX's
 * Keys[] table misplaces for the Japanese MSX keyboard. */
#define XMATRIX_SET(R,M) XKeyState[(R)] &= ~(M)
#define XMATRIX_RES(R,M) XKeyState[(R)] |=  (M)
#define SHIFT_ROW  6
#define SHIFT_MASK 0x01

/* ---- PS/2 → MSX layout remap (Japanese MSX keyboard) --------------
 *
 * The MSX key matrix is *physically* identical across regions — 11
 * rows × 8 bits of "is key N pressed?" — but the BIOS in each region
 * decodes those cells into different characters. fMSX's Keys[] table
 * is tuned for a European MSX (where Shift+`;` on the host produces
 * `:` on the MSX), but our default BIOS is MSX2P.ROM, which is the
 * Japanese layout: Shift+`;` on MSX = `+`, not `:`.
 *
 * To make host typing produce the characters the user expects, we
 * intercept the shifted form of a small set of punctuation keys and
 * directly poke the correct cell. The override forces the Shift
 * matrix bit (row 6 bit 0) into the state required for the target
 * character, independent of whether the user's physically holding
 * Shift, and snaps it back on key release.
 *
 * Matrix reference (Japanese MSX — MSX2P.ROM region):
 *   row 0 .0-.7  = 0 1 2 3 4 5 6 7
 *   row 1 .0-.7  = 8 9 - ^ \ @ [ ;
 *   row 2 .0-.7  = : ] , . / _ A B
 */

/* Target cell for a remapped key. `force_shift`:
 *   1 -> press MSX Shift for the duration of this key
 *   0 -> release MSX Shift for the duration of this key
 *   -1 -> don't touch Shift (rare — for keys whose cell matches
 *         whatever Shift the host is sending).
 */
typedef struct {
    uint8_t  sc;            /* key (PSC_*: HID usage) */
    uint8_t  want_shift;    /* 1 = fires only when Shift is held, 0 = only unshifted */
    uint8_t  msx_row;
    uint8_t  msx_mask;
    int8_t   force_shift;   /* -1 / 0 / 1 */
} ps2_jp_remap_t;

/* Japanese MSX matrix (MSX2P.ROM region). Unshifted / shifted per cell:
 *
 *   row.bit  unshifted  shifted
 *   0.0      0
 *   0.1      1          !
 *   0.2      2          "
 *   0.3      3          #
 *   0.4      4          $
 *   0.5      5          %
 *   0.6      6          &
 *   0.7      7          '
 *   1.0      8          (
 *   1.1      9          )
 *   1.2      -          =
 *   1.3      ^          ~
 *   1.4      \          |
 *   1.5      @          `
 *   1.6      [          {
 *   1.7      ;          +
 *   2.0      :          *
 *   2.1      ]          }
 *   2.2      ,          <
 *   2.3      .          >
 *   2.4      /          ?
 *   2.5      _          (blank)
 *
 * For each (key, host Shift state) pair in the override
 * table below we specify the MSX matrix cell and what the MSX-side
 * Shift must be. Host Shift state is swallowed by this code path —
 * only force_shift drives the MSX Shift bit.
 *
 * Columns:  key, host_shift, msx_row, msx_mask, force_shift
 */
static const ps2_jp_remap_t PS2_JP_REMAP[] = {
    /* Shift+digit on a US PS/2 keyboard -> ASCII (!,@,#,$,%,^,&,*,(,))
     * but those characters land on different cells on a Japanese MSX. */
    { PSC_1,       1, 0, 0x02, 1 },   /* Shift+1 -> '!' */
    { PSC_2,       1, 0, 0x04, 1 },   /* Shift+2 -> '"' (quote)         */
    { PSC_3,       1, 0, 0x08, 1 },   /* Shift+3 -> '#' */
    { PSC_4,       1, 0, 0x10, 1 },   /* Shift+4 -> '$' */
    { PSC_5,       1, 0, 0x20, 1 },   /* Shift+5 -> '%' */
    { PSC_6,       1, 1, 0x08, 0 },   /* Shift+6 -> '^' (MSX '^'/'~' key, unshifted) */
    { PSC_7,       1, 0, 0x40, 1 },   /* Shift+7 -> '&' */
    { PSC_8,       1, 2, 0x01, 1 },   /* Shift+8 -> '*'  (MSX :/* cell)   */
    { PSC_9,       1, 1, 0x01, 1 },   /* Shift+9 -> '(' (MSX Shift+8) */
    { PSC_0,       1, 1, 0x02, 1 },   /* Shift+0 -> ')' (MSX Shift+9) */
    /* Semicolon key: unshifted ';' lives at the same cell fMSX's
     * Keys[] uses (so unshifted path is a no-op but we keep it here
     * to make sure host Shift state doesn't bleed in). Shift+';' must
     * hit the ':' cell (row 2 bit 0, unshifted on MSX). */
    { PSC_Semi,    0, 1, 0x80, 0 },   /* ';' */
    { PSC_Semi,    1, 2, 0x01, 0 },   /* Shift+';' -> ':' */
    /* Apostrophe key: host `'` -> MSX `'` = Shift+7 cell, host `"` ->
     * MSX `"` = Shift+2 cell. Both force Shift on the MSX side. */
    { PSC_Quote,   0, 0, 0x80, 1 },   /* '\'' (apostrophe) */
    { PSC_Quote,   1, 0, 0x04, 1 },   /* Shift+'\'' -> '"' */
    /* Minus/equals: host `-` -> MSX `-`, host `=` -> MSX Shift+`-`
     * (row 1 bit 2), host Shift+`-` -> `_` (row 2 bit 5), host
     * Shift+`=` -> `+` (MSX Shift+`;` = row 1 bit 7 + Shift). */
    { PSC_Minus,   0, 1, 0x04, 0 },   /* '-' */
    { PSC_Minus,   1, 2, 0x20, 0 },   /* Shift+'-' -> '_' */
    { PSC_Equals,  0, 1, 0x04, 1 },   /* '=' */
    { PSC_Equals,  1, 1, 0x80, 1 },   /* Shift+'=' -> '+' (MSX Shift+';') */
    /* Brackets. Host `[` -> MSX `[` (row 1 bit 6), host `]` -> MSX `]`
     * (row 2 bit 1). Shifted forms `{` `}` are Shift+same cell. */
    { PSC_LBr,     0, 1, 0x40, 0 },
    { PSC_LBr,     1, 1, 0x40, 1 },
    { PSC_RBr,     0, 2, 0x02, 0 },
    { PSC_RBr,     1, 2, 0x02, 1 },
    /* Backslash / pipe — MSX ¥/| key at row 1 bit 4. */
    { PSC_BkSlash, 0, 1, 0x10, 0 },
    { PSC_BkSlash, 1, 1, 0x10, 1 },
    /* Comma / period / slash and their shifted forms. */
    { PSC_Comma,   0, 2, 0x04, 0 },
    { PSC_Comma,   1, 2, 0x04, 1 },   /* Shift+',' -> '<' */
    { PSC_Period,  0, 2, 0x08, 0 },
    { PSC_Period,  1, 2, 0x08, 1 },   /* Shift+'.' -> '>' */
    { PSC_Slash,   0, 2, 0x10, 0 },
    { PSC_Slash,   1, 2, 0x10, 1 },   /* Shift+'/' -> '?' */
    /* Tilde/backtick key (top-left of PS/2 keyboard). MSX has no
     * dedicated cell for backtick — it's Shift+`@`; `~` is Shift+`^`. */
    { PSC_Tilde,   0, 1, 0x20, 1 },   /* '`' -> Shift+'@' */
    { PSC_Tilde,   1, 1, 0x08, 1 },   /* Shift+'`' -> '~' -> Shift+'^' */
};
#define PS2_JP_REMAP_COUNT ((int)(sizeof(PS2_JP_REMAP) / sizeof(PS2_JP_REMAP[0])))

/* Track which remap entry is currently "held" for each key
 * so the release event targets the same matrix cell the press fired.
 * Lookup is keyed by HID usage — there are ≤256 of them and only a
 * handful in use, so a flat array is fine. Stores index+1 (0 = none). */
static uint8_t s_jp_remap_held[256];

/* Find the remap row that matches key + current shift state.
 * Returns index or -1. */
static int find_jp_remap(uint8_t sc, bool shift) {
    for (int i = 0; i < PS2_JP_REMAP_COUNT; ++i) {
        if (PS2_JP_REMAP[i].sc == sc &&
            PS2_JP_REMAP[i].want_shift == (shift ? 1 : 0))
            return i;
    }
    return -1;
}

/* Map a key (HID usage) → KBD_* constant (returns 0 if no mapping). */
static unsigned char sc_to_msx(unsigned char sc) {
    switch (sc) {
        case PSC_Escape:    return KBD_ESCAPE;
        case PSC_Return:
        case PSC_KpEnter:   return KBD_ENTER;
        case PSC_BackSpace: return KBD_BS;
        case PSC_Tab:       return KBD_TAB;
        case PSC_LShift:
        case PSC_RShift:    return KBD_SHIFT;
        case PSC_LCtrl:
        case PSC_RCtrl:     return KBD_CONTROL;
        case PSC_LAlt:
        case PSC_RAlt:      return KBD_GRAPH;
        case PSC_CapsLk:    return KBD_CAPSLOCK;
        case PSC_UpA:       return KBD_UP;
        case PSC_DownA:     return KBD_DOWN;
        case PSC_LeftA:     return KBD_LEFT;
        case PSC_RightA:    return KBD_RIGHT;
        case PSC_Home:      return KBD_HOME;
        case PSC_End:       return KBD_SELECT;
        case PSC_PgUp:      return KBD_STOP;
        case PSC_PgDn:      return KBD_COUNTRY;
        case PSC_Insert:    return KBD_INSERT;
        case PSC_Delete:    return KBD_DELETE;
        case PSC_F1:        return KBD_F1;
        case PSC_F2:        return KBD_F2;
        case PSC_F3:        return KBD_F3;
        case PSC_F4:        return KBD_F4;
        case PSC_F5:        return KBD_F5;
        case PSC_Space:     return ' ';
        case PSC_0:         return '0';
        case PSC_1:         return '1';
        case PSC_2:         return '2';
        case PSC_3:         return '3';
        case PSC_4:         return '4';
        case PSC_5:         return '5';
        case PSC_6:         return '6';
        case PSC_7:         return '7';
        case PSC_8:         return '8';
        case PSC_9:         return '9';
        case PSC_A:         return 'a';
        case PSC_B:         return 'b';
        case PSC_C:         return 'c';
        case PSC_D:         return 'd';
        case PSC_E:         return 'e';
        case PSC_F:         return 'f';
        case PSC_G:         return 'g';
        case PSC_H:         return 'h';
        case PSC_I:         return 'i';
        case PSC_J:         return 'j';
        case PSC_K:         return 'k';
        case PSC_L:         return 'l';
        case PSC_M:         return 'm';
        case PSC_N:         return 'n';
        case PSC_O:         return 'o';
        case PSC_P:         return 'p';
        case PSC_Q:         return 'q';
        case PSC_R:         return 'r';
        case PSC_S:         return 's';
        case PSC_T:         return 't';
        case PSC_U:         return 'u';
        case PSC_V:         return 'v';
        case PSC_W:         return 'w';
        case PSC_X:         return 'x';
        case PSC_Y:         return 'y';
        case PSC_Z:         return 'z';
        case PSC_Minus:     return '-';
        case PSC_Equals:    return '=';
        case PSC_LBr:       return '[';
        case PSC_RBr:       return ']';
        case PSC_Semi:      return ';';
        case PSC_Quote:     return '\'';
        case PSC_Tilde:     return '`';
        case PSC_BkSlash:   return '\\';
        case PSC_Comma:     return ',';
        case PSC_Period:    return '.';
        case PSC_Slash:     return '/';
        default:            return 0;
    }
}

/* Keys → XK_* keysyms for the UI layer. Returns 0 for keys we
 * don't forward. */
static unsigned int sc_to_xk(unsigned char sc) {
    switch (sc) {
        case PSC_Escape: return 0xFF1B;  /* Escape */
        case PSC_Return:
        case PSC_KpEnter: return 0xFF0D; /* Return */
        case PSC_UpA:    return 0xFF52;  /* Up */
        case PSC_DownA:  return 0xFF54;  /* Down */
        case PSC_LeftA:  return 0xFF51;  /* Left */
        case PSC_RightA: return 0xFF53;  /* Right */
        case PSC_PgUp:   return 0xFF55;
        case PSC_PgDn:   return 0xFF56;
        case PSC_F11:    return 0xFFC8;
        case PSC_F12:    return 0xFFC9;
        case PSC_Tab:    return 0xFF09;  /* Tab — save/load toggle on F5 page */
        case PSC_Delete: return 0xFFFF;  /* Delete — erase save-state slot */
        default:         return 0;
    }
}

/* Track Ctrl+Alt state across poll_inputs() calls so we can recognise
 * Ctrl+Alt+Del as a host-level "reset the MSX" chord. */
static bool s_ctrl_down  = false;
static unsigned int s_menu_held;       /* the menu key being repeated */
static uint32_t     s_menu_repeat_at;
static bool s_alt_down   = false;
static bool s_shift_down = false;   /* Host Shift — used by remapper */

/* The 640x480 menus (msx_menu.c): while they are shown every key goes to
 * their queue; asked for, they open in Joystick(). */
static bool s_ui_mode;
static struct { uint8_t hid; bool down; } s_ui_q[32];
static uint8_t s_ui_w, s_ui_r;
static uint8_t s_menu_wanted;          /* 1: the menu, 2: the files */

static void open_menu(bool files) {
    if (msx_menu_available()) s_menu_wanted = files ? 2 : 1;
    else if (files) msx_ui_toggle();   /* no PSRAM: the SCREEN 0 menus */
    else msx_ui_toggle_settings();
}

/* Dispatch a single key event (press/release): USB and PS/2 alike. */
static void handle_key_event(int pressed, unsigned char sc) {
    /* Track modifier keys before anything else. */
    if (sc == PSC_LCtrl  || sc == PSC_RCtrl)  s_ctrl_down  = pressed;
    if (sc == PSC_LAlt   || sc == PSC_RAlt)   s_alt_down   = pressed;
    if (sc == PSC_LShift || sc == PSC_RShift) s_shift_down = pressed;

    if (s_ui_mode) {
        if ((uint8_t)(s_ui_w - s_ui_r) < 32) {
            s_ui_q[s_ui_w % 32].hid = sc;
            s_ui_q[s_ui_w++ % 32].down = pressed;
        }
        return;
    }

    /* Ctrl+Alt+Del -> MSX hard reset. Route through the settings
     * layer so any dirty disks / SRAM get flushed before reset. */
    if (sc == PSC_Delete && pressed && s_ctrl_down && s_alt_down) {
        printf("host: Ctrl+Alt+Del -> ResetMSX\n");
        msx_settings_request_reset_current();
        s_ctrl_down = s_alt_down = false;
        memset((void *)XKeyState, 0xFF, sizeof(XKeyState));
        memset((void *)KeyState,  0xFF, sizeof(KeyState));
        /* a Shift held through the reset stays down: as on an MSX, the
         * disk ROM then stays off (tape games that load without CAS:) */
        if (s_shift_down) XMATRIX_SET(SHIFT_ROW, SHIFT_MASK);
        return;
    }

    /* F11: the files; F12: the menu (without PSRAM: the settings) */
    if (sc == PSC_F11 || sc == PSC_F12) {
        if (pressed) open_menu(sc == PSC_F11);
        return;
    }

    /* While a menu is open, key-down events go to it and the MSX
     * matrix is left alone. The arrows and page keys repeat while held
     * (menu_loop): a PS/2 keyboard's own repeats are ignored, so both
     * kinds of keyboard repeat alike. */
    if (msx_ui_is_visible()) {
        unsigned int xk = sc_to_xk(sc);
        if (pressed) {
            if (!xk || xk == s_menu_held) return;
            msx_ui_handle_key(xk);
            bool nav = xk == 0xFF52 || xk == 0xFF54 || xk == 0xFF51 ||
                       xk == 0xFF53 || xk == 0xFF55 || xk == 0xFF56;
            s_menu_held = nav ? xk : 0;
            s_menu_repeat_at = time_us_32() + 400000u;
        } else if (xk == s_menu_held) {
            s_menu_held = 0;
        }
        return;
    }

    /* JP-layout override. Press: select the row matching current host
     * Shift, fire its cell + force-set MSX Shift. Release: use the
     * row that was remembered at press time so asymmetric shift
     * timing (user releases Shift before the key) still releases the
     * same cell. */
    if (pressed) {
        int idx = find_jp_remap(sc, s_shift_down);
        if (idx >= 0) {
            const ps2_jp_remap_t *r = &PS2_JP_REMAP[idx];
            /* MSX Shift state: force per entry. Release first so a
             * transition 1->0 clears the bit before we fire the cell. */
            if (r->force_shift == 0)      XMATRIX_RES(SHIFT_ROW, SHIFT_MASK);
            else if (r->force_shift == 1) XMATRIX_SET(SHIFT_ROW, SHIFT_MASK);
            XMATRIX_SET(r->msx_row, r->msx_mask);
            s_jp_remap_held[sc] = (uint8_t)(idx + 1);
            return;
        }
    } else {
        uint8_t held = s_jp_remap_held[sc];
        if (held) {
            const ps2_jp_remap_t *r = &PS2_JP_REMAP[held - 1];
            XMATRIX_RES(r->msx_row, r->msx_mask);
            /* Restore MSX Shift to match host Shift state so the next
             * unshifted key doesn't bleed the forced state. */
            if (s_shift_down) XMATRIX_SET(SHIFT_ROW, SHIFT_MASK);
            else              XMATRIX_RES(SHIFT_ROW, SHIFT_MASK);
            s_jp_remap_held[sc] = 0;
            return;
        }
    }

    unsigned char k = sc_to_msx(sc);
    if (!k) return;
    if (pressed) XKBD_SET(k);
    else         XKBD_RES(k);
}

/* frank-sdk pad bits → EMULib BTN_* */
static unsigned int pad_to_btn(uint32_t p) {
    unsigned int m = 0;
    if (p & FRANK_PAD_UP)     m |= BTN_UP;
    if (p & FRANK_PAD_DOWN)   m |= BTN_DOWN;
    if (p & FRANK_PAD_LEFT)   m |= BTN_LEFT;
    if (p & FRANK_PAD_RIGHT)  m |= BTN_RIGHT;
    if (p & FRANK_PAD_SOUTH)  m |= BTN_FIREA;
    if (p & FRANK_PAD_EAST)   m |= BTN_FIREB;
    if (p & FRANK_PAD_SELECT) m |= BTN_SELECT;
    if (p & FRANK_PAD_START)  m |= BTN_START;
    return m;
}

/* The menus from a gamepad: Select+Start or Home opens the menu. Without
 * PSRAM Select+Start opens and closes the file manager; in it the D-pad is
 * the arrows, A (south) Enter, B (east) Escape. The MSX does not see the
 * pad meanwhile. */
static uint32_t s_pad_last;

static void pad_menu(uint32_t pad) {
    const uint32_t pressed = pad & ~s_pad_last;
    s_pad_last = pad;
    const uint32_t combo = FRANK_PAD_SELECT | FRANK_PAD_START;
    if (msx_menu_available()) {
        if (((pad & combo) == combo && (pressed & combo)) || (pressed & FRANK_PAD_HOME)) open_menu(false);
        return;
    }
    if ((pad & combo) == combo && (pressed & combo)) {
        msx_ui_toggle();
        return;
    }
    if (!msx_ui_is_visible()) return;
    static const struct { uint32_t bit; unsigned int xk; } map[] = {
        { FRANK_PAD_UP, 0xFF52 }, { FRANK_PAD_DOWN, 0xFF54 },
        { FRANK_PAD_LEFT, 0xFF51 }, { FRANK_PAD_RIGHT, 0xFF53 },
        { FRANK_PAD_SOUTH, 0xFF0D }, { FRANK_PAD_EAST, 0xFF1B },
    };
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (pressed & map[i].bit) msx_ui_handle_key(map[i].xk);
}

/* The mouse as fMSX reads it: absolute X and Y bytes, buttons 16 and 17 */
static uint8_t s_mouse_x, s_mouse_y, s_mouse_buttons;

static int clamp_delta(int d) { return d < -127 ? -127 : d > 127 ? 127 : d; }

static uint8_t s_tap_hid, s_tap_frames;

static void poll_inputs(void) {
    /* a tapped key (platform_key_tap) let go after three frames */
    if (s_tap_frames && !--s_tap_frames) handle_key_event(false, s_tap_hid);
    frank_input_poll();
    msx_settings_dvi_check();   /* DEL at power-on: the sound off HDMI */
    frank_key_t ev;
    while (frank_input_key(&ev))
        handle_key_event(ev.down, ev.key);

    /* Pad 0 (the first USB or NES pad) is MSX port A, pad 1 port B. */
    const uint32_t pad = frank_input_pad(0) | frank_input_pad(1);
    g_joy_mask[0] = pad_to_btn(frank_input_pad(0));
    g_joy_mask[1] = pad_to_btn(frank_input_pad(1));
    pad_menu(pad);

    int dx, dy, wheel;
    uint8_t buttons;
    if (frank_input_mouse(&dx, &dy, &wheel, &buttons)) {
        /* MSX.c takes old - new: a positive offset is left or up, as an
         * MSX mouse sends it (frank-sdk: +x right, +y down) */
        s_mouse_x = (uint8_t)(s_mouse_x + clamp_delta(dx));
        s_mouse_y = (uint8_t)(s_mouse_y + clamp_delta(dy));
        s_mouse_buttons = buttons & 0x03;
    }
}

void platform_key(uint8_t hid, bool down) { handle_key_event(down, hid); }

/* After a reset: SHIFT held down for the disk ROM's start-up check, so it
 * stays off and BASIC's default device is the tape, as when an MSX with a
 * disk drive is switched on with SHIFT held */
static int s_boot_shift_frames;

void platform_boot_without_disk(void) { s_boot_shift_frames = 100; }

/* A tap: held for three MSX frames (the BIOS scans the keyboard once a
 * frame), then let go by poll_inputs() */
void platform_key_tap(uint8_t hid) {
    if (s_tap_frames) handle_key_event(false, s_tap_hid);
    handle_key_event(true, hid);
    s_tap_hid = hid;
    s_tap_frames = 3;
}

/* ---- the 640x480 menus' keys (ui_hal_pico.c) ---- */

void platform_ui_poll(void) {
    if (s_tap_frames && !--s_tap_frames) handle_key_event(false, s_tap_hid);
    frank_input_poll();
    frank_key_t ev;
    while (frank_input_key(&ev)) handle_key_event(ev.down, ev.key);
    int dx, dy, wheel;
    uint8_t buttons;
    (void)frank_input_mouse(&dx, &dy, &wheel, &buttons);   /* moved over a menu: not the MSX's */
}

bool platform_ui_key(uint8_t *hid, bool *down) {
    if (s_ui_r == s_ui_w) return false;
    *hid = s_ui_q[s_ui_r % 32].hid;
    *down = s_ui_q[s_ui_r++ % 32].down;
    return true;
}

/* On either side nothing is held: a key's release may go to the other */
void platform_set_ui_mode(bool on) {
    s_ui_mode = on;
    s_ui_r = s_ui_w = 0;
    s_tap_frames = 0;
    s_menu_wanted = 0;
    memset((void *)XKeyState, 0xFF, sizeof XKeyState);
    memset((void *)KeyState, 0xFF, sizeof KeyState);
    memset(s_jp_remap_held, 0, sizeof s_jp_remap_held);
    s_pad_last = 0xFFFFFFFFu;   /* the buttons held now are not presses */
}

unsigned int GetJoystick(void) {
    poll_inputs();
    /* Legacy single-port API — return the union of both ports so
     * callers that don't care about port split still behave. */
    return g_joy_mask[0] | g_joy_mask[1];
}

unsigned int GetMouse(void)  { return 0; }
unsigned int GetKey(void)    { return 0; }
unsigned int WaitKey(void)   { return 0; }
unsigned int WaitKeyOrMouse(void) { return 0; }

void SetKeyHandler(void (*handler)(unsigned int)) { (void)handler; }

/* ==================================================================
 * Joystick()/Keyboard()/Mouse() — the MSX core's entry points
 * ================================================================== */

/* ---- frame timing ("~C msx-perf~") ----------------------------------
 * busy: the time from the end of one frame's wait to the start of the
 * next one's, i.e. emulating one MSX frame. A frame is slow when that is
 * longer than the frame (20 ms PAL, 16.7 ms NTSC). */
static uint32_t perf_t0, perf_frames, perf_drawn, perf_slow, perf_max_us;
static uint64_t perf_busy_us;
static uint32_t frame_end_us;

void platform_frame_drawn(void) { perf_drawn++; }

void platform_perf_reset(void) {
    perf_t0 = time_us_32();
    perf_frames = perf_drawn = perf_slow = perf_max_us = 0;
    perf_busy_us = 0;
}

void platform_perf_report(void) {
    uint32_t elapsed = time_us_32() - perf_t0;
    printf("msx: frames=%lu drawn=%lu elapsed_ms=%lu fps_x100=%lu busy_avg_us=%lu "
           "busy_max_us=%lu slow=%lu video_frames=%lu clk=%lu MHz\n",
           (unsigned long)perf_frames, (unsigned long)perf_drawn,
           (unsigned long)(elapsed / 1000),
           (unsigned long)(elapsed ? (uint64_t)perf_frames * 100000000u / elapsed : 0),
           (unsigned long)(perf_frames ? perf_busy_us / perf_frames : 0),
           (unsigned long)perf_max_us, (unsigned long)perf_slow,
           (unsigned long)msx_video_frames(),
           (unsigned long)(clock_get_hz(clk_sys) / 1000000));
}

/* The frame's pace: the sound output's clock. The MSX may start a frame
 * once the ring has room for the frame's sound (882 frames for a 50 Hz
 * frame, 735 at 60) and a margin, so it runs exactly as fast as the
 * output plays and the ring neither runs dry nor overflows (paced by the
 * CPU timer instead, the two clocks drift and fMSX had to leave out
 * samples that did not fit). No
 * room within 50 ms: the output has stopped, the timer paces. */
extern int VPeriod, HPeriod;   /* MSX.c: CPU cycles a frame, a line */

static void wait_frame(uint32_t frame_cycles) {
    /* a frame's sound and a quarter of the ring more: 20-35 ms behind */
    const unsigned need = (unsigned)((uint64_t)AUDIO_OUT_RATE * frame_cycles / CPU_CLOCK)
                          + FRANK_MSX_AUDIO_RING / 4;
    const int hz = (int)((CPU_CLOCK + frame_cycles / 2) / frame_cycles);
    const uint32_t t0 = time_us_32();
    while (frank_audio_free() < need) {
        if (time_us_32() - t0 > 50000u) {
            WaitSyncTimer();
            return;
        }
        tight_loop_contents();
    }
    /* keep the timer's deadline current for the fallback */
    SetSyncTimer(hz);
}

/* A menu is open: the MSX stands still while it is drawn and driven
 * here, a frame at a time, until it closes. */
static bool s_skip_present;

static void after_menu(void) {
    /* fMSX goes on in a new back buffer; the frame it is in the middle
     * of is not shown (its top half was never drawn) */
    NormScreen.Data = (pixel *)msx_video_back();
    XBuf = NormScreen.Data;
    s_skip_present = true;
    /* no catching up on the time the menu was open */
    if (g_sync_hz > 0) SetSyncTimer(g_sync_hz);
    frame_end_us = 0;
}

static void menu_loop(void) {
    while (msx_ui_is_visible()) {
        uint8_t border = msx_ui_render(msx_video_back());
        msx_video_present(border);
        frank_watchdog_feed();
        frank_crumb_tick();
        frank_console_poll(NULL, NULL);
        msx_video_wait_shown();
        poll_inputs();
        if (s_menu_held && msx_ui_is_visible() &&
            (int32_t)(time_us_32() - s_menu_repeat_at) >= 0) {
            msx_ui_handle_key(s_menu_held);
            s_menu_repeat_at = time_us_32() + 60000u;
        }
    }
    s_menu_held = 0;
    after_menu();
}

unsigned int Joystick(void) {
    /* Once per MSX frame: the watchdog, the console, the stall watcher */
    uint32_t now = time_us_32();
    uint32_t busy = now - frame_end_us;
    if (frame_end_us && busy < 1000000u) {
        perf_frames++;
        perf_busy_us += busy;
        if (busy > perf_max_us) perf_max_us = busy;
        if (g_sync_hz > 0 && busy > 1000000u / (uint32_t)g_sync_hz) perf_slow++;
    }
    frank_watchdog_feed();
    frank_crumb_tick();
    frank_console_poll(NULL, NULL);
    frank_prof_dump_if_done();

    /* Drive the host poll + update g_joy_mask[]. */
    (void)GetJoystick();
    if (s_menu_wanted) {
        msx_menu_run(s_menu_wanted == 2);
        s_menu_wanted = 0;
        g_joy_mask[0] = g_joy_mask[1] = 0;
        after_menu();
    }
    if (msx_ui_is_visible()) menu_loop();

    /* Copy the accumulated key state into the MSX matrix. */
    memcpy((void *)KeyState, (const void *)XKeyState, sizeof(KeyState));
    if (s_boot_shift_frames) {
        s_boot_shift_frames--;
        KeyState[SHIFT_ROW] &= ~SHIFT_MASK;
    }

    /* Pace every MSX frame (not just drawn frames). LoopZ80 calls
     * Joystick() once per MSX frame at scanline 192, so spinning to
     * the deadline here locks virtual-MSX time to wall-clock time.
     * PutImage()'s WaitSyncTimer runs at UPeriod/100 × SyncFreq
     * (45 Hz at UPeriod=75) which is too loose to stop a fast Z80
     * from racing ahead between drawn frames.
     *
     * Target rate adapts to PAL/NTSC — VDP[9] bit 1 is set when PAL
     * video is selected. If it drifted from the initial SetSyncTimer
     * value (e.g. BIOS re-programmed VDP[9] mid-boot), refresh the
     * pacer target to match. */
    if (SyncFreq > 0 && !FastForward) {
        /* The frame's length in CPU time: its 262 or 313 lines (the VDP's
         * 60/50 Hz bit), or the PAL machine's 313 when its BIOS set the
         * VDP to 60 Hz (LoopZ80 waits out the rest in the last line) */
        const uint32_t lines = (VDP[9] & 0x02) ? 313 : 262;
        uint32_t cycles = lines * (uint32_t)HPeriod;
        if ((uint32_t)VPeriod > cycles) cycles = (uint32_t)VPeriod;
        int want = (int)((CPU_CLOCK + cycles / 2) / cycles);
        if (g_sync_hz != want) SetSyncTimer(want);
        wait_frame(cycles);
    }
    frame_end_us = time_us_32();

    /* fMSX encodes both joysticks in a single 16-bit word:
     *   bits 0..5  -> MSX port A (U,D,L,R,FA,FB)
     *   bits 8..13 -> MSX port B
     * See MSX.c:1215, where Port1 reads `JoyState & 0x3F` and Port2
     * reads `(JoyState >> 8) & 0x3F`. */
    unsigned int out = 0;
    for (int port = 0; port < 2; ++port) {
        unsigned int J = g_joy_mask[port];
        unsigned int I = 0;
        if (J & BTN_LEFT)  I |= JST_LEFT;
        if (J & BTN_RIGHT) I |= JST_RIGHT;
        if (J & BTN_UP)    I |= JST_UP;
        if (J & BTN_DOWN)  I |= JST_DOWN;
        if (J & BTN_FIREA) I |= JST_FIREA;
        if (J & BTN_FIREB) I |= JST_FIREB;
        out |= (I & 0x3F) << (port * 8);
    }
    return out;
}

void Keyboard(void) { /* handled inline by Joystick()/poll_inputs() */ }

unsigned int Mouse(byte N) {
    /* The mouse (USB or PS/2) is on port 0 only. Port 1 stays idle —
     * MSX.c reads Mouse(0) / Mouse(1) once per frame and copes with
     * either returning zero. */
    if (N != 0) return 0;
    unsigned int v = s_mouse_x | (unsigned int)s_mouse_y << 8;
    /* MSX.c takes the buttons as (MouState>>12)&0x30: bits 16 and 17 */
    if (s_mouse_buttons & 0x01) v |= 1u << 16;
    if (s_mouse_buttons & 0x02) v |= 1u << 17;
    return v;
}

/* ==================================================================
 * PlayAllSound()
 *
 * Called by the MSX core each scan period with a duration in
 * microseconds. We forward to RenderAndPlayAudio so the Sound.c path
 * handles mixing; WriteAudio() above is a silent sink for now.
 * ================================================================== */
void PlayAllSound(int uSec) {
    /* Request exactly `uSec` of samples at the configured rate. The
     * Unix port used 2× to avoid underruns, but our ring already
     * carries ~186 ms of headroom, so over-requesting just causes
     * core 0 to spin inside RenderAndPlayAudio once the ring fills. */
    /* Keep the fractional remainder: fMSX calls this every 8 scanlines
     * (~509 us = 11.2 samples at 22.05 kHz); truncating to 11 each time
     * would produce 2% fewer samples than the output consumes. */
    static uint32_t frac = 0;
    uint32_t acc = (uint32_t)uSec * (uint32_t)UseSound + frac;
    unsigned int n = acc / 1000000u;
    frac = acc - n * 1000000u;
    RenderAndPlayAudio(n);
}

/* ==================================================================
 * PutImage() — double-buffer swap
 * ================================================================== */
void PutImage(void) {
    if (s_skip_present) {
        s_skip_present = false;
        return;
    }
    /* The border colour around the picture: the top border's (fMSX draws
     * it from row 0 down to FirstLine), else the backdrop. */
    uint8_t border = FirstLine_8 > 0 ? NormScreen.Data[0] : (uint8_t)XPal[BGColor];

    /* Pacing lives in Joystick() — fires once per MSX frame at
     * scanline 192, regardless of UPeriod, so frame-skipping doesn't
     * change emulation speed. */
    platform_frame_drawn();
    msx_video_present(border);
    NormScreen.Data = (pixel *)msx_video_back();
    XBuf = NormScreen.Data;
}

/* ==================================================================
 * InitMachine / TrashMachine
 * ================================================================== */

int InitMachine(void) {
    int J;

    InMenu      = 0;
    FastForward = 0;
    OldScrMode  = 0;
    NormScreen.Data = NULL;
    WideScreen.Data = NULL;

    /* RefreshLine*() draw straight into the output's back buffer. */
    NormScreen.Data = (pixel *)msx_video_back();
    NormScreen.W = NormScreen.L = WIDTH;
    NormScreen.H = HEIGHT;
    NormScreen.D = 8;
    NormScreen.Cropped = 0;
    XBuf = NormScreen.Data;
    WBuf = NULL;

    if (!SetScreenDepth(NormScreen.D)) return 0;
    SetVideo(&NormScreen, 0, 0, WIDTH, HEIGHT);

    /* Black out the palette. */
    for (J = 0; J < 80; J++) SetColor((byte)J, 0, 0, 0);
    /* SCREEN8 palette: GGGRRRBB */
    for (J = 0; J < 256; J++)
        BPal[J] = alloc_palette_entry(((J >> 2) & 0x07) * 255 / 7,
                                      ((J >> 5) & 0x07) * 255 / 7,
                                      (J & 0x03) * 255 / 3);

    memset((void *)XKeyState, 0xFF, sizeof(XKeyState));
    memset((void *)KeyState,  0xFF, sizeof(KeyState));

    /* Sound.
     *
     * PlayAudio() computes `D = (Wave × MasterVolume) >> 8` and clamps
     * to int16. At MV=128 a single full-volume channel produces
     * ±16320 on the wire — loud without clipping. Busy multi-voice
     * passages clip via the hard clamp (the "analog mixer" look):
     * slightly softened peaks but every channel stays audible. */
    InitSound(UseSound, 150);
    SndSwitch = (1 << MAXCHANNELS) - 1;
    SndVolume = 128;
    SetChannels(SndVolume, SndSwitch);
    printf("sound: MAXCHANNELS=%d SndSwitch=0x%05X volume=%d rate=%d\n",
           MAXCHANNELS, (unsigned)SndSwitch, SndVolume, UseSound);

    /* Match the MSX's internal framerate: PAL = 50 Hz, NTSC = 60 Hz.
     * Re-computed on every ResetMSX() via Joystick()'s adaptive rate
     * adjustment (see below), so this initial value just needs to be
     * in the right ballpark. */
    if (SyncFreq > 0 && !SetSyncTimer((Mode & MSX_PAL) ? 50 : 60)) SyncFreq = 0;

    msx_ui_init();
    msx_tape_init();
    /* Apply default visual settings (pass-through filter, CRT off).
     * Re-applied via msx_settings_apply_visual() whenever the user
     * touches Scanlines or Color filter in the Settings dialog. */
    msx_settings_apply_visual();

    return 1;
}

void TrashMachine(void) {
    SetSyncTimer(0);
    TrashSound();
}

/* ==================================================================
 * Persistent hardware state (CMOS / SRAM / Disk) flush helpers.
 *
 * fMSX writes CMOS.ROM and <cart>.sav only from TrashMSX(), which we
 * never call on the Pico (we run forever). Call these helpers from
 * the UI on eject / power-down / settings-change so the state
 * actually reaches the SD card.
 *
 * The core already owns the actual write: SaveCMOS / SaveSRAM[N] is
 * set when the MSX touches the RTC or battery-backed SRAM, and the
 * corresponding file is written via fopen("CMOS.ROM","wb") — which
 * our POSIX shim routes to FatFS. We just have to fire it ourselves.
 * ================================================================== */

extern byte SaveCMOS;
extern byte RTC[4][13];

void fmsx_save_cmos_if_dirty(void) {
    if (!SaveCMOS) return;
    printf("persist: writing CMOS.ROM\n");
    /* ProgDir is the directory used by fMSX's fopen (relative paths
     * go through the POSIX shim's g_cwd — which is "/MSX" here). */
    FILE *F = fopen("CMOS.ROM", "wb");
    if (!F) { printf("  CMOS.ROM open failed\n"); return; }
    if (fwrite(RTC, 1, sizeof(RTC), F) != sizeof(RTC))
        printf("  CMOS.ROM write short\n");
    fclose(F);
}

/* Cartridge battery-backed SRAM (FMPAC, ASCII8/16, GameMaster2).
 * fMSX raises SaveSRAM[slot] when the MSX writes to SRAM, and writes
 * the file from LoadCart()'s save block when the cart is swapped or
 * ejected. We replicate that block so we can flush without ejecting
 * (e.g. periodic save before the user yanks the power). */
extern byte *SRAMData[MAXSLOTS];
extern byte  SaveSRAM[MAXSLOTS];
extern char *SRAMName[MAXSLOTS];
extern byte  ROMType[MAXSLOTS];

int msx_sram_flush_slot(int slot) {
    if (slot < 0 || slot >= MAXSLOTS) return -1;
    if (!SRAMData[slot] || !SaveSRAM[slot] || !SRAMName[slot]) return 1;

    printf("persist: writing SRAM %s (slot %d type %d)\n",
           SRAMName[slot], slot, ROMType[slot]);
    FILE *F = fopen(SRAMName[slot], "wb");
    if (!F) { printf("  SRAM open failed\n"); return -2; }

    size_t n = 0;
    int ok = 1;
    switch (ROMType[slot]) {
        case MAP_ASCII8:
        case MAP_FMPAC:
            n = fwrite(SRAMData[slot], 1, 0x2000, F);
            if (n != 0x2000) ok = 0;
            break;
        case MAP_ASCII16:
            n = fwrite(SRAMData[slot], 1, 0x0800, F);
            if (n != 0x0800) ok = 0;
            break;
        case MAP_GMASTER2:
            if (fwrite(SRAMData[slot], 1, 0x1000, F) != 0x1000) ok = 0;
            if (fwrite(SRAMData[slot] + 0x2000, 1, 0x1000, F) != 0x1000) ok = 0;
            break;
        default:
            /* Not a SRAM-bearing mapper. */
            break;
    }
    fclose(F);
    if (!ok) { printf("  SRAM write short\n"); return -3; }
    /* Leave SaveSRAM[slot]=1 — subsequent writes keep the flag on,
     * matching fMSX's semantics. */
    return 0;
}

/* Runtime gate for FMPAC.ROM loading. Settings dialog (MSX-MUSIC row)
 * toggles g_settings.fmpac; read through so a fresh boot with the
 * flag off skips the optional cartridge even if the ROM is present. */
int fmsx_fmpac_enabled(void) { return g_settings.fmpac != 0; }

/* Weak stubs for bits of fMSX we haven't wired yet. */
__attribute__((weak)) void MenuMSX(void) { }
