/*
 * z80-core - Z80 CPU emulation
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef Z80_CORE_H
#define Z80_CORE_H

#include <stdint.h>
#include "z80_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 16-bit register and its two halves */
typedef union {
    uint16_t w;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    struct { uint8_t hi, lo; };
#else
    struct { uint8_t lo, hi; };
#endif
} z80_pair;

/*
 * The registers are up to date between calls of z80_core_run() and inside
 * z80_hook(). Inside the read/write/in/out callbacks they are not: the
 * assembly core has them in ARM registers. `irq` is always live, and a
 * callback may set or clear it. With Z80_PAGE_TABLE, a change from anywhere
 * else is seen after the next instruction that uses memory or a port.
 */
typedef struct z80 {
    z80_pair pc, sp;
    z80_pair wz;            /* the internal address register, "MEMPTR" */
    z80_pair ix, iy;
    z80_pair af, bc, de, hl;
    z80_pair af_alt, bc_alt, de_alt, hl_alt;
    uint8_t  i, r;
    uint8_t  im;            /* interrupt mode 0, 1, 2 */
    uint8_t  state;         /* Z80_IFF1, Z80_IFF2, Z80_SHIELD, Z80_HALTED */
    uint8_t  q;             /* 1: the last instruction has written F */
    uint8_t  irq_once;      /* 1: accepting an interrupt clears irq */
    uint16_t irq;           /* Z80_IRQ_NONE, Z80_IRQ(bus) or Z80_IRQ_NMI */
    int32_t  left;          /* with Z80_LIVE, inside the callbacks */
    int32_t  hold;
    int32_t  tail;          /* with Z80_ALIGN4 2 */
    void    *user;          /* the host's */
} z80_t;

/* A maskable interrupt whose device puts this byte on the data bus:
 * 0xFF where nothing drives it */
#define Z80_IRQ(bus) (Z80_IRQ_LINE | ((bus) & 0xFF))

/* Power-on state. irq_once and user are the host's and stay. */
void z80_core_reset(z80_t *z);

/*
 * Run for at least `cycles` T-states. Returns the budget left: zero, or
 * below zero by what the last instruction overran.
 *
 * A pending irq is accepted before any instruction except the one after EI.
 * A maskable one acts as the level of the INT line: it stays until the host
 * clears it, unless irq_once is 1. An NMI is cleared when accepted.
 */
int z80_core_run(z80_t *z, int cycles);

/*
 * Accept an interrupt here and now, if the CPU allows it. Returns the
 * T-states spent, 0 if it was masked. Does not look at z->irq.
 */
int z80_core_accept(z80_t *z, uint16_t request);

/* ---- Provided by the host (other names: see z80_layout.h) -------------- */
uint8_t Z80_READ(uint16_t addr);
void    Z80_WRITE(uint16_t addr, uint8_t value);
#if Z80_ALIGN4 == 2
uint8_t Z80_IN(uint16_t port, int at);
void    Z80_OUT(uint16_t port, uint8_t value, int at);
#else
uint8_t Z80_IN(uint16_t port);
void    Z80_OUT(uint16_t port, uint8_t value);
#endif
#if Z80_LIVE
uint8_t Z80_FETCH(uint16_t addr);
uint8_t Z80_OPERAND(uint16_t addr);
void    Z80_IFF(z80_t *z);
int     Z80_ACCEPT(z80_t *z, uint16_t request);
#endif
#ifdef Z80_HOOK_OPCODE
void    Z80_HOOK(z80_t *z);         /* pc is past the opcode */
#endif

#ifdef __cplusplus
}
#endif

#endif /* Z80_CORE_H */
