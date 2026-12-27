<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# FRANK MSX

MSX, MSX2 and MSX2+ emulator for RP2350 boards, built with
[frank-sdk](https://github.com/rh1tech/frank-sdk). HDMI, VGA or composite
video, sound over HDMI or the board's DAC, cartridges, disks and tapes from an
SD card, a PS/2 or USB keyboard, mice and gamepads.

Based on [fMSX](https://fms.komkon.org/fMSX/) by Marat Fayzullin, ported to
RP2350 with the author's permission.

## Screenshots

<p align="center">
  <img src="screenshots/screenshot1.png" width="45%" alt="Welcome screen" />
  <img src="screenshots/screenshot2.png" width="45%" alt="F11, the file browser" />
</p>
<p align="center">
  <img src="screenshots/screenshot3.png" width="45%" alt="F12, the menu" />
  <img src="screenshots/screenshot4.png" width="45%" alt="The settings" />
</p>
<p align="center">
  <img src="screenshots/screenshot5.png" width="45%" alt="A game running" />
</p>

## Features

- MSX1, MSX2 and MSX2+: Z80, V9938/V9958 (SCREEN 0 to 12), up to 512 KB of RAM
  and 512 KB of VRAM, NTSC or PAL
- Two cartridge slots with MegaROM mappers (Konami, Konami SCC, ASCII8,
  ASCII16, Generic and more; auto-detected, or picked by hand), two floppy
  drives (`.dsk`), cassette `.cas` images
- Sound: AY-3-8910 PSG, Konami SCC, YM2413 (FMPAC / MSX-MUSIC)
- HDMI on every board, plain DVI for older monitors, VGA on M1, M2, PB
  and OP, composite on M2, composite on one pin on PB; the MSX border colour fills the screen around the picture
- Sound over HDMI, I2S, PWM or the board's codec, chosen in the F12 settings
  (Board, its DAC, by default: the `hdmi` image's picture is plain DVI,
  which every monitor shows, until the sound goes to HDMI; Del held at
  power-on brings DVI back and the sound to the board)
- Menus at 640x480 in 256 colours, in BASIC's blue with the MSX's own letters:
  a file browser that reads the cartridge, disk or tape before it goes in, a
  menu over the paused game, the settings. The welcome screen is an MSX turning
  in wireframe
- The look of a CRT: scanlines or an aperture grille (HSTX HDMI)
- Four save-state slots, settings kept on the card
- PS/2 and USB keyboards (with the Japanese MSX layout mapped to what a PC
  keyboard prints), PS/2 and USB mice, NES/SNES and USB gamepads

## Boards

| Board ID | Board | Video |
|---|---|---|
| `m2` | FRANK M2 / Murmulator 2.0 | HDMI, VGA, composite |
| `m1` | Murmulator 1.x with a Pico 2 | HDMI, VGA |
| `na`, `nb` | FRANK Next rev A, rev B | HDMI |
| `fz` | FRANK Z0 | HDMI |
| `fn` | FRANK Nano | HDMI |
| `z0` | Waveshare RP2350-PiZero | HDMI |
| `pb` | FRANK PGA rev B | HDMI, VGA, composite (one pin) |
| `op` | Olimex PICO-PC with a Pico 2 (`pc` before frank-sdk renamed it) | HDMI, VGA |
| `af` | Adafruit Fruit Jam | HDMI |
| `ol` | Olimex RP2350pc | HDMI |

Pin maps are in frank-sdk's [docs/boards](https://github.com/rh1tech/frank-sdk/tree/main/docs/boards).
On M1, M2, PB, OP, NA, NB and OL the native USB port is the keyboard and gamepad
host. On FZ, FN, Z0 and AF the keyboard goes on the PIO-USB port.

With 8 MB of PSRAM every model runs. Without PSRAM the emulator runs an MSX1
(64 KB RAM, 32 KB VRAM) from the RP2350's own memory: only `MSX.ROM` is
needed, cartridges are written to the board's flash and run from there (a
sector is rewritten only when it differs), `KANJI.ROM` is not loaded, and disk
images do not fit. The menus are then the earlier ones, drawn as the MSX's own
SCREEN 0 (see [Without PSRAM](#without-psram)).

## Installing

1. Download the UF2 for your board and video output from the
   [releases](https://github.com/rh1tech/frank-msx/releases). The files are
   named `frank_msx_<board>_<video>_<MHz>_<version>.uf2`. The video is `hdmi`,
   `dvi` (plain DVI for monitors that refuse HDMI; no sound over the cable),
   `vga`, `composite` (M2) or `cvbs` (PB's one-pin composite). All run
   at 504 MHz, `cvbs` at 501; 378 MHz is a setting.
2. Hold BOOTSEL, plug the board in and copy the UF2 to the RP2350 drive, or run
   `picotool load -f FILE.uf2`.
3. Format an SD card as FAT32 or exFAT and make a `/MSX` folder with the BIOS
   ROMs of the model you want:
   - MSX1: `MSX.ROM`
   - MSX2: `MSX2.ROM`, `MSX2EXT.ROM`
   - MSX2+: `MSX2P.ROM`, `MSX2PEXT.ROM`
   - optional: `DISK.ROM` (floppies), `FMPAC.ROM` (MSX-MUSIC), `KANJI.ROM`
4. Put software in `/MSX` too, subfolders are fine: `.rom`, `.mx1`, `.mx2`
   (cartridges), `.dsk` (disks), `.cas` (tapes).

The first start is an MSX2+ (PAL, 512 KB RAM, 512 KB VRAM); the model is
changed in the F12 settings. If the card, the `/MSX` folder or a BIOS ROM is
missing, the screen says which, as MSX BASIC would ("Disk offline", "File not
found"), and any key tries again.

## Using it

| Key | Action |
|---|---|
| F11 | File browser: cartridges, disks, tapes |
| F12 | The menu: save states, restart, settings |
| Ctrl+Alt+Del | Reset the MSX |
| F1–F5 | MSX F1–F5 |
| Home, End | HOME, SELECT |
| Page Up, Page Down | STOP, CODE (country) |
| Insert, Delete | INS, DEL |
| Alt | GRAPH |
| Caps Lock | CAPS |

The MSX stops while a menu is open. In the menus the arrows move, Enter picks,
Esc goes back, Page Up and Page Down scroll; held arrows repeat. The welcome
screen stays about eight seconds; any button skips it, and the settings can
switch it off.

**F11, the file browser.** The folder on the left; on the right the chosen
file: a cartridge with its name on the label and its size, a disk's `files`
listing and free space, a tape's programs and the command that loads it.
Enter (a pad's A) inserts it: a cartridge goes in slot A and the MSX restarts
with it; a disk goes in drive A and the MSX starts from it, the cartridges
taken out; a tape goes in the recorder, rewound. Insert (X) asks where:
cartridge slot A or B, drive A or B, a disk swapped in while the program runs.
Esc (B) goes up a folder, F11 (Start) back to the MSX, F12 to the menu; typing
a name's first letters finds it.

With drive A empty, inserting a tape restarts the MSX without its disk ROM,
as an MSX with a disk drive switched on with SHIFT held, so loaders that load
their next part without `CAS:` find the tape (Ctrl+Alt+Del with Shift held
does the same).

**F12, the menu**, over the paused MSX: resume, the file browser, save the
state, load a state (four slots, Left and Right choose; `/MSX/STATE`), restart
the MSX, the settings. A state loads with the cartridges it was saved with.

**The settings.** The categories on the left, their items on the right, changed
with Left and Right; all of it takes effect when the menu closes and is kept in
`/MSX/msx.ini`.

| Category | Settings |
|---|---|
| Machine | model, region, RAM, video RAM, MSX-MUSIC (the MSX restarts on leaving); M1 wait state: the processor waits a cycle on every opcode, as in a real MSX (off by default, as in fMSX) |
| Cartridges | what is in the slots, take out, the mapper for the next cartridge (Auto works for most) |
| Disks | what is in the drives, take out, a new blank disk, copy a drive to a `.dsk` or an `.fdi` |
| Tape | what is in the recorder, take out, rewind, turbo loaders (for the few games whose loaders bypass the BIOS) |
| Picture | colour, black and white, sepia, green or amber; the CRT look and how dark its lines; frame skip; all sprites (no 4-sprites-a-line limit); fixed font (`DEFAULT.FNT`) |
| Sound | output (Board, the default; HDMI; I2S DAC; PWM; the codec's outputs where there are), volume |
| Controls | what is on the joystick ports (joystick, mouse, mouse as a joystick), autofire |
| System | CPU clock, cheats, the welcome screen, the clocks running, the version |

A PAL MSX runs at 50 frames a second, an NTSC one at 60, timed by the sound
output's clock.

The CPU clock (378 or 504 MHz) is applied by restarting the board; the
clocks a build cannot run are skipped. If the board does not start at the new
clock, the next start goes back to the image's own clock.

Gamepads: the first pad is MSX joystick port A, the second port B; A and B are
the two fire buttons. Select+Start or Home opens the menu; in the menus the
D-pad moves, A picks and B goes back. A PS/2 or USB mouse is the MSX mouse on
port A when that port is set to Mouse.

### Without PSRAM

F11 opens a file manager with a row per slot (Cartridge A and B, Disk A and B,
Cassette, Save state, Load state), F12 the settings; machine settings take
effect with "Apply and reset the MSX". Ctrl+Alt+Del and the pads work as above.

### The menus' memory

Their 640x480 screen takes 300 KB of SRAM, more than is free while the MSX
runs. Its rows are the emulator's own SRAM instead: the three frames, the
cheats' tables and fMSX's fast code, and for the rest a block of the SRAM heap
for as long as the menus are shown. The data is put aside in PSRAM meanwhile
and the code loaded from flash again (`src/Pico/msx_mem.c`). On an output
without 640x480 (composite) the menus are halved onto its 320x240.
`tools/host_render.sh` renders them on the desktop (`SD=` a copy of the card).

## Building

Install CMake, the Arm GNU toolchain and the Pico SDK 2.x, and set
`PICO_SDK_PATH`. Clone with submodules:

```sh
git clone --recursive https://github.com/rh1tech/frank-msx
./build.sh                                  # M2, HDMI
./build.sh --board M1 --video vga
./build.sh --board NB
./build.sh --board M1 --video dvi --cpu 504
./build.sh --video composite                # M2 only, runs at 504 MHz
./build.sh --board PB --video cvbs          # one-pin composite, 501 MHz
./build.sh --model 1                        # an MSX1 at the first start
./build.sh --console usb --host none        # USB serial console, no USB keyboard
```

`./build.sh --help` lists the options. Each configuration builds in its own
folder under `build/`. `./release.sh` builds every board and output into
`release/`, named with the version in `version.txt`. `./flash.sh FILE.uf2`
loads an image with picotool.

A build with a console answers frank-sdk's bench commands and these:
`msx-perf` (frame timing), `msx-audio` (sound counters), `msx-key NAME` (a key
to the MSX or the menu), `msx-cart /MSX/GAME.ROM` and `msx-ls`.

## License

Copyright (c) 2026 Mikhail Matveev &lt;xtreme@rh1.tech&gt;

The frank-msx port and platform layer are licensed under the GNU General
Public License v3.0; see [LICENSE](LICENSE).

The fMSX emulator core, EMULib and the Z80 emulator in `src/fMSX/`,
`src/EMULib/` and `src/Z80/` are copyright Marat Fayzullin (1994–2021) and
keep their original [fMSX license](LICENSE.fMSX). Marat granted permission
for this RP2350 port in private correspondence; contact him directly for any
other redistribution.

The Z80 that runs is [z80-core](https://github.com/rh1tech/z80-core) (`src/z80_core/`, GPL-3.0-or-later), in assembly;
fMSX's own is a build option (`-DMSX_Z80=FMSX`), without the M1 wait state setting.

As an exception to the GPL, section 7: our code and z80-core may be combined
with fMSX, EMULib and its Z80 here, and the result may be distributed, each part
under its own licence. The firmware is free of charge and for non-commercial use.

Video, sound, storage and input come from
[frank-sdk](https://github.com/rh1tech/frank-sdk) (MIT; its third-party parts
keep their own licences, listed there).

## Acknowledgments

- Marat Fayzullin for fMSX, EMULib and the Z80 emulator, and for allowing the
  RP2350 port.
- Mike Vengerovich (DnCraptor) for the no-PSRAM mode, the Z0 and M1 fixes and
  the keyboard fixes.
- The Murmulator community for hardware designs and testing.
- The Raspberry Pi Foundation for the RP2350 and the Pico SDK.

## Author

Mikhail Matveev &lt;xtreme@rh1.tech&gt;

[https://rh1.tech](https://rh1.tech) · [GitHub](https://github.com/rh1tech/frank-msx)
