/*
 * frank-msx — the welcome screen (see welcome.h)
 *
 * The model: an MSX as most of its makers built it. A wide low case, its
 * keyboard sloping down to the front: five wide function keys over the
 * rows, the cursor keys in a cross at the right; behind it the raised deck
 * with MSX on it, vents and the two cartridge slots, a cartridge coming
 * down into the first. A few hundred edges, turned about the vertical and
 * seen from above, in perspective.
 *
 * The page round it is composed in ui_back and put on screen once; the
 * edges are then drawn there too, anti-aliased (Wu's lines through three
 * 16-step ramps from the blue: the case white, the keys cyan, the
 * cartridge yellow, the far edges dimmer), each frame's first erased by
 * drawing them again in blue. The box that changed is then copied to the
 * screen in the vertical blank: lines drawn straight on the screen's rows
 * flicker.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "welcome.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_core.h"

#define FRAMES 450
#define AX0 24          /* the model's area: nothing else is drawn there */
#define AY0 104
#define AX1 616
#define AY1 384
#define CX 320          /* the model's centre on screen */
#define CY 234
#define FOCAL 1170.0f
#define DIST 240.0f

#define R_CASE ART_BASE           /* the blue -> white */
#define R_KEYS (ART_BASE + 16)    /* -> cyan */
#define R_CART (ART_BASE + 32)    /* -> light yellow */
#define C_PAPER R_CASE            /* BASIC's blue */

/* ---- the model ---- */

#define MAX_V 900
#define MAX_E 520
/* the model and its projections: the menus' own, in PSRAM (ui_hal.h) */
static float vx[MAX_V] UI_PSRAM_BSS, vy[MAX_V] UI_PSRAM_BSS, vz[MAX_V] UI_PSRAM_BSS;
static uint16_t ea[MAX_E] UI_PSRAM_BSS, eb[MAX_E] UI_PSRAM_BSS;
static uint8_t eramp[MAX_E] UI_PSRAM_BSS;
static int nv, ne;

static int vert(float x, float y, float z) {
    vx[nv] = x, vy[nv] = y, vz[nv] = z;
    return nv++;
}
static void edge(int a, int b, uint8_t ramp) {
    if (ne >= MAX_E) return;
    ea[ne] = (uint16_t)a, eb[ne] = (uint16_t)b, eramp[ne] = ramp;
    ne++;
}
/* a box: x0..x1, y0..y1, z0..z1 */
static void box(float x0, float x1, float y0, float y1, float z0, float z1, uint8_t r) {
    const int b = nv;
    for (int i = 0; i < 8; i++) vert(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0);
    static const uint8_t e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int i = 0; i < 12; i++) edge(b + e[i][0], b + e[i][1], r);
}
/* a quad from four points */
static void quad(int a, int b, int c, int d, uint8_t r) {
    edge(a, b, r), edge(b, c, r), edge(c, d, r), edge(d, a, r);
}

/* the case: its keyboard slopes from the front (v 0) to VK, the deck
 * behind it is flat */
#define KW 33.0f     /* half its width */
#define KD 17.5f     /* half its depth */
#define YF 2.2f      /* the front edge's height */
#define YK 4.6f      /* the slope's top */
#define YD 7.6f      /* the deck's */
#define VK 0.62f
static float top_y(float v) { return YF + (YK - YF) * v / VK + 0.3f; }
static float top_z(float v) { return KD - 2.0f * KD * v; }

static int slope(float x, float v) { return vert(x, top_y(v), top_z(v)); }
static int deck(float x, float v) { return vert(x, YD, top_z(v)); }

/* a key on the slope: x0..x1, v0..v1 */
static void key(float x0, float x1, float v0, float v1) {
    const int a = slope(x0, v0), b = slope(x1, v0), c = slope(x1, v1), d = slope(x0, v1);
    quad(a, b, c, d, R_KEYS);
}

/* lines on the deck through n points (x, v) */
static void deck_line(const float (*p)[2], int n, float x, float w, uint8_t r) {
    int last = -1;
    for (int i = 0; i < n; i++) {
        const int k = deck(x + p[i][0] * w, 0.71f + p[i][1] * 0.17f);
        if (i) edge(last, k, r);
        last = k;
    }
}

/* the cartridge: its vertices from cart0 on, their heights in the slot */
#define CART_X0 4.0f
#define CART_X1 16.0f
#define CART_V 0.82f    /* the slots' middle */
#define CART_H 12.0f
#define CART_IN 3.5f    /* so much of it goes into the slot */
static int cart0;
static float cart_y[32] UI_PSRAM_BSS;

static void build(void) {
    nv = ne = 0;
    /* the case: the side's outline on either side, joined */
    static const float side[6][2] = {{0, KD}, {YF, KD}, {YK, 0}, {YD, 0}, {YD, -KD}, {0, -KD}};
    int first = nv;
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < 6; i++)
            vert(s ? KW : -KW, side[i][0], i == 2 || i == 3 ? top_z(VK) - (i == 3 ? 0.8f : 0.0f) : side[i][1]);
    for (int i = 0; i < 6; i++) {
        edge(first + i, first + (i + 1) % 6, R_CASE);
        edge(first + 6 + i, first + 6 + (i + 1) % 6, R_CASE);
        edge(first + i, first + 6 + i, R_CASE);
    }

    /* the five wide function keys; SELECT, STOP, HOME, INS, DEL beside them */
    for (int k = 0; k < 5; k++) key(-30.0f + k * 7.0f, -30.0f + k * 7.0f + 6.3f, 0.515f, 0.575f);
    for (int k = 0; k < 5; k++) key(8.0f + k * 4.5f, 8.0f + k * 4.5f + 3.8f, 0.515f, 0.575f);
    /* four rows of keys, each a little further in, and the space bar's */
    static const float left[4] = {2.6f, 1.6f, 0.8f, 0.0f};   /* from the front */
    for (int r = 0; r < 4; r++) {
        const float v0 = 0.125f + r * 0.093f, x0 = -30.0f + left[r];
        for (int k = 0;; k++) {
            const float x = x0 + k * 3.3f;
            if (x + 2.7f > 17.0f) break;
            key(x, x + 2.7f, v0, v0 + 0.072f);
        }
    }
    key(-22.0f, 3.0f, 0.035f, 0.10f);
    key(-26.6f, -23.0f, 0.035f, 0.10f);
    key(4.0f, 7.6f, 0.035f, 0.10f);
    /* the cursor keys, a cross */
    key(18.6f, 22.8f, 0.17f, 0.31f);
    key(26.6f, 30.8f, 0.17f, 0.31f);
    key(22.0f, 27.4f, 0.33f, 0.42f);
    key(22.0f, 27.4f, 0.06f, 0.15f);

    /* MSX on the deck, in one line's strokes */
    static const float m[5][2] = {{0, 0}, {0, 1}, {0.5f, 0.45f}, {1, 1}, {1, 0}};
    static const float s[6][2] = {{0, 0}, {1, 0}, {1, 0.5f}, {0, 0.5f}, {0, 1}, {1, 1}};
    static const float x1[2][2] = {{0, 0}, {1, 1}}, x2[2][2] = {{0, 1}, {1, 0}};
    deck_line(m, 5, -29.0f, 6.0f, R_CART);
    deck_line(s, 6, -21.0f, 5.0f, R_CART);
    deck_line(x1, 2, -14.0f, 6.0f, R_CART);
    deck_line(x2, 2, -14.0f, 6.0f, R_CART);
    /* vents behind it */
    for (int k = 0; k < 6; k++) edge(deck(-5.0f + k * 1.3f, 0.71f), deck(-5.0f + k * 1.3f, 0.94f), R_CASE);
    /* the two slots */
    for (int k = 0; k < 2; k++) {
        const float x = CART_X0 - 0.6f + k * 14.4f, w = CART_X1 - CART_X0 + 1.2f;
        quad(deck(x, 0.77f), deck(x + w, 0.77f), deck(x + w, 0.87f), deck(x, 0.87f), R_CASE);
    }

    /* the cartridge, its bottom at 0: a box, the ridges of its grip, the
     * label on its front */
    cart0 = nv;
    const float z0 = top_z(CART_V) - 1.3f, z1 = top_z(CART_V) + 1.3f;
    box(CART_X0, CART_X1, 0, CART_H, z0, z1, R_CART);
    for (int k = 0; k < 2; k++) {
        const float y = CART_H - 0.9f - k * 0.9f;
        edge(vert(CART_X0 + 1.0f, y, z1), vert(CART_X1 - 1.0f, y, z1), R_CART);
    }
    {
        const int a = vert(CART_X0 + 1.3f, 4.2f, z1), b = vert(CART_X1 - 1.3f, 4.2f, z1), c = vert(CART_X1 - 1.3f, 9.2f, z1),
                  d = vert(CART_X0 + 1.3f, 9.2f, z1);
        quad(a, b, c, d, R_CASE);
        edge(vert(CART_X0 + 2.4f, 7.7f, z1), vert(CART_X1 - 2.4f, 7.7f, z1), R_KEYS);
        edge(vert(CART_X0 + 2.4f, 6.3f, z1), vert(CART_X1 - 4.4f, 6.3f, z1), R_KEYS);
    }
    for (int i = cart0; i < nv; i++) cart_y[i - cart0] = vy[i];
}

/* the cartridge's bottom `lift` over where it stops in the slot; what is
 * under the deck is not seen */
static void cart_at(float lift) {
    for (int i = cart0; i < nv; i++) {
        const float y = YD - CART_IN + lift + cart_y[i - cart0];
        vy[i] = y < YD ? YD : y;
    }
}

/* ---- drawing in ui_back ---- */

static float px[MAX_V] UI_PSRAM_BSS, py[MAX_V] UI_PSRAM_BSS, pz[MAX_V] UI_PSRAM_BSS;   /* this frame's projection */
static float ox0[MAX_E] UI_PSRAM_BSS, oy0[MAX_E] UI_PSRAM_BSS, ox1[MAX_E] UI_PSRAM_BSS,
    oy1[MAX_E] UI_PSRAM_BSS;   /* the last frame's edges */
static bool drawn;

static void project(float yaw, float pitch) {
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    for (int i = 0; i < nv; i++) {
        const float x = vx[i] * cy + vz[i] * sy, z = -vx[i] * sy + vz[i] * cy;
        const float h = vy[i] - YD, y = h * cp - z * sp, d = h * sp + z * cp;   /* d: towards the viewer */
        const float k = FOCAL / (DIST - d);
        px[i] = CX + x * k;
        py[i] = CY - y * k;
        pz[i] = d;
    }
}

/* coverage a (0..15) of ramp at x, y: a pixel keeps the most it has of
 * either ramp; erasing (a < 0) puts the paper back */
static void plot(int x, int y, uint8_t ramp, int a) {
    if (x < AX0 || x >= AX1 || y < AY0 || y >= AY1) return;
    uint8_t *p = ui_back + y * GFX_W + x;
    if (a < 0) {
        *p = C_PAPER;
        return;
    }
    const int cur = *p >= R_CASE && *p < R_CASE + 48 ? (*p - R_CASE) & 15 : 0;
    if (a > cur) *p = (uint8_t)(ramp + a);
}

/* Wu's line, at most `level` (1..15); level < 0 erases */
static void line(float x0, float y0, float x1, float y1, uint8_t ramp, int level) {
    const bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
    if (steep) {
        float t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        float t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    const float dx = x1 - x0, g = dx > 0.001f ? (y1 - y0) / dx : 0;
    const int xs = (int)floorf(x0 + 0.5f), xe = (int)floorf(x1 + 0.5f);
    float y = y0 + g * ((float)xs - x0);
    for (int x = xs; x <= xe; x++, y += g) {
        const int iy = (int)floorf(y);
        const float f = y - (float)iy;
        const int a1 = level < 0 ? -1 : (int)((1.0f - f) * (float)level + 0.5f), a2 = level < 0 ? -1 : (int)(f * (float)level + 0.5f);
        if (steep) {
            plot(iy, x, ramp, a1);
            plot(iy + 1, x, ramp, a2);
        } else {
            plot(x, iy, ramp, a1);
            plot(x, iy + 1, ramp, a2);
        }
    }
}

/* the box round the model as projected */
typedef struct {
    int x0, y0, x1, y1;
} box_t;

static box_t bounds(void) {
    float x0 = AX1, y0 = AY1, x1 = AX0, y1 = AY0;
    for (int i = 0; i < nv; i++) {
        x0 = fminf(x0, px[i]), x1 = fmaxf(x1, px[i]);
        y0 = fminf(y0, py[i]), y1 = fmaxf(y1, py[i]);
    }
    const box_t b = {(int)fmaxf(x0 - 2, AX0), (int)fmaxf(y0 - 2, AY0), (int)fminf(x1 + 3, AX1), (int)fminf(y1 + 3, AY1)};
    return b;
}

/* the model turned, in ui_back; the box that changed there */
static box_t frame_draw(float yaw, float pitch) {
    static box_t last;
    if (drawn)
        for (int e = 0; e < ne; e++) line(ox0[e], oy0[e], ox1[e], oy1[e], 0, -1);
    project(yaw, pitch);
    for (int e = 0; e < ne; e++) {
        const int a = ea[e], b = eb[e];
        /* nearer edges brighter: 15 at the front, 7 at the back */
        const float d = (pz[a] + pz[b]) * 0.5f;
        int lv = 12 + (int)(d * 0.16f);
        lv = lv < 7 ? 7 : lv > 15 ? 15 : lv;
        line(px[a], py[a], px[b], py[b], eramp[e], lv);
        ox0[e] = px[a], oy0[e] = py[a], ox1[e] = px[b], oy1[e] = py[b];
    }
    const box_t now = bounds(), was = drawn ? last : now;
    last = now;
    drawn = true;
    const box_t b = {now.x0 < was.x0 ? now.x0 : was.x0, now.y0 < was.y0 ? now.y0 : was.y0,
                     now.x1 > was.x1 ? now.x1 : was.x1, now.y1 > was.y1 ? now.y1 : was.y1};
    return b;
}

/* ---- the page ---- */

static void page(const welcome_ctx_t *c) {
    gfx_target(ui_back);
    gfx_fill(0, 0, GFX_W, GFX_H, C_PAPER);
    /* FRANK MSX in the MSX's letters, the last three in its five colours */
    static const uint8_t rows[PIX_H] = {C_STRIPE, C_STRIPE, C_STRIPE + 1, C_STRIPE + 1, C_STRIPE + 2, C_STRIPE + 3,
                                        C_STRIPE + 4, C_STRIPE + 4};
    const int w = pix_width("FRANK MSX", 7) - 7, x = GFX_W / 2 - w / 2, y = 26;
    pix_draw(x + 5, y + 5, "FRANK MSX", 7, C_BLACK, NULL, -1);
    const int x2 = pix_draw(x, y, "FRANK ", 7, R_CASE + 15, NULL, -1);
    pix_draw(x2, y, "MSX", 7, 0, rows, -1);
    /* under the model: what it is */
    char ln[64];
    snprintf(ln, sizeof ln, "%s ON THE RP2350", c->machine);
    pix_draw_center(GFX_W / 2, 392, ln, 2, R_KEYS + 15, NULL, -1);
    if (c->notice) pix_draw_center(GFX_W / 2, 412, c->notice, 2, R_CART + 15, NULL, -1);
    char f[96];
    snprintf(f, sizeof f, "v%s  \xC2\xB7  %s  \xC2\xB7  %s", c->version, c->board, c->clocks);
    text_draw_center(&font_small, GFX_W / 2, 446, f, RAMP_CHROME);
    text_level_max(12);
    text_draw_center(&font_small, GFX_W / 2, 466, "\xC2\xA9 2024-2026 Mikhail Matveev, https://rh1.tech", RAMP_CHROME);
    text_level_max(15);
}

#define DROP_FROM 70    /* the frames the cartridge goes in between */
#define DROP_TO 150
#define DROP 11.0f

bool welcome_run(const welcome_ctx_t *c) {
    theme_load_palette();
    pal_ramp(R_CASE, RGB_PAGE, 0xFFFFFFU);
    pal_ramp(R_KEYS, RGB_PAGE, 0x42EBF5U);
    pal_ramp(R_CART, RGB_PAGE, 0xF0D878U);
    pal_ramp(RAMP_CHROME, RGB_PAGE, 0xFFFFFFU);   /* the foot's text on the page */
    build();
    page(c);
    ui_show(0);
    ui_present();
    ui_input_flush();
    drawn = false;
    bool done = false;
    uint32_t before = ui_hal_ms();
    for (int f = 0; f < FRAMES && !done;) {
        if (ui_input(NULL)) done = true;
        /* a turn in about eight seconds, from the front left; a slow nod */
        const float yaw = -0.55f + (float)f * 0.0145f, pitch = 0.53f + 0.05f * sinf((float)f * 0.02f);
        const int t = f < DROP_FROM ? 0 : f > DROP_TO ? DROP_TO - DROP_FROM : f - DROP_FROM;
        cart_at(DROP * (float)(256 - ui_ease_io(t, DROP_TO - DROP_FROM)) / 256.0f);
        ui_show(f < 16 ? ui_ease_io(f + 1, 16) : 256);
        const box_t b = frame_draw(yaw, pitch);
        ui_hal_wait_vblank();
        ui_copy_rect(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
        /* f in 60ths of a second: a slow frame does not slow the turn */
        const uint32_t now = ui_hal_ms(), n = (now - before + 8) * 60 / 1000;
        f += n ? (int)n : 1;
        before = now;
    }
    ui_fade_out(16);
    return done;
}
