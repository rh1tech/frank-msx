/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Z80Core.c — z80-core in place of fMSX's Z80.c, with its interface (Z80.h).
 *
 * The registers live in z80-core's structure. fMSX's (CPU) has them only
 * while a BIOS patch runs, and for a saved state: Z80Store(), Z80Load().
 */
#include <stddef.h>
#include <string.h>

#include "Z80.h"
#include "fmsx_fast.h"
#include "z80_core.h"

/* MSX.c: the memory map in use */
extern byte *RAM[8];
extern byte EnWrite[4], PSL[4], SSL[4];
extern int ScanLine;

#define PAGES 128                   /* of 512 bytes */
uint8_t *z80_code_page[PAGES], *z80_read_page[PAGES], *z80_write_page[PAGES];

static z80_t z;

/* The core with the MSX's wait state on every opcode fetch (z80_wait.S) */
int z80_core_run_wait(z80_t *c, int cycles);
int z80_core_accept_wait(z80_t *c, uint16_t request);
static int with_wait;

void Z80Wait(int on) { with_wait = on; }

FMSX_FAST int z80_core_accept_wait(z80_t *c, uint16_t request) {
    const int spent = z80_core_accept(c, request);
    return spent ? spent + 1 : 0;       /* the acknowledge is an M1 cycle too */
}

/* The tables from RAM[], the 8 KB pages that have changed. The last 512 bytes
 * of the address space (FFFFh, the secondary slots) and of the disk ROM's
 * pages (7F80h.., BFF8h..: its controller) keep their calls. */
FMSX_FAST void Z80Map(void) {
    static struct { byte *p; byte how; } is[8];
    for (int i = 0; i < 8; i++) {
        const int q = i >> 1;
        const byte disk = PSL[q] == 3 && SSL[q] == 1;
        const byte how = (byte)(1 | (EnWrite[q] ? 2 : 0) | (disk ? 4 : 0));
        byte *p = RAM[i];
        if (is[i].p == p && is[i].how == how) continue;
        is[i].p = p;
        is[i].how = how;
        for (int k = i * 16; k < i * 16 + 16; k++, p += 512) {
            z80_code_page[k] = z80_read_page[k] = p;
            z80_write_page[k] = how & 2 ? p : 0;
        }
        if (i == 7 || (disk && (i & 1))) z80_read_page[i * 16 + 15] = z80_write_page[i * 16 + 15] = 0;
    }
}

/* the INT line, from SetIRQ() */
FMSX_FAST void Z80Line(word Request) { z.irq = Request == INT_NONE ? Z80_IRQ_NONE : Z80_IRQ(Request); }

FMSX_FAST void Z80Store(Z80 *R) {
    R->AF.W = z.af.w;  R->BC.W = z.bc.w;  R->DE.W = z.de.w;  R->HL.W = z.hl.w;
    R->AF1.W = z.af_alt.w;  R->BC1.W = z.bc_alt.w;  R->DE1.W = z.de_alt.w;  R->HL1.W = z.hl_alt.w;
    R->IX.W = z.ix.w;  R->IY.W = z.iy.w;  R->SP.W = z.sp.w;
    R->I = z.i;
    R->R = z.r;
    /* fMSX's PC stays at the HALT, z80-core's is past it */
    R->PC.W = (word)(z.pc.w - (z.state & Z80_HALTED ? 1 : 0));
    R->IFF = (byte)((z.state & Z80_IFF1 ? IFF_1 : 0) | (z.state & Z80_IFF2 ? IFF_2 : 0) |
                    (z.state & Z80_HALTED ? IFF_HALT : 0) |
                    (z.im == 1 ? IFF_IM1 : z.im == 2 ? IFF_IM2 : 0));
}

FMSX_FAST void Z80Load(const Z80 *R) {
    z.af.w = R->AF.W;  z.bc.w = R->BC.W;  z.de.w = R->DE.W;  z.hl.w = R->HL.W;
    z.af_alt.w = R->AF1.W;  z.bc_alt.w = R->BC1.W;  z.de_alt.w = R->DE1.W;  z.hl_alt.w = R->HL1.W;
    z.ix.w = R->IX.W;  z.iy.w = R->IY.W;  z.sp.w = R->SP.W;
    z.i = R->I;
    z.r = R->R;
    z.pc.w = (word)(R->PC.W + (R->IFF & IFF_HALT ? 1 : 0));
    /* IFF_EI: a state saved by fMSX's own core right after EI */
    z.state = (uint8_t)((R->IFF & (IFF_1 | IFF_EI) ? Z80_IFF1 : 0) | (R->IFF & IFF_2 ? Z80_IFF2 : 0) |
                        (R->IFF & IFF_HALT ? Z80_HALTED : 0));
    z.im = R->IFF & IFF_IM2 ? 2 : R->IFF & IFF_IM1 ? 1 : 0;
}

/* ED FE: a BIOS routine replaced by fMSX's (Patch.c) */
void z80_patch(z80_t *c) {
    extern Z80 CPU;
    (void)c;
    Z80Store(&CPU);
    PatchZ80(&CPU);
    Z80Load(&CPU);
    Z80Map();
}

void ResetZ80(Z80 *R) {
    z80_core_reset(&z);
    memset(R, 0, offsetof(Z80, IPeriod));
    R->SP.W = 0xF000;                    /* as fMSX's */
    R->ICount = R->IPeriod;
    R->IRequest = INT_NONE;
    R->IBackup = 0;
    Z80Load(R);
    /* the slots are the reset machine's: RunZ80() looks at line 192 only, and a
     * reset makes the line 0. With the old ones a reset in the middle of the
     * BIOS's start-up (another slot at 0000h) ran from there, into nothing */
    Z80Map();
}

FMSX_FAST word RunZ80(Z80 *R) {
    int left = R->ICount;
    Z80Map();
    for (;;) {
        left = with_wait ? z80_core_run_wait(&z, left) : z80_core_run(&z, left);
        const word request = LoopZ80(R);
        left += R->IPeriod;
        Z80Line(R->IRequest);
        /* the menus, a reset and a loaded state come from its line 192 */
        if (ScanLine == 192) Z80Map();
        if (request == INT_QUIT) {
            R->ICount = left;
            Z80Store(R);
            return R->PC.W;
        }
    }
}
