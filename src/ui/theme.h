/*
 * frank-msx — the menus' colours and palette layout: the TMS9918's. BASIC's
 * white on dark blue, cyan beside it, what is chosen in reverse video, and
 * five of its colours for a stripe.
 *
 *   0..15    flat colours
 *   16..127  seven 16-step ramps for anti-aliased text and shapes, each from
 *            the colour it is drawn on to its own
 *   128..143 the header and footer ramp (bar -> pen): never faded
 *   144..175 two more ramps for the bars: pen -> page, bar -> page
 *   176..234 a picture (the paused MSX, the welcome's inks): 59 colours
 *   235..239 the stripe
 *   240..255 spare
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdint.h>

#define C_BG        0
#define C_BAR       1
#define C_CARD      2
#define C_DIVIDER   3
#define C_ACCENT    4
#define C_ACCENT_DARK 5
#define C_WHITE     6
#define C_BLACK     7
#define C_GREY      8
#define C_GREY_MID  9
#define C_GREY_DARK 10
#define C_SEL       11  /* a chosen row */
#define C_GOLD      12  /* folders: the TMS9918's light yellow */
#define C_SEL_DIM   13
#define C_GOLD_DARK 14
#define C_SCREEN    15  /* an MSX screen inside a page (a disk's files): BASIC's blue */
#define C_CYAN      C_GREY_MID

#define RAMP_TEXT   16  /* page -> text */
#define RAMP_MUTED  32  /* page -> secondary text: cyan */
#define RAMP_ACCENT 48  /* page -> white (the chosen row) */
#define RAMP_SHADOW 64  /* page -> black */
#define RAMP_CARD   80  /* page -> card */
#define RAMP_ONCARD 96  /* card -> text */
#define RAMP_ONSEL  112 /* chosen row -> its blue text (reverse video) */
#define RAMP_CHROME 128 /* bar -> pen */
#define RAMP_ONWHITE 144 /* pen -> the page's blue: a label on a pen-coloured button */
#define RAMP_BARDARK 160 /* bar -> the page's blue: a dark pill on a bar */

#define ART_BASE    176
#define ART_COLORS  59
#define C_STRIPE    235 /* THEME_STRIPES: green, yellow, red, cyan, magenta */
#define THEME_STRIPES 5

#define RGB_PAGE      0x24248CU   /* BASIC's blue, darker: the page round its screens */
#define RGB_BAR       0x10104CU
#define RGB_CARD      0x3838B4U
#define RGB_DIVIDER   0x4848C8U
#define RGB_TEXT      0xFFFFFFU   /* TMS9918 colour 15 */
#define RGB_MUTED     0x7CE4F0U   /* 7, cyan, a little lighter: small text in it */
#define RGB_ACCENT    0xFFFFFFU   /* reverse video */
#define RGB_ACCENT_DARK 0xA8A8DCU /* a meter's empty part on a chosen row */
#define RGB_ONSEL     0x24248CU   /* text on the accent: the page's blue */
#define RGB_GREY      0xCCCCCCU   /* 14 */
#define RGB_GREY_MID  0x42EBF5U   /* 7 */
#define RGB_GREY_DARK 0x14142CU
#define RGB_SEL       RGB_ACCENT
#define RGB_SEL_DIM   0x3838B4U
#define RGB_GOLD      0xE6CE80U   /* 11 */
#define RGB_GOLD_DARK 0x9C8C38U
#define RGB_SCREEN    0x5455EDU   /* 4, BASIC's screen */
#define RGB_SHADOW    0x000000U
#define RGB_CHROME    0xFFFFFFU   /* the bars' text */

/* the TMS9918's green, light yellow, medium red, cyan and magenta */
extern const uint32_t theme_stripe[THEME_STRIPES];

/* The menus' palette into pal_master (the art entries left alone) */
void theme_load_palette(void);
/* The five colours across w pixels at y, a fifth each, h high */
void theme_stripe_bar(int x, int y, int w, int h);
