#!/usr/bin/env python3
"""Build small MSX2 VDP test cartridges for the hardware lab.

No external assembler is required: the generator emits the small Z80 subset
needed by the tests directly. Output is a 16 KiB cartridge at 0x4000 with the
MSX "AB" header and an init routine that takes over the machine (DI).
"""
import os

OUT = os.path.join(os.path.dirname(__file__), "VDP_LEGACY.ROM")
OUT_SPLIT = os.path.join(os.path.dirname(__file__), "VDP_SPLIT.ROM")
OUT_BLOCKS = os.path.join(os.path.dirname(__file__), "VDP_BLOCKS.ROM")
OUT_SPLIT_BLOCKS = os.path.join(os.path.dirname(__file__), "VDP_SPLIT_BLOCKS.ROM")


class Asm:
    def __init__(self, base=0x4000):
        self.base = base
        self.code = bytearray()
        self.labels = {}
        self.fixups = []

    @property
    def pc(self):
        return self.base + len(self.code)

    def db(self, *values):
        for v in values:
            if isinstance(v, (bytes, bytearray)):
                self.code.extend(v)
            else:
                self.code.append(v & 0xFF)

    def dw(self, value):
        self.db(value & 0xFF, (value >> 8) & 0xFF)

    def label(self, name):
        self.labels[name] = self.pc

    def _word(self, value):
        self.dw(value)

    def _abs(self, opcode, label):
        self.db(opcode)
        self.fixups.append((len(self.code), label, "abs"))
        self.dw(0)

    def _rel(self, opcode, label):
        self.db(opcode)
        self.fixups.append((len(self.code), label, "rel"))
        self.db(0)

    def jp(self, label): self._abs(0xC3, label)
    def call(self, label): self._abs(0xCD, label)
    def jr(self, label): self._rel(0x18, label)
    def jr_z(self, label): self._rel(0x28, label)
    def jr_nz(self, label): self._rel(0x20, label)

    def resolve(self):
        for pos, label, kind in self.fixups:
            target = self.labels[label]
            if kind == "abs":
                self.code[pos] = target & 0xFF
                self.code[pos + 1] = (target >> 8) & 0xFF
            else:
                disp = target - (self.base + pos + 1)
                if not -128 <= disp <= 127:
                    raise ValueError("relative jump out of range: %s" % label)
                self.code[pos] = disp & 0xFF
        return self.code


def emit_vdp_reg(a, reg, value):
    a.db(0x3E, value & 0xFF)             # ld a,value
    a.db(0xD3, 0x99)                     # out (0x99),a
    a.db(0x3E, 0x80 | (reg & 0x3F))      # ld a,0x80|reg
    a.db(0xD3, 0x99)


def emit_vdp_addr(a, address):
    a.db(0x3E, address & 0xFF)
    a.db(0xD3, 0x99)
    a.db(0x3E, ((address >> 8) & 0x3F) | 0x40)
    a.db(0xD3, 0x99)


def emit_palette(a, index, r, g, b):
    emit_vdp_reg(a, 16, index)
    a.db(0x3E, ((r & 7) << 4) | (b & 7), 0xD3, 0x9A)
    a.db(0x3E, g & 7, 0xD3, 0x9A)


def emit_copy_to_vram(a, source, count, label, loop_label):
    a.label(label)
    a.db(0x21)                           # ld hl,source
    a.fixups.append((len(a.code), source, "abs"))
    a.dw(0)
    a.db(0x01, count & 0xFF, (count >> 8) & 0xFF)  # ld bc,count
    a.label(loop_label)
    a.db(0x7E, 0xD3, 0x98, 0x23, 0x0B)   # ld a,(hl); out; inc hl; dec bc
    a.db(0x78, 0xB1)                     # ld a,b; or c
    a.jr_nz(loop_label)
    a.db(0xC9)                           # ret


def emit_setup(a, split=False, block_pattern=False):
    a.label("setup")
    a.db(0xF3)                           # di
    # C-BIOS already provides a valid stack; do not reset SP after the
    # caller's return address has been pushed.

    emit_vdp_reg(a, 0, 0x00)
    emit_vdp_reg(a, 1, 0x60 if split else 0x40)  # display on, IE0 for VBlank polling
    emit_vdp_reg(a, 2, 0x06)             # name table 0x1800
    emit_vdp_reg(a, 3, 0x80)             # colour table 0x2000
    emit_vdp_reg(a, 4, 0x00)             # pattern table 0x0000
    emit_vdp_reg(a, 7, 0x00)             # black backdrop
    emit_vdp_reg(a, 9, 0x80 if split else 0x00)
    emit_vdp_reg(a, 18, 0x00)
    emit_vdp_reg(a, 23, 0x00)
    emit_vdp_reg(a, 25, 0x00)

    emit_palette(a, 1, 0, 7, 0)          # green background/dot
    if block_pattern:
        emit_palette(a, 15, 0, 0, 0)     # black block (HD31-safe)
    else:
        emit_palette(a, 15, 7, 7, 7)     # white foreground
    emit_palette(a, 2, 7, 0, 0)          # red

    emit_vdp_addr(a, 0x0000)
    a.call("copy_patterns")
    emit_vdp_addr(a, 0x1800)
    a.call("copy_names")
    emit_vdp_addr(a, 0x2000)
    a.call("copy_colors")
    a.db(0xC9)


def build(path, split, block_pattern=False):
    a = Asm()
    # MSX cartridge header: AB, init, then ten reserved bytes.
    a.db(ord("A"), ord("B"))
    a.fixups.append((len(a.code), "init", "abs"))
    a.dw(0)
    a.db(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
    assert a.pc == 0x4010
    a.label("init")
    a.call("setup")
    if split:
        # R#19 selects active display line 100 (line zero is 32 in 212-line
        # mode). Poll S#1 for the H-blank pulse, then change colour 1.
        emit_vdp_reg(a, 19, 100)
        emit_vdp_reg(a, 15, 1)           # status register S#1
        a.label("split_loop")
        a.label("wait_fh")
        a.db(0xDB, 0x99, 0xE6, 0x01)     # in a,(0x99); and 1
        a.jr_z("wait_fh")
        emit_palette(a, 1, 7, 0, 0)      # red below the split
        emit_vdp_reg(a, 15, 0)           # S#0 for VBlank polling
        a.db(0xDB, 0x99)                 # discard any stale F from last frame
        a.label("wait_vb")
        a.db(0xDB, 0x99, 0xE6, 0x80)     # in a,(0x99); and 0x80
        a.jr_z("wait_vb")
        emit_palette(a, 1, 0, 7, 0)      # green at the top of next frame
        emit_vdp_reg(a, 15, 1)
        a.jr("split_loop")
    else:
        a.label("forever")
        a.jr("forever")

    emit_setup(a, split, block_pattern)
    emit_copy_to_vram(a, "pattern_data", 2048,
                      "copy_patterns", "copy_patterns_loop")
    emit_copy_to_vram(a, "name_data", 32 * (27 if split else 24),
                      "copy_names", "copy_names_loop")
    emit_copy_to_vram(a, "color_data", 32,
                      "copy_colors", "copy_colors_loop")

    a.label("pattern_data")
    for ch in range(256):
        for row in range(8):
            if block_pattern:
                # Large, high-contrast tiles survive the HD31's scaling and
                # avoid the aliasing that makes one-pixel stripes look solid.
                a.db(0xFF if ch == 1 else 0x00)
            elif row & 1:
                a.db(0x01 << (ch & 7))
            else:
                a.db(0x80 >> (ch & 7))
    a.label("name_data")
    for row in range(27 if split else 24):
        for col in range(32):
            if block_pattern:
                a.db(1 if ((row + col) & 1) == 0 else 2)
            else:
                a.db((row * 32 + col) & 0xFF)
    a.label("color_data")
    for _ in range(32):
        a.db(0xF1)                      # foreground 15, background 1

    data = a.resolve()
    if len(data) > 0x4000:
        raise ValueError("test ROM exceeds 16 KiB: %d" % len(data))
    data.extend(b"\x00" * (0x4000 - len(data)))
    with open(path, "wb") as f:
        f.write(data)
    print(path, len(data))


if __name__ == "__main__":
    build(OUT, False)
    build(OUT_SPLIT, True)
    build(OUT_BLOCKS, False, block_pattern=True)
    build(OUT_SPLIT_BLOCKS, True, block_pattern=True)
