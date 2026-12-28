#!/bin/sh
# Build C-BIOS 0.38 and install the ROM set used by BlueberryMSX-BareMetal.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
CBIOS_SRC=${CBIOS_SRC:-"$HOME/src/cbios"}
PASMO_SRC=${PASMO_SRC:-"$HOME/src/pasmo"}
CBIOS_COMMIT=4ec024f84916c41ad12000ff61adc73bbe82060d
PASMO_COMMIT=caa08a4fe32be2dff461559cb63e99323c53d1e0
OUT=${1:-"$ROOT/bios/cbios-0.38"}

if [ ! -d "$CBIOS_SRC/.git" ]; then
    mkdir -p "$(dirname -- "$CBIOS_SRC")"
    git clone https://github.com/cbios/cbios.git "$CBIOS_SRC"
fi
git -C "$CBIOS_SRC" checkout -q "$CBIOS_COMMIT"

if ! command -v pasmo >/dev/null 2>&1; then
    if [ ! -d "$PASMO_SRC/.git" ]; then
        mkdir -p "$(dirname -- "$PASMO_SRC")"
        git clone https://github.com/jounikor/pasmo.git "$PASMO_SRC"
    fi
    git -C "$PASMO_SRC" checkout -q "$PASMO_COMMIT"
    cmake -S "$PASMO_SRC/pasmo" -B "$PASMO_SRC/build" >/dev/null
    cmake --build "$PASMO_SRC/build" -j"${JOBS:-4}" >/dev/null
    PASMO_DIR="$PASMO_SRC/build"
else
    PASMO_DIR=$(dirname -- "$(command -v pasmo)")
fi

PATH="$PASMO_DIR:$PATH" make -C "$CBIOS_SRC" -j"${JOBS:-4}"

mkdir -p "$OUT"
for name in \
    cbios_main_msx1.rom cbios_logo_msx1.rom \
    cbios_main_msx2.rom cbios_logo_msx2.rom cbios_sub_msx2.rom \
    cbios_main_msx2+.rom cbios_logo_msx2+.rom cbios_sub_msx2+.rom \
    cbios_music.rom cbios_disk.rom cbios_dos2.rom cbios_kanji.rom \
    cbios_kanji_driver.rom
do
    cp "$CBIOS_SRC/derived/bin/$name" "$OUT/$name"
done
(
    cd "$OUT"
    sha256sum *.rom > SHA256SUMS
)
echo "C-BIOS 0.38 ROMs installed in $OUT"
