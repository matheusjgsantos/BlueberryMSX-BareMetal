#!/usr/bin/env bash
# Build the one-time serial-bootloader card bundle from the Circle tree.
#
# Copies the Raspberry Pi firmware and the Circle IHEX-F bootloader into this
# directory; tools/hwlab/README.md describes how to put them on an SD card.
# The bootloader is a fallback deploy path - rpiboot mass storage is primary.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REF="${MSX_REF:-$HERE/../../../../BlueberryMSX}"

if [ ! -d "$REF/circle/boot" ]; then
    echo "Circle tree not found under $REF (set MSX_REF)" >&2
    exit 1
fi

cp "$REF/circle/boot/bootcode.bin" "$HERE/"
cp "$REF/circle/boot/start.elf"    "$HERE/"
cp "$REF/circle/boot/fixup.dat"    "$HERE/"
cp "$REF/circle/tools/bootloader/kernel7.img" "$HERE/"

cat > "$HERE/config.txt" <<'EOF'
arm_64bit=0
initial_turbo=0
kernel=kernel7.img
enable_uart=1
hdmi_force_hotplug=1
disable_splash=1
EOF

ls -l "$HERE"/bootcode.bin "$HERE"/start.elf "$HERE"/fixup.dat \
      "$HERE"/kernel7.img "$HERE"/config.txt
