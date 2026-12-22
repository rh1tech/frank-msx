/*
 * frank-msx — what a file on the card is to an MSX, for the browser's
 * detail: a disk as Disk BASIC's FILES lists it, a tape's programs and what
 * loads each, a cartridge's size and header. Read with FatFs (on the
 * desktop, tools/host_render.c's stdio stand-in).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MSXI_COLS 40   /* SCREEN 0 */
#define MSXI_ROWS 24

typedef enum { MSXF_CART, MSXF_DISK, MSXF_TAPE, MSXF_OTHER } msxf_kind_t;

typedef struct {
    msxf_kind_t kind;
    /* the screen: the MSX's characters, a row's text (a cartridge has none) */
    char scr[MSXI_ROWS][MSXI_COLS + 1];
    int rows;
    char what[48];         /* "Disk, 720K", "Cartridge, 128K MegaROM" */
    char detail[80];       /* "12 files, 98K free" */
    char run[24];          /* what starts it: RUN"GAME, BLOAD"CAS:",R, or "" */
} msxinfo_t;

/* The file's kind by its name; the BIOS and the other system files, not
 * cartridges to choose, are MSXF_OTHER */
msxf_kind_t msxinfo_kind(const char *name);
bool msxinfo_system_file(const char *name);
/* path on the card, name its file name */
void msxinfo_read(const char *path, const char *name, msxinfo_t *out);
