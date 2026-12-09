# VDP test cartridges

Two small MSX cartridges exercise the V9938 work without a game ROM:

- `VDP_LEGACY.ROM`: SCREEN 1 tile/pattern/colour-table setup with the
  programmable V9938 palette (green background, white glyph dots).
- `VDP_SPLIT.ROM`: the same legacy screen with a raster palette split. R#19 is
  set to active line 100; a polling loop makes colour 1 green above the split
  and red below it, while keeping the machine alive without BIOS calls.

The cartridges are 16 KiB at `0x4000` and are intentionally self-contained:
they do not use C-BIOS calls and leave interrupts disabled. Their expected
host-rendered output is checked with the same V9938 core as the app.

## Rebuild

```sh
python3 tools/hwlab/test-rom/make_vdp_test_rom.py
```

This writes `VDP_LEGACY.ROM` and `VDP_SPLIT.ROM` next to the generator. No Z80
assembler is required.

## Run on the lab board

1. Put the files on the data partition (or let provisioning do it):

   ```sh
   tools/hwlab/hwlab provision \
     --rom tools/hwlab/test-rom/VDP_LEGACY.ROM \
     --rom tools/hwlab/test-rom/VDP_SPLIT.ROM
   ```

2. Disconnect SLAVE, power-cycle, and load one over the CP2102 UART:

   ```sh
   tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_LEGACY.ROM'
   tools/hwlab/hwlab shot --label vdp-legacy
   tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_SPLIT.ROM'
   tools/hwlab/hwlab shot --label vdp-split
   ```

3. For the split image, sample pixels in the active area: rows above 100 use
   the green palette entry; rows below use red. Compare the captured PPM with
   the host renderer rather than relying on a screenshot alone.

## Host check

A temporary harness outside the repository loads C-BIOS and the cartridge into
an MSX2 machine, runs 300 frames, and writes a raw RGB frame to
`/tmp/cc/rom_frame.raw`:

```sh
# Build the same sources as run_msx2_boot_test.sh, then pass a ROM path.
/tmp/cc/rom_boot_test tools/hwlab/test-rom/VDP_SPLIT.ROM
```

Expected VDP registers for the split ROM: `R0=00 R1=60 R2=06 R3=80 R4=00
R9=80 R19=64 R23=00`; rows 0-99 contain green background pixels and rows
100-191 contain red background pixels (rows 192-211 are border/blank).
