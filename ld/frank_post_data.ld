/* frank-msx: frank-sdk's frank_post_data.ld (after .data and .tdata, loaded
 * from flash with them by crt0): fMSX's hot code (FMSX_FAST: the Z80, the
 * memory and I/O handlers, the line renderers, the VDP's engines) in SRAM,
 * on its own, as it is lent to the menus' 640x480 screen while they are
 * shown and loaded again from its copy in flash afterwards
 * (src/Pico/msx_mem.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
    .emu_text : ALIGN(4) SUBALIGN(4) {   /* no gap that flash does not have: crt0 copies .data and this in one go */
        . = ALIGN(4);
        __emu_text_start__ = .;
        *(.emu_text*)
        . = ALIGN(4);
        __emu_text_end__ = .;
    } > RAM AT> FLASH
    __emu_text_load__ = LOADADDR(.emu_text);
