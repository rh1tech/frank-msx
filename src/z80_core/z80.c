/*
 * z80-core - reset and interrupts, common to the C and the assembly cores
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stddef.h>
#include <string.h>
#include "z80_core.h"
#include "z80_bus.h"

#ifndef Z80_FAST
#define Z80_FAST
#endif

#define CHECK(field, offset) \
    _Static_assert(offsetof(z80_t, field) == (offset), "z80_layout.h: " #field)
CHECK(pc, Z80_AT_PC);           CHECK(sp, Z80_AT_SP);
CHECK(wz, Z80_AT_WZ);           CHECK(ix, Z80_AT_IX);
CHECK(iy, Z80_AT_IY);           CHECK(af, Z80_AT_AF);
CHECK(bc, Z80_AT_BC);           CHECK(de, Z80_AT_DE);
CHECK(hl, Z80_AT_HL);           CHECK(af_alt, Z80_AT_AF_ALT);
CHECK(bc_alt, Z80_AT_BC_ALT);   CHECK(de_alt, Z80_AT_DE_ALT);
CHECK(hl_alt, Z80_AT_HL_ALT);   CHECK(i, Z80_AT_I);
CHECK(r, Z80_AT_R);             CHECK(im, Z80_AT_IM);
CHECK(state, Z80_AT_STATE);     CHECK(q, Z80_AT_Q);
CHECK(irq_once, Z80_AT_IRQ_ONCE);
CHECK(irq, Z80_AT_IRQ);
CHECK(left, Z80_AT_LEFT);       CHECK(hold, Z80_AT_HOLD);
CHECK(tail, Z80_AT_TAIL);

void z80_core_reset(z80_t *z)
{
    const uint8_t irq_once = z->irq_once;
    void *const user = z->user;

    memset(z, 0, sizeof *z);
    z->af.w = z->sp.w = 0xFFFF;
    z->irq_once = irq_once;
    z->user = user;
}

/* The address IM 0 and IM 1 go to. IM 0 executes what is on the bus; only
 * the RSTs are supported, which is what peripherals of the time supplied. */
static uint16_t fixed_target(const z80_t *z, uint8_t bus)
{
    const int is_rst = (bus | 0x38) == 0xFF;
    return (z->im == 0 && is_rst) ? (bus & 0x38) : 0x38;
}

Z80_FAST int z80_core_accept(z80_t *z, uint16_t request)
{
    const uint16_t top = z->sp.w;
    uint16_t target;
    int cycles;

    if (request & Z80_IRQ_NMI) {
        z->state &= Z80_IFF2;               /* kept for RETN */
        target = 0x66;
        cycles = Z80_ALIGN4 ? 16 : 11;
    } else if ((request & Z80_IRQ_LINE) && (z->state & Z80_IFF1)) {
        const uint8_t bus = (uint8_t)request;

        z->state = 0;
        if (z->im == 2) {
            uint16_t entry = (uint16_t)((z->i << 8) | bus);
            target = rd(entry);
            entry++;
            target |= (uint16_t)(rd(entry) << 8);
            cycles = Z80_ALIGN4 ? 24 : 19;
        } else {
            target = fixed_target(z, bus);
            cycles = Z80_ALIGN4 ? 16 : 13;
        }
    } else {
        return 0;
    }

    wr((uint16_t)(top - 1), z->pc.hi);
    wr((uint16_t)(top - 2), z->pc.lo);
    z->sp.w = (uint16_t)(top - 2);
    z->pc.w = z->wz.w = target;
    z->r ^= (uint8_t)((z->r ^ (z->r + 1)) & 0x7F);  /* the acknowledge is an M1 */
    z->q = 0;
    return cycles + Z80_M1_WAIT;
}
