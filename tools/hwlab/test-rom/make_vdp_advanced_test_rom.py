#!/usr/bin/env python3
"""Build advanced V9938 hardware test cartridges.

These extend make_vdp_test_rom.py with:
  VDP_512.ROM       native 512-dot SCREEN 6, eight 64-dot colour bands
  VDP_INTERLACE.ROM R#9 interlace + even/odd page alternation, markers in RAM
  VDP_COMMAND.ROM   SCREEN 5 HMMM copy, completion marker in RAM

The RAM markers are at 0xC100 (and 0xC101 for interlace), so the UART
`PEEK` command can verify execution on hardware without a screen capture.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from make_vdp_test_rom import Asm, emit_vdp_reg, emit_vdp_addr, emit_palette

HERE = os.path.dirname(__file__)
OUT_512 = os.path.join(HERE, "VDP_512.ROM")
OUT_INTERLACE = os.path.join(HERE, "VDP_INTERLACE.ROM")
OUT_COMMAND = os.path.join(HERE, "VDP_COMMAND.ROM")


def emit_marker(a, address, value):
    a.db(0x3E, value & 0xFF)             # ld a,value
    a.db(0x32, address & 0xFF, address >> 8)  # ld (address),a


def emit_vdp_addr_bank(a, address):
    emit_vdp_reg(a, 14, (address >> 14) & 7)
    emit_vdp_addr(a, address & 0x3FFF)


def emit_fill_bytes(a, color, count, label):
    """Fill VRAM at the current address with count bytes of color."""
    a.db(0x01, count & 0xFF, (count >> 8) & 0xFF)  # ld bc,count
    a.db(0x16, color & 0xFF)                        # ld d,color
    a.label(label)
    a.db(0x7A, 0xD3, 0x98)                # ld a,d; out (0x98),a
    a.db(0x0B, 0x78, 0xB1)                # dec bc; ld a,b; or c
    a.jr_nz(label)


def emit_header(a):
    a.db(ord("A"), ord("B"))
    a.fixups.append((len(a.code), "init", "abs"))
    a.dw(0)
    a.db(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
    assert a.pc == 0x4010
    a.label("init")
    a.call("setup")


def build_512(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    a.db(0xF3)                           # di
    emit_vdp_reg(a, 0, 0x08)             # SCREEN 6, 512 native dots
    emit_vdp_reg(a, 1, 0x40)             # display on
    emit_vdp_reg(a, 2, 0x00)             # bitmap page 0
    emit_vdp_reg(a, 7, 0x00)
    emit_vdp_reg(a, 8, 0x02)             # sprites disabled
    emit_vdp_reg(a, 9, 0x80)             # 212 active lines
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)
    emit_palette(a, 0, 0, 0, 0)
    emit_palette(a, 1, 0, 7, 0)
    emit_palette(a, 2, 7, 0, 0)
    emit_palette(a, 3, 7, 7, 7)

    # 128 bytes per line, 8 bands of 16 bytes (64 dots), 212 lines.
    # Fill each 16 KiB CPU-visible bank separately.
    rows_per_bank = (128, 84)
    for bank, rows in enumerate(rows_per_bank):
        emit_vdp_addr_bank(a, bank * 0x4000)
        a.db(0x11, rows & 0xFF, (rows >> 8) & 0xFF)  # ld de,rows
        a.label("row_loop_%d" % bank)
        for band in range(8):
            packed = [0x00, 0x55, 0xAA, 0xFF][band & 3]
            a.db(0x06, 16)               # ld b,16
            label = "band_%d_%d" % (bank, band)
            a.label(label)
            a.db(0x3E, packed, 0xD3, 0x98)  # ld a,packed; out
            a.db(0x05)                   # dec b
            a.jr_nz(label)
        a.db(0x1B, 0x7A, 0xB3)           # dec de; ld a,d; or e
        a.jr_nz("row_loop_%d" % bank)

    emit_marker(a, 0xC100, 0xA5)
    a.db(0xC9)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


def build_interlace(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    a.db(0xF3)                           # di
    emit_vdp_reg(a, 0, 0x06)             # SCREEN 5
    emit_vdp_reg(a, 1, 0x40)             # display on
    emit_vdp_reg(a, 2, 0x20)             # odd page = page 1
    emit_vdp_reg(a, 7, 0x00)
    emit_vdp_reg(a, 8, 0x02)             # sprites disabled
    emit_vdp_reg(a, 9, 0x8C)             # 212 lines + interlace + page toggle
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)
    emit_palette(a, 0, 0, 0, 0)
    emit_palette(a, 1, 0, 7, 0)
    emit_palette(a, 2, 7, 0, 0)

    # Page 0 = green (0x11), page 1 = red (0x22), 128 bytes x 212 rows.
    emit_vdp_addr_bank(a, 0x0000)
    emit_fill_bytes(a, 0x11, 16384, "fill_p0_a")
    emit_vdp_addr_bank(a, 0x4000)
    emit_fill_bytes(a, 0x11, 10752, "fill_p0_b")
    emit_vdp_addr_bank(a, 0x8000)
    emit_fill_bytes(a, 0x22, 16384, "fill_p1_a")
    emit_vdp_addr_bank(a, 0xC000)
    emit_fill_bytes(a, 0x22, 10752, "fill_p1_b")

    # Sample S#2 EO (bit 1) forever, count transitions, and leave markers.
    emit_marker(a, 0xC100, 0x00)
    emit_marker(a, 0xC101, 0x00)
    emit_marker(a, 0xC102, 0x00)
    emit_marker(a, 0xC103, 0x00)
    a.db(0x06, 0xFF)                     # ld b,0xFF (previous EO unknown)
    a.db(0x0E, 0x00)                     # ld c,0 (transition count)
    a.label("poll_field")
    emit_vdp_reg(a, 15, 2)               # select S#2 on every sample
    a.db(0xDB, 0x99, 0x32, 0x02, 0xC1)   # in a,(0x99); ld (0xC102),a
    a.db(0xE6, 0x02, 0x0F)               # and 2; rrca -> A=EO (0/1)
    a.db(0xB8)                           # cp b
    a.jr_z("field_same")
    a.db(0x47, 0x0C, 0x79, 0x32, 0x03, 0xC1)  # ld b,a; inc c; ld a,c; ld (0xC103),a
    a.label("field_same")
    a.db(0x78, 0xB7)                     # ld a,b; or a
    a.jr_z("field_even")
    emit_marker(a, 0xC101, 0x01)
    a.jr("poll_field")
    a.label("field_even")
    emit_marker(a, 0xC100, 0x01)
    a.jr("poll_field")

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


def emit_fill_rect(a, x, y, w, h, color, label):
    """Fill a packed SCREEN 5 rectangle via per-row VRAM writes."""
    for row in range(h):
        emit_vdp_addr(a, (y + row) * 128 + x // 2)
        count = w // 2
        a.db(0x06, count)                # ld b,count
        loop = "%s_%d" % (label, row)
        a.label(loop)
        a.db(0x3E, color, 0xD3, 0x98)    # ld a,color; out
        a.db(0x05)                       # dec b
        a.jr_nz(loop)


def build_command(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    a.db(0xF3)                           # di
    emit_vdp_reg(a, 0, 0x06)             # SCREEN 5
    emit_vdp_reg(a, 1, 0x40)             # display on
    emit_vdp_reg(a, 2, 0x00)
    emit_vdp_reg(a, 7, 0x00)
    emit_vdp_reg(a, 8, 0x02)             # sprites disabled
    emit_vdp_reg(a, 9, 0x00)             # 192 lines
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)
    emit_palette(a, 0, 0, 0, 0)
    emit_palette(a, 1, 0, 7, 0)

    # Clear the 192-line SCREEN 5 bitmap, then draw source/destination.
    emit_vdp_addr_bank(a, 0x0000)
    emit_fill_bytes(a, 0x00, 16384, "clear_a")
    emit_vdp_addr_bank(a, 0x4000)
    emit_fill_bytes(a, 0x00, 8192, "clear_b")
    emit_vdp_reg(a, 14, 0)

    # Source: green rectangle at (0,20)-(31,35); destination (0,50) black.
    emit_fill_rect(a, 0, 20, 32, 16, 0x11, "src")
    emit_fill_rect(a, 0, 50, 32, 16, 0x00, "dst")

    # HMMM: SX=0, SY=20, DX=0, DY=50, NX=32, NY=16, ARG=0.
    emit_vdp_reg(a, 32, 0)
    emit_vdp_reg(a, 33, 0)
    emit_vdp_reg(a, 34, 20)
    emit_vdp_reg(a, 35, 0)
    emit_vdp_reg(a, 36, 0)
    emit_vdp_reg(a, 37, 0)
    emit_vdp_reg(a, 38, 50)
    emit_vdp_reg(a, 39, 0)
    emit_vdp_reg(a, 40, 32)
    emit_vdp_reg(a, 41, 0)
    emit_vdp_reg(a, 42, 16)
    emit_vdp_reg(a, 43, 0)
    emit_vdp_reg(a, 44, 0)
    emit_vdp_reg(a, 45, 0)
    emit_vdp_reg(a, 46, 0xD0)            # HMMM

    # Wait for S#2 CE to clear, then leave a completion marker.
    emit_vdp_reg(a, 15, 2)
    a.label("wait_ce")
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_nz("wait_ce")
    emit_marker(a, 0xC100, 0xA5)
    a.db(0xC9)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


if __name__ == "__main__":
    build_512(OUT_512)
    build_interlace(OUT_INTERLACE)
    build_command(OUT_COMMAND)
