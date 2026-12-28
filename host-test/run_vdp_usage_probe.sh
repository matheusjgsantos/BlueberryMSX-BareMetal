#!/bin/sh
# Build and run the headless VDP usage probe (diagnostic, not pass/fail).
# Usage: host-test/run_vdp_usage_probe.sh [cart.rom] [frames]
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
BIN=host-test/.vdp_usage_probe
trap 'rm -f "$BIN"' EXIT HUP INT TERM

${CC:-gcc} -std=c99 -O2 -DV9938_TRACE -Wall -Wextra -Wno-unused-parameter \
    -Iinclude -Isrc/include -Isrc/core -Isrc/app -Isrc/chips \
    -Isrc/chips/z80 -Isrc/chips/vdp -Isrc/chips/sound \
    host-test/vdp_usage_probe.c \
    src/core/msx.c src/core/msx_disk.c src/core/msx_cpu.c src/core/msx_mapper.c \
    src/chips/z80/R800.c src/chips/vdp/tms9918.c \
    src/chips/vdp/v9938.c src/chips/sound/psg.c \
    src/chips/sound/sn76489.c -o "$BIN"

"$BIN" "$@"
