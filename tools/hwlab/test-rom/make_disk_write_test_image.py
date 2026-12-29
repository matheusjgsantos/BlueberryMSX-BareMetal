#!/usr/bin/env python3
"""Create an 8.3 720 KiB disk that writes a known sector pattern.

The boot sector is entered by C-BIOS at C01E. It writes bytes 00..FF twice
to physical track 0, side 0, sector 2, then stores 'W' at C210 and loops.
After boot, PEEK C210 must be 57 and image offset 512 must contain the
512-byte pattern. This exercises FDC writes and host writeback.
"""
import sys

from make_disk_test_image import make_image

CODE = bytes([
    # Generate the 512-byte pattern at C300: 00..FF, 00..FF.
    0x21, 0x00, 0xC3,             # ld hl,0xC300
    0x01, 0x00, 0x02,             # ld bc,512
    0xAF,                         # xor a
    0x77,                         # ld (hl),a
    0x23,                         # inc hl
    0x3C,                         # inc a
    0x0B,                         # dec bc
    0x5F,                         # ld e,a
    0x78,                         # ld a,b
    0xB1,                         # or c
    0x7B,                         # ld a,e
    0x20, 0xF6,                   # jr nz,gen_loop
    # Do not let a VBlank interrupt stretch the gap between byte writes.
    0xF3,                         # di
    # Drive A + motor, track 0, sector 2.
    0x3E, 0x09, 0x32, 0xBC, 0x7F, # ld a,9; ld (7FBC),a
    0xAF, 0x32, 0xB9, 0x7F,       # xor a; ld (7FB9),a
    0x3E, 0x02, 0x32, 0xBA, 0x7F, # ld a,2; ld (7FBA),a
    # Set up the source pointer, then start the write-sector command.
    0x21, 0x00, 0xC3,             # ld hl,0xC300
    0x01, 0x00, 0x02,             # ld bc,512
    0x3E, 0xA0, 0x32, 0xB8, 0x7F, # ld a,A0; ld (7FB8),a
    # One DRQ handshake per byte; a real WD2793 does not accept a whole
    # sector in one uninterrupted CPU burst.
    0x3A, 0xB8, 0x7F,             # ld a,(7FB8)
    0xCB, 0x4F,                   # bit 1,a
    0x28, 0xF9,                   # jr z,wait_drq
    0x7E,                         # ld a,(hl)
    0x32, 0xBB, 0x7F,             # ld (7FBB),a
    0x23,                         # inc hl
    0x0B,                         # dec bc
    0x78,                         # ld a,b
    0xB1,                         # or c
    0x20, 0xEF,                   # jr nz,write_loop
    # wait for command completion
    0x3A, 0xB8, 0x7F,             # ld a,(7FB8)
    0xCB, 0x47,                   # bit 0,a
    0x20, 0xF9,                   # jr nz,wait_done
    0xFB,                         # ei
    # marker 'W' at C210, then loop
    0x3E, 0x57, 0x32, 0x10, 0xC2, # ld a,'W'; ld (C210),a
    0x18, 0xFE,                   # jr $
])


def main():
    output = sys.argv[1] if len(sys.argv) > 1 else "WRTEST.DSK"
    image = bytearray(make_image())
    assert len(CODE) < 480 - 0x1E
    image[0x1E:0x1E + len(CODE)] = CODE
    with open(output, "wb") as f:
        f.write(image)
    print(f"{output} {len(image)}")


if __name__ == "__main__":
    main()