#!/usr/bin/env python3
"""Build V9938 sprite-mode-2 and command-engine hardware test cartridges.

The cartridges are self-contained at 0x4000 and use RAM markers at 0xC100+
so UART PEEK can confirm execution. The host test renders the same carts
through the MSX2 profile for pixel-level comparison with hardware captures.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from make_vdp_test_rom import (Asm, emit_vdp_reg, emit_vdp_addr,
                               emit_palette, emit_copy_to_vram)
from make_vdp_advanced_test_rom import (emit_header, emit_marker,
                                        emit_vdp_addr_bank, emit_fill_bytes)

HERE = os.path.dirname(__file__)
OUT_SPRITE = os.path.join(HERE, "VDP_SPRITE.ROM")
OUT_CMD_BLIT = os.path.join(HERE, "VDP_CMD_BLIT.ROM")
OUT_CMD_CPU = os.path.join(HERE, "VDP_CMD_CPU.ROM")
OUT_REG_SPLIT = os.path.join(HERE, "VDP_REG_SPLIT.ROM")


def emit_vram_fill(a, address, count, value, label):
    emit_vdp_addr_bank(a, address)
    emit_vdp_addr(a, address & 0x3FFF)
    emit_fill_bytes(a, value, count, label)


def emit_copy_block(a, address, source, count, name):
    emit_vdp_addr_bank(a, address)
    emit_vdp_addr(a, address & 0x3FFF)
    a.call("copy_" + name)


def emit_cmd(a, op, sx=0, sy=0, dx=0, dy=0, nx=0, ny=0, color=0, arg=0):
    regs = [(32, sx), (33, sx >> 8), (34, sy), (35, sy >> 8),
            (36, dx), (37, dx >> 8), (38, dy), (39, dy >> 8),
            (40, nx), (41, nx >> 8), (42, ny), (43, ny >> 8)]
    if color is not None:
        regs.append((44, color))
    regs.extend(((45, arg), (46, op)))
    for reg, value in regs:
        emit_vdp_reg(a, reg, value)


def emit_wait_ce(a, label):
    emit_vdp_reg(a, 15, 2)
    a.label(label)
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_nz(label)


def emit_wait_ce_counted(a, label):
    emit_vdp_reg(a, 15, 2)
    a.db(0x21, 0x00, 0x00)               # ld hl,0
    a.label(label)
    a.db(0x23)                           # inc hl
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_nz(label)
    a.db(0x22, 0x04, 0xC2)               # ld (0xC204),hl


def emit_indirect_reg(a, reg, value):
    emit_vdp_reg(a, 17, reg)
    a.db(0x3E, value & 0xFF, 0xD3, 0x9B)  # out (0x9B),a


def emit_wait_tr(a, label):
    emit_vdp_reg(a, 15, 2)
    a.label(label)
    a.db(0xDB, 0x99, 0xE6, 0x80)         # in a,(0x99); and 0x80
    a.jr_z(label)


def emit_hmmc_byte(a, value, label):
    emit_wait_tr(a, "tr_" + label)
    emit_indirect_reg(a, 44, value)


def emit_lmcm_byte(a, address, label):
    emit_wait_tr(a, "tr_" + label)
    emit_vdp_reg(a, 17, 44)
    a.db(0xDB, 0x9B)                     # in a,(0x9B)
    a.db(0x32, address & 0xFF, address >> 8)


def emit_status_read(a, reg, address):
    emit_vdp_reg(a, 15, reg)
    a.db(0xDB, 0x99)                     # in a,(0x99)
    a.db(0x32, address & 0xFF, address >> 8)


def emit_common_bitmap_setup(a, lines=212):
    a.db(0xF3)                           # di
    emit_vdp_reg(a, 0, 0x06)             # SCREEN 5, mode-2 sprites
    emit_vdp_reg(a, 1, 0x40)             # display on, 8x8 sprites
    emit_vdp_reg(a, 2, 0x00)             # bitmap page 0
    emit_vdp_reg(a, 7, 0x00)             # backdrop colour 0
    emit_vdp_reg(a, 8, 0x02)             # sprites disabled for command tests
    emit_vdp_reg(a, 9, 0x80 if lines == 212 else 0x00)
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)
    # Distinct, HD31-friendly palette.
    for index, r, g, b in ((0, 0, 0, 0), (1, 7, 0, 0), (2, 0, 7, 0),
                           (3, 0, 0, 7), (4, 7, 7, 0), (5, 7, 0, 7),
                           (6, 0, 7, 7), (7, 7, 7, 7), (8, 3, 3, 3),
                           (9, 7, 3, 0), (10, 3, 7, 0), (11, 0, 7, 3),
                           (12, 0, 3, 7), (13, 3, 0, 7), (14, 7, 0, 3),
                           (15, 7, 7, 7)):
        emit_palette(a, index, r, g, b)
    emit_vram_fill(a, 0x0000, 16384, 0x00, "clear_bank0")
    emit_vram_fill(a, 0x4000, 10752, 0x00, "clear_bank1")


def build_sprite(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    emit_common_bitmap_setup(a, lines=212)
    emit_vdp_reg(a, 8, 0x00)             # enable sprites
    emit_vdp_reg(a, 5, 0x0F)             # SAT 0x0600, colour table 0x0400
    emit_vdp_reg(a, 6, 0x01)             # sprite patterns 0x0800

    # Ten sprites share one scanline row. Sprites 0 and 1 overlap for collision
    # coverage, and ten sprites on the line exercise the ninth-sprite flag.
    sat = [
        (120, 32, 0), (120, 32, 1), (120, 64, 2), (120, 80, 3),
        (120, 96, 4), (120, 112, 5), (120, 128, 0), (120, 144, 1),
        (120, 160, 2), (120, 176, 3),
    ]
    colors = bytearray()
    for sprite in range(10):
        for row in range(16):
            colors.append(1 + ((sprite + row) % 7) if row < 8 else 0)
    sat_bytes = bytearray()
    for y, x, pattern in sat:
        sat_bytes.extend((y, x, pattern, 0))
    sat_bytes.extend((216, 0, 0, 0))

    patterns = bytearray()
    pattern_rows = (
        (0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF),
        (0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80),
        (0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01),
        (0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55),
        (0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF),
        (0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01),
    )
    for rows in pattern_rows:
        patterns.extend(rows)

    emit_copy_block(a, 0x0400, "sprite_colors", len(colors), "colors")
    emit_copy_block(a, 0x0600, "sprite_sat", len(sat_bytes), "sat")
    emit_copy_block(a, 0x0800, "sprite_patterns", len(patterns), "patterns")

    # Wait for a VBlank using S#2 (reading S#0 would clear the collision
    # flags we are trying to observe), then snapshot S#0.
    emit_vdp_reg(a, 15, 2)
    a.label("wait_active")
    a.db(0xDB, 0x99, 0xE6, 0x40)
    a.jr_nz("wait_active")
    a.label("wait_vr")
    a.db(0xDB, 0x99, 0xE6, 0x40)
    a.jr_z("wait_vr")
    # C-BIOS 0.37 may leave F set. Ninth-sprite detection is only active
    # while F is clear, so discard the old status and measure a fresh frame.
    emit_status_read(a, 0, 0xC102)
    emit_vdp_reg(a, 15, 2)
    a.label("wait_active_2")
    a.db(0xDB, 0x99, 0xE6, 0x40)
    a.jr_nz("wait_active_2")
    a.label("wait_vr_2")
    a.db(0xDB, 0x99, 0xE6, 0x40)
    a.jr_z("wait_vr_2")
    emit_status_read(a, 0, 0xC101)
    emit_marker(a, 0xC100, 0xA5)
    a.db(0xC9)

    a.label("copy_colors")
    a.db(0x21)
    a.fixups.append((len(a.code), "sprite_colors", "abs"))
    a.dw(0)
    a.db(0x01, len(colors) & 0xFF, len(colors) >> 8)
    a.label("copy_colors_loop")
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B, 0x78, 0xB1)
    a.jr_nz("copy_colors_loop")
    a.db(0xC9)
    a.label("copy_sat")
    a.db(0x21)
    a.fixups.append((len(a.code), "sprite_sat", "abs"))
    a.dw(0)
    a.db(0x01, len(sat_bytes) & 0xFF, len(sat_bytes) >> 8)
    a.label("copy_sat_loop")
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B, 0x78, 0xB1)
    a.jr_nz("copy_sat_loop")
    a.db(0xC9)
    a.label("copy_patterns")
    a.db(0x21)
    a.fixups.append((len(a.code), "sprite_patterns", "abs"))
    a.dw(0)
    a.db(0x01, len(patterns) & 0xFF, len(patterns) >> 8)
    a.label("copy_patterns_loop")
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B, 0x78, 0xB1)
    a.jr_nz("copy_patterns_loop")
    a.db(0xC9)

    a.label("sprite_colors")
    a.db(colors)
    a.label("sprite_sat")
    a.db(sat_bytes)
    a.label("sprite_patterns")
    a.db(patterns)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("sprite test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


def emit_blit_commands(a):
    # LMMV: solid 32x16 green logical fill.
    emit_cmd(a, 0x80, dx=0, dy=32, nx=32, ny=16, color=0x02)
    emit_wait_ce(a, "wait_lmmv")
    # HMMV: packed 4/5 pixels into a 32x16 region.
    emit_cmd(a, 0xC0, dx=32, dy=32, nx=32, ny=16, color=0x45)
    emit_wait_ce(a, "wait_hmmv")
    # LMMM: logical copy from the left half of the source pattern.
    emit_cmd(a, 0x90, sx=0, sy=0, dx=0, dy=64, nx=32, ny=16)
    emit_wait_ce(a, "wait_lmmm")
    # HMMM: byte copy from the next source block. The 16-bit counter at
    # 0xC204 measures how many CPU polling iterations CE stays active; the
    # host test compares it with the hardware value to check command timing.
    emit_cmd(a, 0xD0, sx=32, sy=0, dx=32, dy=64, nx=32, ny=16)
    emit_wait_ce_counted(a, "wait_hmmm")
    # YMMM: vertical byte copies at the same X positions.
    emit_cmd(a, 0xE0, sx=0, sy=0, dx=0, dy=96, nx=64, ny=16)
    emit_wait_ce(a, "wait_ymmm")
    # PSET and LINE use logical colour 7.
    emit_cmd(a, 0x50, dx=64, dy=32, color=0x07)
    emit_wait_ce(a, "wait_pset")
    emit_cmd(a, 0x70, dx=64, dy=64, nx=31, ny=15, color=0x07)
    emit_wait_ce(a, "wait_line")
    # SRCH for colour 2 in the LMMM destination row.
    emit_cmd(a, 0x60, sx=0, sy=64, color=0x02)
    emit_wait_ce(a, "wait_srch")
    emit_status_read(a, 2, 0xC200)
    emit_status_read(a, 8, 0xC201)
    emit_status_read(a, 9, 0xC202)
    # POINT reads the same logical colour.
    emit_cmd(a, 0x40, sx=1, sy=64)
    emit_wait_ce(a, "wait_point")
    emit_status_read(a, 7, 0xC203)


def build_cmd_blit(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    emit_common_bitmap_setup(a, lines=212)
    # Source pattern: four 16-byte blocks per row, 16 rows.
    emit_vdp_addr_bank(a, 0x0000)
    emit_vdp_addr(a, 0x0000)
    a.call("copy_source")
    emit_blit_commands(a)
    emit_marker(a, 0xC100, 0xA5)
    a.db(0xC9)

    a.label("copy_source")
    a.db(0x21)
    a.fixups.append((len(a.code), "source_pattern", "abs"))
    a.dw(0)
    a.db(0x01, 0x00, 0x08)              # 16 rows * 128 bytes
    a.label("copy_source_loop")
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B, 0x78, 0xB1)
    a.jr_nz("copy_source_loop")
    a.db(0xC9)

    a.label("source_pattern")
    row = bytearray()
    for block, value in enumerate((0x12, 0x34, 0x56, 0x78)):
        row.extend([value] * 16)
    row.extend([0x00] * (128 - len(row)))
    for _ in range(16):
        a.db(row)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("blit test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


def build_cmd_cpu(path):
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    emit_common_bitmap_setup(a, lines=212)
    emit_vdp_addr_bank(a, 0x0000)
    emit_vdp_addr(a, 0x0000)
    a.call("copy_source")

    # LMMC: logical CPU -> VRAM, four pixels at (0,128).
    emit_cmd(a, 0xB0, dx=0, dy=128, nx=4, ny=1, color=None)
    for i, value in enumerate((1, 2, 3, 4)):
        emit_hmmc_byte(a, value, "lmmc_%d" % i)
    emit_wait_ce(a, "wait_lmmc")

    # HMMC: four packed bytes at (32,128). NX is expressed in pixels; SCREEN 5
    # packs two pixels per byte, so NX=8 transfers four bytes.
    emit_cmd(a, 0xF0, dx=32, dy=128, nx=8, ny=1, color=None)
    for i, value in enumerate((0x12, 0x34, 0x56, 0x78)):
        emit_hmmc_byte(a, value, "hmmc_%d" % i)
    emit_wait_ce(a, "wait_hmmc")

    # LMCM: read the LMMC row back into RAM.
    emit_cmd(a, 0xA0, sx=0, sy=128, nx=4, ny=1)
    for i in range(4):
        emit_lmcm_byte(a, 0xC220 + i, "lmcm_lmmc_%d" % i)
    emit_wait_ce(a, "wait_lmcm_lmmc")

    # LMCM: read the HMMC row back into RAM.
    emit_cmd(a, 0xA0, sx=32, sy=128, nx=8, ny=1)
    for i in range(8):
        emit_lmcm_byte(a, 0xC230 + i, "lmcm_hmmc_%d" % i)
    emit_wait_ce(a, "wait_lmcm_hmmc")

    emit_marker(a, 0xC100, 0xA5)
    a.db(0xC9)

    a.label("copy_source")
    a.db(0x21)
    a.fixups.append((len(a.code), "source_pattern", "abs"))
    a.dw(0)
    a.db(0x01, 0x00, 0x08)
    a.label("copy_source_loop")
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B, 0x78, 0xB1)
    a.jr_nz("copy_source_loop")
    a.db(0xC9)

    a.label("source_pattern")
    row = bytearray()
    for block, value in enumerate((0x12, 0x34, 0x56, 0x78)):
        row.extend([value] * 16)
    row.extend([0x00] * (128 - len(row)))
    for _ in range(16):
        a.db(row)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("CPU command test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))



def build_reg_split(path):
    """R#1/R#8/R#5/palette/mode raster splits in four bands.

    Active rows 0-47 are SCREEN 5 with TP=0 and the primary sprite table;
    rows 48-95 use TP=1, an alternate sprite table and palette 1; rows
    96-143 are blanked by R#1; rows 144-211 switch to a SCREEN 4 tile page.
    """
    a = Asm()
    emit_header(a)
    a.label("forever")
    a.jr("forever")

    a.label("setup")
    a.db(0xF3)                           # di
    emit_vdp_reg(a, 0, 0x06)             # SCREEN 5, mode-2 sprites
    emit_vdp_reg(a, 1, 0x40)             # display on, 8x8 sprites
    emit_vdp_reg(a, 2, 0x20)             # bitmap page 1 at 0x8000
    emit_vdp_reg(a, 3, 0x80)             # SCREEN 4 colour table 0x2000
    emit_vdp_reg(a, 4, 0x00)             # SCREEN 4 patterns 0x0000
    emit_vdp_reg(a, 7, 0x03)             # blue backdrop
    emit_vdp_reg(a, 8, 0x00)             # sprites on, TP clear
    emit_vdp_reg(a, 9, 0x80)             # 212-line mode
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)
    emit_vdp_reg(a, 5, 0x0F)             # primary SAT/colours
    emit_vdp_reg(a, 6, 0x01)             # sprite patterns 0x0800
    emit_vdp_reg(a, 11, 0x00)
    emit_palette(a, 0, 0, 0, 0)
    emit_palette(a, 1, 7, 0, 0)
    emit_palette(a, 2, 0, 7, 0)
    emit_palette(a, 3, 0, 0, 7)
    emit_palette(a, 15, 7, 7, 7)

    # SCREEN 5 bitmap page: 64 colour-1 bytes then 64 colour-0 bytes per
    # active line. The bitmap is at 0x8000 so the sprite tables below do
    # not overlap it.
    emit_vdp_addr_bank(a, 0x8000)
    a.db(0x16, 212)                      # ld d,212
    a.label("reg_fill_line")
    a.db(0x06, 64, 0x3E, 0x11)           # ld b,64; ld a,0x11
    a.label("reg_fill_left")
    a.db(0xD3, 0x98)                     # out (0x98),a
    a._rel(0x10, "reg_fill_left")         # djnz reg_fill_left
    a.db(0x06, 64, 0x3E, 0x00)           # ld b,64; ld a,0x00
    a.label("reg_fill_right")
    a.db(0xD3, 0x98)                     # out (0x98),a
    a._rel(0x10, "reg_fill_right")        # djnz reg_fill_right
    a.db(0x15)                           # dec d
    a.jr_nz("reg_fill_line")

    # Primary sprite tables: transparent colour-zero sprite.
    emit_vram_fill(a, 0x0400, 512, 0x00, "reg_sprite_colours")
    emit_vram_fill(a, 0x0800, 8, 0xFF, "reg_sprite_pattern")
    emit_vdp_addr_bank(a, 0x0600)
    a.call("copy_reg_sat")

    # Alternate sprite table for the middle band: colour 2.
    emit_vram_fill(a, 0x0C00, 256, 0x02, "reg_alt_colours")
    emit_vdp_addr_bank(a, 0x0E00)
    a.call("copy_reg_alt_sat")

    # SCREEN 4 page used by the bottom band: solid character 1, white on
    # blue, in every name-table cell.
    emit_vram_fill(a, 0x0008, 8, 0xFF, "reg_legacy_pattern")
    emit_vram_fill(a, 0x2000, 32, 0xF1, "reg_legacy_colours")
    emit_vram_fill(a, 0x1800, 32 * 27, 0x01, "reg_legacy_names")

    emit_vdp_reg(a, 19, 48)              # first split at active row 48
    emit_vdp_reg(a, 15, 1)               # S#1 for H-blank polling
    a.label("reg_loop")
    a.label("reg_wait_48")
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_z("reg_wait_48")
    emit_vdp_reg(a, 19, 96)
    emit_vdp_reg(a, 8, 0x20)             # TP=1, sprites on
    emit_vdp_reg(a, 5, 0x1F)             # alternate SAT/colours
    emit_palette(a, 1, 0, 7, 0)          # green bitmap
    a.label("reg_wait_96")
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_z("reg_wait_96")
    emit_vdp_reg(a, 19, 144)
    emit_vdp_reg(a, 1, 0x00)             # blank rows 96-143
    a.label("reg_wait_144")
    a.db(0xDB, 0x99, 0xE6, 0x01)         # in a,(0x99); and 1
    a.jr_z("reg_wait_144")
    emit_vdp_reg(a, 0, 0x00)             # SCREEN 4 bottom band
    emit_vdp_reg(a, 1, 0x40)
    emit_vdp_reg(a, 2, 0x06)
    emit_vdp_reg(a, 3, 0x80)
    emit_vdp_reg(a, 4, 0x00)
    emit_vdp_reg(a, 8, 0x02)
    emit_vdp_reg(a, 9, 0x80)
    emit_vdp_reg(a, 15, 0)               # S#0 for VBlank polling
    a.db(0xDB, 0x99)                     # discard stale F
    a.label("reg_wait_vb")
    a.db(0xDB, 0x99, 0xE6, 0x80)         # in a,(0x99); and 0x80
    a.jr_z("reg_wait_vb")
    emit_vdp_reg(a, 0, 0x06)             # restore SCREEN 5 for next frame
    emit_vdp_reg(a, 1, 0x40)
    emit_vdp_reg(a, 2, 0x20)
    emit_vdp_reg(a, 3, 0x80)
    emit_vdp_reg(a, 4, 0x00)
    emit_vdp_reg(a, 5, 0x0F)
    emit_vdp_reg(a, 6, 0x01)
    emit_vdp_reg(a, 8, 0x00)
    emit_vdp_reg(a, 9, 0x80)
    emit_palette(a, 1, 7, 0, 0)
    emit_vdp_reg(a, 19, 48)
    emit_vdp_reg(a, 15, 1)
    a.jp("reg_loop")

    emit_copy_to_vram(a, "reg_sat", 16, "copy_reg_sat", "copy_reg_sat_loop")
    emit_copy_to_vram(a, "reg_alt_sat", 8, "copy_reg_alt_sat",
                      "copy_reg_alt_sat_loop")

    a.label("reg_sat")
    a.db(32, 64, 0, 0, 80, 64, 0, 0, 144, 64, 0, 0, 216, 0, 0, 0)
    a.label("reg_alt_sat")
    a.db(80, 64, 0, 0, 216, 0, 0, 0)

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("register split test ROM exceeds 16 KiB")
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


if __name__ == "__main__":
    build_sprite(OUT_SPRITE)
    build_cmd_blit(OUT_CMD_BLIT)
    build_cmd_cpu(OUT_CMD_CPU)
    build_reg_split(OUT_REG_SPLIT)