/*
 * frank-msx — the file browser's picture (see browser_view.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "browser_view.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ui_core.h"

/* ---- pixel icons: one character a pixel, '.' clear ---- */

typedef struct {
    int w, h;
    const char *const *rows;
} icon_t;

static const char *const folder_rows[] = {
    "DDDDD.........",
    "DGGGGD........",
    "DDDDDDDDDDDDDD",
    "DGGGGGGGGGGGGD",
    "DGGGGGGGGGGGGD",
    "DGGGGGGGGGGGGD",
    "DGGGGGGGGGGGGD",
    "DGGGGGGGGGGGGD",
    "DDDDDDDDDDDDDD",
};
/* a 3.5" disk: the shutter at the top, the label */
static const char *const disk_rows[] = {
    "BBMMMMMMBB.",
    "BBMMMKMMBBB",
    "BBMMMKMMBBB",
    "BBMMMMMMBBB",
    "BBBBBBBBBBB",
    "BWWWWWWWWWB",
    "BWMMMMMMMWB",
    "BWWWWWWWWWB",
    "BWMMMMMWWWB",
    "BWWWWWWWWWB",
    "BBBBBBBBBBB",
};
/* a cassette: the shell, the two spools, the window */
static const char *const tape_rows[] = {
    "MMMMMMMMMMMMMM",
    "MWWWWWWWWWWWWM",
    "MW.MM....MM.WM",
    "MWM..M..M..MWM",
    "MW.MM....MM.WM",
    "MWWWWWWWWWWWWM",
    "MMMMKKKKKKMMMM",
    "MMMKKKKKKKKMMM",
};
/* a cartridge: the grip's ridges, the label with its stripe */
static const char *const cart_rows[] = {
    "KKKKKKKKKKKK",
    "KMMMMMMMMMMK",
    "KKKKKKKKKKKK",
    "KWWWWWWWWWWK",
    "K1122334455K",
    "K1122334455K",
    "KWWWWWWWWWWK",
    "KWWWWWWWWWWK",
    "KKKKKKKKKKKK",
    ".KKKKKKKKKK.",
};
static const char *const up_rows[] = {
    "...##...",
    "..####..",
    ".######.",
    "##.##.##",
    "...##...",
    "...##...",
    "...#####",
    "...#####",
};
static const icon_t icon_folder = {14, 9, folder_rows};
static const icon_t icon_disk = {11, 11, disk_rows};
static const icon_t icon_tape = {14, 8, tape_rows};
static const icon_t icon_cart = {12, 10, cart_rows};
static const icon_t icon_up = {8, 8, up_rows};

static uint8_t icon_colour(char c) {
    switch (c) {
    case 'W': return C_WHITE;
    case 'M': return C_GREY;
    case 'K': return C_GREY_DARK;
    case 'B': return C_BAR;
    case 'G': return C_GOLD;
    case 'D': return C_GOLD_DARK;
    default: return c >= '1' && c <= '5' ? (uint8_t)(C_STRIPE + c - '1') : C_GREY;
    }
}

static void draw_icon(const icon_t *ic, int x, int y) {
    for (int j = 0; j < ic->h; j++)
        for (int i = 0; i < ic->w; i++)
            if (ic->rows[j][i] != '.') gfx_fill(x + i, y + j, 1, 1, icon_colour(ic->rows[j][i]));
}

void bv_clean_name(const char *file, char *out, int n) {
    snprintf(out, (size_t)n, "%s", file);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
    for (;;) {
        int l = (int)strlen(out);
        while (l > 0 && out[l - 1] == ' ') out[--l] = 0;
        if (l < 3 || (out[l - 1] != ')' && out[l - 1] != ']')) break;
        const char open = out[l - 1] == ')' ? '(' : '[';
        char *o = strrchr(out, open);
        if (!o || o == out) break;
        *o = 0;
    }
    for (char *p = out; *p; p++)
        if (*p == '_') *p = ' ';
    if (!out[0]) snprintf(out, (size_t)n, "%s", file);
}

/* ---- the page ---- */

/* FRANK in white, MSX in cyan, in the MSX's own letters; the five colours
 * beside them */
void bv_draw_logo(void) {
    int x = pix_draw(BV_LOGO_X, 14, "FRANK", 3, C_WHITE, NULL, C_BLACK);
    x = pix_draw(x + 6, 14, "MSX", 3, C_CYAN, NULL, C_BLACK);
    for (int i = 0; i < THEME_STRIPES; i++) gfx_fill(x + 14 + i * 9, 14, 6, 21, (uint8_t)(C_STRIPE + i));
}

void bv_draw_page(const char *board, const char *version) {
    gfx_fill(0, 0, GFX_W, BV_HEADER_H, C_BAR);
    theme_stripe_bar(0, BV_HEADER_H - 3, GFX_W, 3);
    gfx_fill(0, BV_HEADER_H, GFX_W, BV_FOOTER_Y - BV_HEADER_H, C_BG);
    gfx_fill(0, BV_FOOTER_Y, GFX_W, GFX_H - BV_FOOTER_Y, C_BAR);
    bv_draw_logo();
    char right[48];
    snprintf(right, sizeof right, "%s  \xC2\xB7  v%s", board, version);
    text_level_max(12);
    text_draw(&font_small, GFX_W - 24 - text_width(&font_small, right, -1), 31, right, RAMP_CHROME);
    text_level_max(15);
}

/* ---- the list ---- */

static void size_text(char *buf, size_t n, uint32_t size) {
    if (size >= 1024 * 1024)
        snprintf(buf, n, "%lu.%lu MB", (unsigned long)(size >> 20), (unsigned long)((size >> 10) % 1024 * 10 / 1024));
    else
        snprintf(buf, n, "%lu KB", (unsigned long)((size + 1023) >> 10));
}

static const icon_t *file_icon(const char *name) {
    switch (msxinfo_kind(name)) {
    case MSXF_DISK: return &icon_disk;
    case MSXF_TAPE: return &icon_tape;
    default: return &icon_cart;
    }
}

void bv_draw_row(const bv_t *v, int i, int y, bool chosen) {
    const bv_entry_t *e = v->entry(i, v->ctx);
    const int x = BV_LIST_X;
    uint8_t text_ramp = RAMP_TEXT, dim_ramp = RAMP_MUTED;
    if (chosen) {
        gfx_fill(x - 8, y, BV_LIST_W + 16, BV_ROW_H - 2, C_ACCENT);   /* reverse video, square */
        text_ramp = dim_ramp = RAMP_ONSEL;
    }
    const icon_t *ic = e->kind == BV_DIR ? &icon_folder : e->kind == BV_UP ? &icon_up : file_icon(e->name);
    draw_icon(ic, x + (14 - ic->w) / 2, y + (BV_ROW_H - 2 - ic->h) / 2);
    const int name_x = x + 22;
    int name_w = BV_LIST_W - 22;
    if (e->kind == BV_FILE && !text_is_crisp()) {
        char s[16];
        size_text(s, sizeof s, e->size);
        const int sw = text_width(&font_small, s, -1);
        text_level_max(chosen ? 12 : 15);
        text_draw(&font_small, x + BV_LIST_W - sw, y + 16, s, dim_ramp);
        text_level_max(15);
        name_w -= sw + 10;
    }
    if (e->kind == BV_FILE) {
        char n[256];
        snprintf(n, sizeof n, "%s", e->name);
        char *dot = strrchr(n, '.');
        if (dot && dot != n) *dot = 0;
        text_draw_fit(&font_body, name_x, y + 17, name_w, n, text_ramp);
    } else {
        text_draw_fit(&font_bold, name_x, y + 17, name_w, e->kind == BV_UP ? ".." : e->name, text_ramp);
    }
}

void bv_draw_list(const bv_t *v) {
    char count[24];
    snprintf(count, sizeof count, "%d", v->count);
    const int cw = text_width(&font_small, count, -1);
    text_draw(&font_small, BV_LIST_X + BV_LIST_W - cw, 80, count, RAMP_MUTED);
    text_draw_fit(&font_small, BV_LIST_X, 80, BV_LIST_W - cw - 20, v->path, RAMP_ACCENT);
    for (int r = 0; r < BV_ROWS && v->top + r < v->count; r++) {
        const int i = v->top + r;
        bv_draw_row(v, i, BV_LIST_Y + r * BV_ROW_H, i == v->sel);
    }
    const int tx = BV_LIST_X + BV_LIST_W + 12;
    if (v->count <= BV_ROWS) {
        gfx_fill(tx, BV_HEADER_H + 16, 1, BV_FOOTER_Y - BV_HEADER_H - 32, C_DIVIDER);
    } else {
        const int ty = BV_LIST_Y, th = BV_ROWS * BV_ROW_H - 2;
        gfx_fill(tx, ty, 2, th, C_DIVIDER);
        int h = th * BV_ROWS / v->count;
        if (h < 16) h = 16;
        gfx_fill(tx, ty + (th - h) * v->top / (v->count - BV_ROWS), 2, h, C_GREY_MID);
    }
    if (v->count == 0)
        text_draw_wrap(&font_body, BV_LIST_X, BV_LIST_Y + 17, BV_LIST_W, 20, 3,
                       "No cartridges, disks or tapes here (.rom .mx1 .mx2 .dsk .cas)", RAMP_MUTED, true);
}

/* ---- the detail ---- */

/* the picture's colours, each fading in from the MSX screen's blue in
 * FADES steps, through the art entries */
enum { F_WHITE, F_SHELL, F_EDGE, F_STRIPE };
#define FADES 7

void bv_detail_palette(void) {
    static const uint32_t to[F_STRIPE] = {0xFFFFFFU, 0x202028U, 0x50505CU};
    for (int c = 0; c < F_STRIPE + THEME_STRIPES; c++)
        for (int k = 0; k < FADES; k++) {
            const uint32_t t = c < F_STRIPE ? to[c] : theme_stripe[c - F_STRIPE];
            uint32_t v = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                const int p = (int)(RGB_SCREEN >> sh & 255), q = (int)(t >> sh & 255);
                v |= (uint32_t)(p + (q - p) * k / (FADES - 1)) << sh;
            }
            pal_set(ART_BASE + c * FADES + k, v);
        }
}

static uint8_t faded(int c, int level) { return (uint8_t)(ART_BASE + c * FADES + level * (FADES - 1) / 15); }

/* SCREEN 0: the rows' text, its 240 pixels in the middle */
static void draw_text(const char (*rows)[MSXI_COLS + 1], int n, int level) {
    const int x = BV_DETAIL_X + (BV_DETAIL_W - MSXI_COLS * PIX_W) / 2, y = BV_SCREEN_Y + (BV_SCREEN_H - MSXI_ROWS * PIX_H) / 2;
    const uint8_t ink = faded(F_WHITE, level);
    for (int r = 0; r < n; r++)
        for (int c = 0; rows[r][c]; c++)
            if (rows[r][c] != ' ') pix_draw_code(x + c * PIX_W, y + r * PIX_H, (uint8_t)rows[r][c], 1, 1, ink);
    if (n < MSXI_ROWS) gfx_fill(x, y + n * PIX_H, PIX_W, PIX_H, ink);   /* the cursor */
}

/* title into at most `max` lines of w characters; their number, 0: it does
 * not fit */
static int wrap(const char *title, char (*out)[24], int max, int w) {
    int n = 0;
    out[0][0] = 0;
    for (const char *p = title; *p;) {
        while (*p == ' ') p++;
        const int l = (int)strcspn(p, " ");
        if (!l) break;
        if (l > w) return 0;
        const int have = (int)strlen(out[n]);
        if (have && have + 1 + l > w) {
            if (++n >= max) return 0;
            out[n][0] = 0;
        }
        snprintf(out[n] + strlen(out[n]), 24 - strlen(out[n]), "%s%.*s", out[n][0] ? " " : "", l, p);
        p += l;
    }
    return n + 1;
}

/* a cartridge: its dark shell, the grip's ridges, the label with the five
 * colours and the game's name in the MSX's letters */
static void draw_cart(const char *name, int level) {
    /* the MSX's font has no UTF-8: a ? for such a character */
    char title[128];
    int t = 0;
    for (const uint8_t *p = (const uint8_t *)name; *p && t < (int)sizeof title - 1; p++)
        if ((*p & 0xC0) != 0x80) title[t++] = *p < 0x80 ? (char)*p : '?';
    title[t] = 0;
    const int w = 172, h = 164, x = BV_DETAIL_X + (BV_DETAIL_W - w) / 2, y = BV_SCREEN_Y + (BV_SCREEN_H - h) / 2;
    const uint8_t shell = faded(F_SHELL, level), edge = faded(F_EDGE, level), white = faded(F_WHITE, level);
    gfx_fill(x + 2, y, w - 4, h - 14, shell);
    gfx_fill(x, y + 2, w, h - 16, shell);
    gfx_fill(x + 10, y + h - 14, w - 20, 14, shell);   /* the end that goes in the slot */
    gfx_fill(x + 10, y + h - 14, w - 20, 1, edge);
    gfx_fill(x + 2, y, w - 4, 1, edge);
    for (int i = 0; i < 5; i++) gfx_fill(x + 14, y + 9 + i * 4, w - 28, 2, edge);
    const int lx = x + 14, ly = y + 36, lw = w - 28, lh = h - 36 - 26;
    gfx_fill(lx, ly, lw, lh, white);
    for (int i = 0; i < THEME_STRIPES; i++) {
        const int a = lw * i / THEME_STRIPES, b = lw * (i + 1) / THEME_STRIPES;
        gfx_fill(lx + a, ly + lh - 18, b - a, 8, faded(F_STRIPE + i, level));
    }
    char ln[8][24];
    int scale = 2, n = wrap(title, ln, 4, (lw - 8) / (PIX_W * 2));
    if (!n) scale = 1, n = wrap(title, ln, 7, (lw - 8) / PIX_W);
    if (!n) snprintf(ln[0], sizeof ln[0], "%.*s", (lw - 8) / PIX_W, title), n = 1;
    const int lh1 = PIX_H * scale + 2;
    for (int i = 0; i < n; i++)
        pix_draw(x + (w - pix_width(ln[i], scale)) / 2, ly + (lh - 18 - n * lh1) / 2 + 1 + i * lh1, ln[i], scale, shell, NULL, -1);
}

static bool in_now(const char *what, const char *name) { return what && !strcmp(what, name); }

void bv_draw_detail(const bv_t *v, int level) {
    const bv_entry_t *e = v->count ? v->entry(v->sel, v->ctx) : NULL;
    const int sx = BV_DETAIL_X, sy = BV_SCREEN_Y;
    /* a TV's screen: BASIC's blue in a black edge */
    gfx_fill(sx - BV_BORDER, sy - BV_BORDER, BV_DETAIL_W + 2 * BV_BORDER, BV_SCREEN_H + 2 * BV_BORDER, C_BLACK);
    gfx_fill(sx - BV_BORDER + 3, sy - BV_BORDER + 3, BV_DETAIL_W + 2 * BV_BORDER - 6, BV_SCREEN_H + 2 * BV_BORDER - 6,
             C_SCREEN);
    if (!e || e->kind != BV_FILE || !v->info) {
        static const char ok[1][MSXI_COLS + 1] = {"Ok"};
        if (level > 0) draw_text(ok, 1, level);
        return;
    }
    const msxinfo_t *in = v->info;
    char clean[256];
    bv_clean_name(e->name, clean, sizeof clean);
    if (level > 0) {
        if (in->kind == MSXF_CART) draw_cart(clean, level);
        else draw_text(in->scr, in->rows, level);
    }

    /* under it: the title, what it is, the facts */
    int y = sy + BV_SCREEN_H + BV_BORDER + 34;
    const int lines = text_draw_wrap(&font_head, sx - BV_BORDER, y, BV_DETAIL_W + 2 * BV_BORDER, 26, 2, clean,
                                     RAMP_TEXT, true);
    y += (lines - 1) * 26 + 24;
    if (in->what[0]) {
        char buf[96];
        size_t l = (size_t)snprintf(buf, sizeof buf, "%s", in->what);
        if (in->run[0]) snprintf(buf + l, sizeof buf - l, "  \xC2\xB7  %s", in->run);
        text_draw_fit(&font_bold, sx - BV_BORDER, y, BV_DETAIL_W + 2 * BV_BORDER, buf, RAMP_MUTED);
        y += 20;
    }
    if (in->detail[0]) text_draw_fit(&font_small, sx - BV_BORDER, y, BV_DETAIL_W + 2 * BV_BORDER, in->detail, RAMP_MUTED);
    static const char *const places[BV_PLACES] = {"IN SLOT A", "IN SLOT B", "IN DRIVE A", "IN DRIVE B", "IN THE RECORDER"};
    for (int p = 0; p < BV_PLACES; p++)
        if (in_now(v->in[p], e->name)) {
            text_draw(&font_small, sx - BV_BORDER, y + 20, places[p], RAMP_ACCENT);
            break;
        }
}

/* ---- the footer ---- */

void bv_draw_footer(const bv_t *v) {
    const int y = BV_FOOTER_Y + 13;
    const bv_entry_t *e = v->count ? v->entry(v->sel, v->ctx) : NULL;
    int x = 24;
    const msxf_kind_t k = e && e->kind == BV_FILE ? msxinfo_kind(e->name) : MSXF_OTHER;
    const char *a = k == MSXF_CART || k == MSXF_DISK ? "Insert and start" : k == MSXF_TAPE ? "Insert" : "Open";
    if (e) x = ui_hint(x, y, UI_BTN_A, a);
    if (k == MSXF_CART || k == MSXF_DISK) x = ui_hint(x, y, UI_BTN_X, "Where to");
    x = ui_hint(x, y, UI_BTN_B, v->at_root ? "Back to the MSX" : "Up a folder");
    if (!v->at_root) x = ui_hint(x, y, UI_BTN_FILES, "Back to the MSX");
    if (v->note || v->count) {
        char pos[24];
        const char *t = v->note;
        if (!t) {
            snprintf(pos, sizeof pos, "%d / %d", v->sel + 1, v->count);
            t = pos;
        }
        text_level_max(12);
        text_draw(&font_small, GFX_W - 24 - text_width(&font_small, t, -1), y + 18, t, RAMP_CHROME);
        text_level_max(15);
    }
}
