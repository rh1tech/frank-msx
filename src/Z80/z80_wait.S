/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * z80_wait.S — z80-core a second time, with the MSX's wait state on every
 * opcode fetch, for the F12 setting (Z80Core.c).
 */
#define Z80_M1_WAIT  1
#define Z80_RUN_NAME z80_core_run_wait
#define Z80_ACCEPT   z80_core_accept_wait
#include "../z80_core/z80_run_m33.S"
