/*
 * z80-core - data accesses of the C sources: a page of the host's, or a call
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef Z80_BUS_H
#define Z80_BUS_H

#include "z80_core.h"

#ifdef Z80_READ_TABLE
extern uint8_t *Z80_READ_TABLE[];
#endif
#ifdef Z80_WRITE_TABLE
extern uint8_t *Z80_WRITE_TABLE[];
#endif
static inline uint8_t rd(uint16_t a)
{
#ifdef Z80_READ_TABLE
    const uint8_t *const page = Z80_READ_TABLE[a >> Z80_PAGE_SHIFT];
    if (page) return page[a & ((1u << Z80_PAGE_SHIFT) - 1)];
#endif
    return Z80_READ(a);
}
static inline void wr(uint16_t a, uint8_t v)
{
#ifdef Z80_WRITE_TABLE
    uint8_t *const page = Z80_WRITE_TABLE[a >> Z80_PAGE_SHIFT];
    if (page) { page[a & ((1u << Z80_PAGE_SHIFT) - 1)] = v; return; }
#endif
    Z80_WRITE(a, v);
}

#endif /* Z80_BUS_H */
