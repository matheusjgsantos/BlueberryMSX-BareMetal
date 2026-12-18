#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
BIN=host-test/.mapper_policy_test
trap 'rm -f "$BIN"' EXIT HUP INT TERM

${CC:-gcc} -std=c99 -O2 -Wall -Wextra -Iinclude -Isrc/include \
    host-test/mapper_policy_test.c src/core/msx_mapper.c -o "$BIN"
"$BIN"
