/*
 * frank-msx — what a file on the card is to an MSX (see msxinfo.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "msxinfo.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "ui_hal.h"

/* fMSX's and the MSX's own files in /MSX */
static const char *const system_files[] = {
    "MSX.ROM", "MSX2.ROM", "MSX2EXT.ROM", "MSX2P.ROM", "MSX2PEXT.ROM", "DISK.ROM", "KANJI.ROM", "RS232.ROM",
    "FMPAC.ROM", "FMPAC16.ROM", "PAINTER.ROM", "MSXDOS2.ROM", "GMASTER.ROM", "GMASTER2.ROM", "CMOS.ROM",
    "CARTS.SHA", "DEFAULT.FNT", "DEFAULT.STA",
};

bool msxinfo_system_file(const char *name) {
    for (unsigned i = 0; i < sizeof system_files / sizeof system_files[0]; i++)
        if (!strcasecmp(name, system_files[i])) return true;
    return false;
}

msxf_kind_t msxinfo_kind(const char *name) {
    static const struct {
        const char *ext;
        msxf_kind_t kind;
    } exts[] = {{".rom", MSXF_CART}, {".mx1", MSXF_CART}, {".mx2", MSXF_CART}, {".col", MSXF_CART}, {".ri", MSXF_CART},
                {".dsk", MSXF_DISK}, {".dsr", MSXF_DISK}, {".cas", MSXF_TAPE}};
    const char *e = strrchr(name, '.');
    if (!e || msxinfo_system_file(name)) return MSXF_OTHER;
    for (unsigned i = 0; i < sizeof exts / sizeof exts[0]; i++)
        if (!strcasecmp(e, exts[i].ext)) return exts[i].kind;
    return MSXF_OTHER;
}

static msxinfo_t *S;

static void line(const char *s) {
    if (S->rows < MSXI_ROWS) snprintf(S->scr[S->rows++], MSXI_COLS + 1, "%s", s);
}

static bool read_at(FIL *f, uint32_t off, void *buf, unsigned n) {
    UINT got = 0;
    return f_lseek(f, off) == FR_OK && f_read(f, buf, n, &got) == FR_OK && got == n;
}

static unsigned le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

/* ---- disks ---- */

typedef struct {
    unsigned per_cluster, reserved, fats, root, sectors, per_fat;
} fat_t;

/* The disk's layout from its boot sector; the two the MSX has (its first
 * disks have none there) by the size otherwise */
static void layout(FIL *f, uint32_t size, fat_t *l) {
    uint8_t b[32];
    if (read_at(f, 0, b, sizeof b)) {
        *l = (fat_t){b[13], le16(b + 14), b[16], le16(b + 17), le16(b + 19), le16(b + 22)};
        if (le16(b + 11) == 512 && (l->per_cluster == 1 || l->per_cluster == 2 || l->per_cluster == 4) && l->reserved == 1
            && (l->fats == 1 || l->fats == 2) && l->root >= 16 && l->root <= 512 && l->per_fat >= 1 && l->per_fat <= 9
            && l->sectors >= 320 && l->sectors <= 2880)
            return;
    }
    if (size >= 720u * 1024) *l = (fat_t){2, 1, 2, 112, 1440, 3};
    else *l = (fat_t){2, 1, 2, 112, 720, 2};
}

static void read_disk(FIL *f, uint32_t size) {
    static uint8_t buf[9 * 512] UI_PSRAM_BSS;
    fat_t l;
    layout(f, size, &l);
    snprintf(S->what, sizeof S->what, "Disk, %uK", l.sectors / 2);
    const bool fat = read_at(f, 512, buf, l.per_fat * 512) && buf[0] >= 0xF8 && buf[1] == 0xFF && buf[2] == 0xFF;
    if (!fat) {
        /* no FAT: a game's own format, its boot sector starts it */
        snprintf(S->detail, sizeof S->detail, "no files: it starts by itself");
        line("Ok");
        line("files");
        line("Disk I/O error");
        line("Ok");
        return;
    }
    const unsigned data = l.reserved + l.fats * l.per_fat + (l.root + 15) / 16;
    const unsigned clusters = (l.sectors - data) / l.per_cluster;
    unsigned nfree = 0;
    for (unsigned c = 2; c < clusters + 2; c++) {
        const unsigned o = c * 3 / 2;
        if (o + 1 >= l.per_fat * 512) break;
        const unsigned v = c & 1 ? le16(buf + o) >> 4 : le16(buf + o) & 0xFFF;
        nfree += v == 0;
    }
    const unsigned freek = nfree * l.per_cluster / 2;

    line("Ok");
    line("files");
    char row[MSXI_COLS + 1] = "", bas[9] = "";
    int files = 0, nbas = 0, cols = 0;
    bool autoexec = false, dos = false;
    const uint32_t root = (l.reserved + l.fats * l.per_fat) * 512u;
    for (unsigned e = 0; e < l.root; e++) {
        if (!(e & 15) && !read_at(f, root + e * 32, buf, 512)) break;
        const uint8_t *d = buf + (e & 15) * 32;
        if (!d[0]) break;
        if (d[0] == 0xE5 || d[11] & 0x1A) continue;   /* deleted; hidden, a volume's name, a folder */
        char nm[13];
        bool ok = true;
        for (int k = 0; k < 11; k++) ok &= d[k] >= 0x20 && d[k] != 0x7F;
        if (!ok) continue;
        snprintf(nm, sizeof nm, "%.8s%c%.3s", (const char *)d, d[8] == ' ' ? ' ' : '.', (const char *)d + 8);
        files++;
        autoexec |= !strcmp(nm, "AUTOEXEC.BAS") || !strcmp(nm, "AUTOEXEC.BAT");
        dos |= !strcmp(nm, "MSXDOS  .SYS");
        if (!strcmp(nm + 8, ".BAS")) {
            if (!nbas++) snprintf(bas, sizeof bas, "%.8s", nm);
        }
        if (S->rows >= MSXI_ROWS - 3) continue;
        snprintf(row + strlen(row), sizeof row - strlen(row), "%s%s", cols ? " " : "", nm);
        if (++cols == 3) {
            line(row);
            row[0] = 0, cols = 0;
        }
    }
    if (cols) line(row);
    if (!files) line("File not found");
    line("Ok");
    for (char *p = bas + strlen(bas); p > bas && p[-1] == ' ';) *--p = 0;
    if (!autoexec && !dos && nbas == 1) snprintf(S->run, sizeof S->run, "RUN\"%s", bas);
    snprintf(S->detail, sizeof S->detail, "%d file%s, %uK free%s", files, files == 1 ? "" : "s", freek,
             dos ? ": MSX-DOS starts" : autoexec ? ": it starts by itself" : "");
}

/* ---- tapes ---- */

#define TAPE_SCAN (512u * 1024)   /* so much of a tape is looked through */

static void read_tape(FIL *f, uint32_t size) {
    static const uint8_t mark[8] = {0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74};
    static uint8_t buf[4096 + 32] UI_PSRAM_BSS;
    snprintf(S->what, sizeof S->what, "Cassette");
    line("Ok");
    int found = 0;
    const uint32_t end = size < TAPE_SCAN ? size : TAPE_SCAN;
    /* a header block: the mark at a multiple of 8, ten bytes of the file's
     * kind, its six-letter name */
    for (uint32_t off = 0; off < end; off += 4096) {
        UINT got = 0;
        if (f_lseek(f, off) != FR_OK || f_read(f, buf, sizeof buf, &got) != FR_OK) break;
        for (uint32_t i = 0; i < 4096 && i + 24 <= got; i += 8) {
            if (memcmp(buf + i, mark, 8)) continue;
            const uint8_t k = buf[i + 8];
            if (k != 0xD3 && k != 0xD0 && k != 0xEA) continue;
            bool head = true;
            for (int j = 1; j < 10; j++) head &= buf[i + 8 + j] == k;
            if (!head) continue;
            char nm[7], ln[32];
            for (int j = 0; j < 6; j++) nm[j] = (char)(buf[i + 18 + j] >= 0x20 && buf[i + 18 + j] != 0x7F ? buf[i + 18 + j] : ' ');
            nm[6] = 0;
            if (!found++) {   /* the first: what the MSX is told to load the tape */
                const char *run = k == 0xD3 ? "CLOAD" : k == 0xD0 ? "BLOAD\"CAS:\",R" : "RUN\"CAS:\"";
                snprintf(S->run, sizeof S->run, "%s", run);
                snprintf(ln, sizeof ln, "%c%s", run[0] | 0x20, run + 1);
                for (char *p = ln; *p; p++)
                    if (*p >= 'A' && *p <= 'Z') *p |= 0x20;
                line(ln);
            }
            snprintf(ln, sizeof ln, "Found:%s", nm);
            line(ln);
        }
        if (got < sizeof buf) break;
    }
    if (!found) line("Device I/O error");
    snprintf(S->detail, sizeof S->detail, found ? "%d program%s on it" : "no program's header on it", found, found == 1 ? "" : "s");
    if (found && !strcmp(S->run, "CLOAD")) snprintf(S->run, sizeof S->run, "CLOAD, RUN");
}

/* ---- cartridges ---- */

static void read_cart(FIL *f, uint32_t size) {
    uint8_t h[16];
    const unsigned k = (unsigned)((size + 1023) / 1024);
    snprintf(S->what, sizeof S->what, "Cartridge, %uK%s", k, k > 64 ? " MegaROM" : "");
    bool ab = read_at(f, 0, h, sizeof h) && h[0] == 'A' && h[1] == 'B';
    if (!ab) ab = read_at(f, 0x4000, h, sizeof h) && h[0] == 'A' && h[1] == 'B';   /* its page 1 is the second 16K */
    if (!ab) snprintf(S->detail, sizeof S->detail, "no cartridge header at its start");
    else if (k > 64) snprintf(S->detail, sizeof S->detail, "its mapper is found when it goes in");
    else if (!le16(h + 2) && le16(h + 8)) snprintf(S->detail, sizeof S->detail, "a BASIC program");
    else snprintf(S->detail, sizeof S->detail, "starts at &H%04X", le16(h + 2));
}

void msxinfo_read(const char *path, const char *name, msxinfo_t *out) {
    memset(out, 0, sizeof *out);
    S = out;
    out->kind = msxinfo_kind(name);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        out->kind = MSXF_DISK;   /* a screen to say it on */
        line("File not found");
        return;
    }
    const uint32_t size = (uint32_t)f_size(&f);
    switch (out->kind) {
    case MSXF_DISK: read_disk(&f, size); break;
    case MSXF_TAPE: read_tape(&f, size); break;
    case MSXF_CART: read_cart(&f, size); break;
    default: break;
    }
    f_close(&f);
}
