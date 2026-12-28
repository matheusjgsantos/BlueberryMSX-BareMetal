#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/".. && pwd)
cd "$ROOT"
BIN=host-test/.vdp_advanced_test_rom_test
trap 'rm -f "$BIN"' EXIT HUP INT TERM

python3 tools/hwlab/test-rom/make_vdp_advanced_test_rom.py

${CC:-gcc} -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter \
    -Iinclude -Isrc/include -Isrc/core -Isrc/chips/z80 \
    -Isrc/chips/vdp -Isrc/chips/sound \
    host-test/vdp_advanced_test_rom_test.c src/core/msx.c src/core/msx_disk.c src/core/msx_cpu.c \
    src/core/msx_mapper.c src/core/msx_rtc.c src/chips/z80/R800.c src/chips/vdp/tms9918.c \
    src/chips/vdp/v9938.c src/chips/sound/psg.c \
    src/chips/sound/sn76489.c -o "$BIN"

"$BIN"
