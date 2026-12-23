#!/bin/bash
#
# frank-msx — fMSX for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-msx
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build FRANK MSX for one frank-sdk board and video output.
#
# Usage: ./build.sh [--board ID] [--video hdmi|dvi|vga|composite|cvbs] [--console none|uart|usb]
#                   [--host native|pio|none] [--cpu MHz] [--model 1|2|3]
#   --board    M1 M2 PB NA NB FZ FN Z0 OP AF OL (default M2)
#   --video    hdmi (every board), dvi (plain DVI over PIO for older monitors,
#              no HDMI sound), vga (M1, M2, PB, OP), composite (M2, 504 MHz),
#              cvbs (PB's one-pin composite, 501 MHz)
#   --console  the board's default unless given (see CMakeLists.txt)
#   --host     the board's default unless given
#   --cpu      clk_sys in MHz: 504 (default) or 378; composite always 504
#   --model    the MSX at the first start: 1 MSX1, 2 MSX2, 3 MSX2+ (default)
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
board=M2
video=hdmi
console=
host=
cpu=504
model=3

usage() { sed -n '9,20p' "$0" | sed 's/^# \{0,1\}//'; }

while (($#)); do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        -b|--board|-v|--video|--console|--host|-c|--cpu|-m|--model)
            if (($# < 2)); then usage >&2; exit 1; fi
            case "$1" in
                -b|--board) board="$(printf '%s' "$2" | tr '[:lower:]' '[:upper:]')" ;;
                -v|--video) video="$2" ;;
                --console) console="$2" ;;
                --host) host="$2" ;;
                -c|--cpu) cpu="$2" ;;
                -m|--model) model="$2" ;;
            esac
            shift 2 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 1 ;;
    esac
done

[[ "$board" == PC ]] && board=OP   # Olimex PICO-PC: frank-sdk's OP
[[ "$board" =~ ^(M1|M2|PB|NA|NB|FZ|FN|Z0|OP|AF|OL)$ ]] || { echo "Unsupported board: $board" >&2; exit 1; }
case "$video" in
    hdmi|dvi) ;;
    vga) [[ "$board" =~ ^(M1|M2|PB|OP)$ ]] || { echo "VGA is on M1, M2, PB and OP only" >&2; exit 1; } ;;
    cvbs) [[ "$board" == PB ]] || { echo "The one-pin composite is on PB only" >&2; exit 1; }
          cpu=501 ;;
    composite) [[ "$board" == M2 ]] || { echo "Composite is on M2 only" >&2; exit 1; }
               cpu=504 ;;   # frank-sdk runs composite at 504 MHz only
    *) echo "Invalid video output: $video" >&2; exit 1 ;;
esac
[[ -z "$console" || "$console" =~ ^(none|uart|usb)$ ]] || { echo "Invalid console" >&2; exit 1; }
[[ -z "$host" || "$host" =~ ^(native|pio|none)$ ]] || { echo "Invalid USB host" >&2; exit 1; }
[[ "$cpu" =~ ^[0-9]+$ ]] || { echo "Invalid CPU clock" >&2; exit 1; }
[[ "$model" =~ ^[123]$ ]] || { echo "Invalid MSX model" >&2; exit 1; }

board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
build="$root/build/${board_lc}-${video}-${console:-default}-${host:-default}-${cpu}-msx${model}"
out="$video"
[[ "$video" == dvi ]] && out=hdmi
args=(-DFRANK_BOARD="$board" -DFRANK_VIDEO_OUT="$out" -DMSX_CPU_MHZ="$cpu" -DMSX_MODEL="$model"
      -DCMAKE_BUILD_TYPE=Release)
[[ "$video" == dvi ]] && args+=(-DFRANK_HDMI_BACKEND=murm)
[[ -n "$console" ]] && args+=(-DFRANK_CONSOLE="$console")
[[ -n "$host" ]] && args+=(-DFRANK_USB_HOST="$host")
cmake -S "$root" -B "$build" "${args[@]}"
cmake --build "$build" --parallel "${JOBS:-8}"
echo "Firmware: $build/${board_lc}_frank-msx.uf2"
