#!/bin/bash
#
# frank-msx — fMSX for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-msx
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Flash a FRANK MSX image to a board in BOOTSEL (or one picotool can force
# into it).
set -euo pipefail

if (($# != 1)) || [[ ! -f "$1" ]]; then
    echo "Usage: $0 path/to/firmware.uf2" >&2
    exit 1
fi
picotool load -f "$1"
picotool reboot -f
