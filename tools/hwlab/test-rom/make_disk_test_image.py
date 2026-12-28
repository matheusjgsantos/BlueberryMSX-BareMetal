#!/usr/bin/env python3
"""Create a minimal 720 KiB bootable MSX disk for C-BIOS/FDC tests.

The boot sector is loaded by C-BIOS at C000 and entered at C01E. The code
copies a 12-byte marker from sector offset 480 to C200 and loops at C029.
"""
import struct
import sys

MARKER = b"DISK-BOOT-OK"
CODE = bytes([
    0x21, 0xE0, 0xC1,  # ld hl,0xC1E0
    0x11, 0x00, 0xC2,  # ld de,0xC200
    0x01, 0x0C, 0x00,  # ld bc,12
    0xED, 0xB0,        # ldir
    0x18, 0xFE,        # jr $
])


def make_image():
    image = bytearray(720 * 1024)
    image[0:3] = b"\xEB\x1C\x90"
    image[11:13] = struct.pack("<H", 512)
    image[13] = 2
    image[14:16] = struct.pack("<H", 1)
    image[16] = 2
    image[17:19] = struct.pack("<H", 112)
    image[19:21] = struct.pack("<H", 1440)
    image[21] = 0xF9
    image[22:24] = struct.pack("<H", 3)
    image[24:26] = struct.pack("<H", 9)
    image[26:28] = struct.pack("<H", 2)
    image[0x1E:0x1E + len(CODE)] = CODE
    image[480:480 + len(MARKER)] = MARKER
    image[510:512] = b"\x55\xAA"
    return image


if __name__ == "__main__":
    output = sys.argv[1] if len(sys.argv) > 1 else "DISK_BOOT.DSK"
    with open(output, "wb") as f:
        f.write(make_image())
    print(f"{output} {720 * 1024}")