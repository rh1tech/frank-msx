/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * z80_config.h — z80-core's options (Z80_CONFIG_H; the assembler reads it too).
 *
 * Pages of 512 bytes: the last one of the address space, which has the slot
 * register at FFFFh, is the only one of the RAM that takes a call.
 */
#ifndef FRANK_Z80_CONFIG_H
#define FRANK_Z80_CONFIG_H

#define Z80_PAGE_SHIFT  9
#define Z80_PAGE_TABLE  z80_code_page
#define Z80_READ_TABLE  z80_read_page
#define Z80_WRITE_TABLE z80_write_page
#define Z80_READ        RdZ80
#define Z80_WRITE       WrZ80
#define Z80_IN          InZ80
#define Z80_OUT         OutZ80
#define Z80_HOOK        z80_patch
#define Z80_HOOK_OPCODE 0xFE        /* fMSX's BIOS patches: ED FE */
#ifndef Z80_M1_WAIT
#define Z80_M1_WAIT     0           /* as fMSX counts; z80_wait.S has 1, as a real MSX */
#endif
/* SRAM, lent to the menus with the rest of the hot code (msx_mem.c) */
#define Z80_ASM_SECTION .emu_text.z80
#define Z80_FAST        __attribute__((section(".emu_text.z80c")))

#endif
