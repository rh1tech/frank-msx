#
# frank-msx — fMSX for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-msx
# SPDX-License-Identifier: GPL-3.0-or-later
#

cmake_minimum_required(VERSION 3.19)

# Any frank-sdk board with video: M1 M2 PB NA NB FZ FN Z0 OP AF OL
set(FRANK_BOARD "M2" CACHE STRING "frank-sdk board ID")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(FRANK_BOARD STREQUAL "PC")   # Olimex PICO-PC: frank-sdk's OP since PC went to another board
    set(FRANK_BOARD OP CACHE STRING "frank-sdk board ID" FORCE)
endif()
# The USB ports (frank-apple's choice). Where the native port is the only USB
# host (M1, M2, PB, OP, NA, NB, OL) it stays the keyboard and gamepad host: no
# console on M1/M2/PB/OP (their UART pins are the PS/2 mouse's), the UART on
# NA/NB/OL. -DFRANK_CONSOLE=usb gives a bench build (no USB input then).
# Z0, FN, FZ, AF keep frank-sdk's choice: the console on the native port,
# the keyboard on PIO-USB.
if(NOT DEFINED FRANK_CONSOLE)
    if(FRANK_BOARD MATCHES "^(M1|M2|PB|OP)$")
        set(FRANK_CONSOLE none CACHE STRING "Console: usb, uart or none")
    elseif(FRANK_BOARD MATCHES "^(NA|NB|TW|OL)$")
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(M1|M2|PB|OP|NA|NB|TW|OL)$")
    if(FRANK_CONSOLE STREQUAL "usb")
        set(FRANK_USB_HOST none CACHE STRING "USB host: native, pio or none")
    else()
        set(FRANK_USB_HOST native CACHE STRING "USB host: native, pio or none")
    endif()
endif()
set(FRANK_VIDEO_OUT "hdmi" CACHE STRING "Video output: hdmi, vga, composite or cvbs")
set(MSX_CPU_MHZ "504" CACHE STRING "CPU clock in MHz: 504 or 378")
if(FRANK_VIDEO_OUT STREQUAL "cvbs")
    # the one-pin composite (PB): 315 exact; 444 and 501 within 1.1 kHz on
    # the subcarrier (frank-sdk cvbs.c)
    set(MSX_CPU_MHZ 501)
    set(FRANK_CPU_MHZ ${MSX_CPU_MHZ})   # or frank-sdk sets its own 315
endif()
# frank-sdk encodes composite on core 1 at 504 MHz only (docs/gotchas/composite-504-only.md)
if(FRANK_VIDEO_OUT STREQUAL "composite" AND MSX_CPU_MHZ LESS 504)
    message(STATUS "frank-msx: composite runs at 504 MHz")
    set(MSX_CPU_MHZ 504)
endif()
if(MSX_CPU_MHZ GREATER_EQUAL 500)   # 504, and the one-pin composite's 501
    set(MSX_VREG VREG_VOLTAGE_1_65)
elseif(MSX_CPU_MHZ GREATER_EQUAL 378)
    set(MSX_VREG VREG_VOLTAGE_1_50)
else()
    message(FATAL_ERROR "frank-msx: MSX_CPU_MHZ is 378 at least")
endif()

# MSX model at the first start (later ones take /MSX/msx.ini): 1 = MSX1,
# 2 = MSX2, 3 = MSX2+
set(MSX_MODEL "3" CACHE STRING "MSX model to emulate (1, 2, or 3)")

include(frank-sdk/cmake/board.cmake)
if(FRANK_BOARD_VIDEO_BACKEND STREQUAL "")
    message(FATAL_ERROR "frank-msx: ${FRANK_BOARD} has no video output")
endif()
include(frank-sdk/pico_sdk_import.cmake)
project(frank-msx C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
add_subdirectory(frank-sdk)

# Version string from version.txt ("MAJOR MINOR" -> "MAJOR.MINOR")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" FRANK_MSX_VERSION_RAW)
string(STRIP "${FRANK_MSX_VERSION_RAW}" FRANK_MSX_VERSION_RAW)
string(REPLACE " " "." FRANK_MSX_VERSION_STR "${FRANK_MSX_VERSION_RAW}")

# fMSX core (portable C)
set(FMSX_CORE
    src/fMSX/MSX.c
    src/fMSX/V9938.c
    src/fMSX/Patch.c
    src/fMSX/I8251.c
)
# The Z80: z80-core (src/z80_core), in assembly, or fMSX's own
set(MSX_Z80 "CORE" CACHE STRING "Z80: CORE (z80-core) or FMSX")
if(MSX_Z80 STREQUAL "CORE")
    list(APPEND FMSX_CORE src/Z80/Z80Core.c src/z80_core/z80.c src/z80_core/z80_run_m33.S src/Z80/z80_wait.S)
elseif(MSX_Z80 STREQUAL "FMSX")
    list(APPEND FMSX_CORE src/Z80/Z80.c)
else()
    message(FATAL_ERROR "MSX_Z80: CORE or FMSX")
endif()

# Minimal EMULib: chip emulations, SHA1, MCF and Sound (InitSound etc.).
# The host audio functions (InitAudio, WriteAudio...) live in src/Pico.
set(EMULIB_SRC
    src/EMULib/AY8910.c
    src/EMULib/YM2413.c
    src/EMULib/SCC.c
    src/EMULib/I8255.c
    src/EMULib/WD1793.c
    src/EMULib/FDIDisk.c
    src/EMULib/Floppy.c
    src/EMULib/SHA1.c
    src/EMULib/MCF.c
    src/EMULib/Sound.c
)

# The RP2350 platform layer: replaces fMSX.c, Unix.c, Console.c, NetPlay.c
set(PICO_PORT
    src/Pico/main.c
    src/Pico/platform.c
    src/Pico/msx_video.c
    src/Pico/msx_text.c
    src/Pico/msx_bios.c
    src/Pico/pico_fatfs_io.c
    src/Pico/ui_font.c
    src/Pico/msx_loader.c
    src/Pico/msx_ui.c
    src/Pico/msx_settings.c
    src/Pico/msx_state.c
    src/Pico/msx_boot.c
    src/Pico/msx_tape.c
    src/Pico/msx_flashrom.c
    # the menus (src/ui/, frank-build's, frank-idtech1's, frank-c64's,
    # frank-cpc's and frank-micro's, in the MSX's look): the welcome screen,
    # the file browser, the menu over the paused MSX, the settings; their
    # screen the emulator's SRAM (msx_mem.c). Without PSRAM the old SCREEN 0
    # menus (msx_ui.c).
    src/Pico/msx_mem.c
    src/Pico/msx_menu.c
    src/Pico/ui_hal_pico.c
    src/ui/gfx.c
    src/ui/palette.c
    src/ui/fonts.c
    src/ui/pixfont.c
    src/ui/theme.c
    src/ui/ui_core.c
    src/ui/msxinfo.c
    src/ui/browser_view.c
    src/ui/browser.c
    src/ui/settings_ui.c
    src/ui/ingame.c
    src/ui/welcome.c
)

add_executable(frank-msx ${FMSX_CORE} ${EMULIB_SRC} ${PICO_PORT})
# its row functions run from SRAM: no loops turned into calls of flash's memset
set_source_files_properties(src/Pico/msx_video.c PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")

# the CRT look: frank-sdk's, on HSTX HDMI only
set(MSX_CRT 0)
if(FRANK_VIDEO_OUT STREQUAL "hdmi" AND NOT FRANK_HDMI_BACKEND MATCHES "pio|murm" AND NOT FRANK_BOARD_VIDEO_BACKEND STREQUAL "pio")
    set(MSX_CRT 1)
endif()

target_include_directories(frank-msx PRIVATE
    src src/fMSX src/Z80 src/EMULib src/Pico src/ui src/z80_core
)
if(MSX_Z80 STREQUAL "CORE")
    target_compile_definitions(frank-msx PRIVATE MSX_Z80_CORE=1 Z80_CONFIG_H="z80_config.h")
endif()
target_compile_definitions(frank-msx PRIVATE
    FRANK_CPU_MHZ=${MSX_CPU_MHZ} FRANK_VREG=${MSX_VREG}
    FRANK_MSX_VERSION="${FRANK_MSX_VERSION_STR}"
    MSX_BOARD_ID="${FRANK_BOARD}"
    # the menus are 640x480 (frank-sdk's line buffers that wide, no wider);
    # the CRT look on HSTX HDMI (7 KB of tables)
    FRANK_VIDEO_MAX_W=640
    FRANK_VIDEO_CRT=${MSX_CRT}
    # fMSX / EMULib configuration
    LSB_FIRST=1
    BPP8=1
    BPS16=1                 # 16-bit signed audio samples
    NARROW=1                # no WideScreen buffer (saves RAM)
    # AY(6) + SCC(5) + OPLL(9) = 20 sound channels. Default SND_CHANNELS
    # is 16 (= MIDI_CHANNELS), which would silently truncate OPLL.
    SND_CHANNELS=20
    MIDI_CHANNELS=20
    FRANK_MSX_PSRAM=1             # MSX RAM, VRAM and cartridges in PSRAM
    FRANK_MSX_MODEL=${MSX_MODEL}
    FRANK_MSX_SOFT_LIMITER=1      # 4:1 soft-knee limiter in place of hard int16 clamp
)
# The sound ring, HDMI's too: 2048 frames (46 ms). The emulation is paced by
# it and starts a frame when a frame's sound fits (882 frames at 50 Hz), so
# the 1024 frames of frank-sdk's HDMI default would leave 3 ms of margin.
target_compile_definitions(frank-msx PRIVATE FRANK_AUDIO_RING=2048 FRANK_HDMI_AUDIO_RING=2048)
target_compile_options(frank-msx PRIVATE
    -O2
    -ffunction-sections -fdata-sections
    -fno-strict-aliasing
    -Wno-unused-parameter
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-unused-but-set-variable
    -Wno-sign-compare
    -Wno-missing-braces
    -Wno-implicit-fallthrough
    $<$<COMPILE_LANGUAGE:C>:-Wno-pointer-sign>
)
target_link_libraries(frank-msx
    frank_video frank_audio frank_storage frank_input
    pico_stdlib pico_multicore hardware_dma hardware_pio hardware_flash
)
frank_firmware(frank-msx NAME frank-msx)
# fMSX's hot code on its own, lent to the menus' screen (src/Pico/msx_mem.c)
frank_linker_fragments(frank-msx ${CMAKE_CURRENT_LIST_DIR}/ld)
