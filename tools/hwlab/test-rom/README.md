# VDP test cartridges

Four small MSX cartridges exercise the V9938 work without a game ROM:

- `VDP_LEGACY.ROM`: detailed SCREEN 1 tile/pattern/colour-table setup with the
  programmable V9938 palette (green background, white glyph dots).
- `VDP_SPLIT.ROM`: the same legacy screen with a raster palette split. R#19 is
  set to active line 100; a polling loop makes colour 1 green above the split
  and red below it, while keeping the machine alive without BIOS calls.
- `VDP_BLOCKS.ROM` and `VDP_SPLIT_BLOCKS.ROM`: the same two tests using an
  8x8 checkerboard of large black/colour blocks. Use these for HD31 HDMI
  captures: the capture device aliases the detailed one-pixel stripes into a
  solid dark image even when the VDP framebuffer is correct. The black tiles
  also avoid the white/colour checkerboard that the HD31 scaler drops.

The cartridges are 16 KiB at `0x4000` and are intentionally self-contained:
they do not use C-BIOS calls and leave interrupts disabled. Their expected
host-rendered output is checked with the same V9938 core as the app.

## Rebuild

```sh
python3 tools/hwlab/test-rom/make_vdp_test_rom.py
```

This writes all four ROMs next to the generator. No Z80 assembler is required.
Never patch the generated images at fixed offsets: the split and non-split
programs have different code/data layouts. Regenerate them with the generator
so labels resolve to the correct addresses.

## Run on the lab board

1. Put the files on the data partition (or let provisioning do it):

   ```sh
   tools/hwlab/hwlab provision \
     --rom tools/hwlab/test-rom/VDP_LEGACY.ROM \
     --rom tools/hwlab/test-rom/VDP_SPLIT.ROM \
     --rom tools/hwlab/test-rom/VDP_BLOCKS.ROM \
     --rom tools/hwlab/test-rom/VDP_SPLIT_BLOCKS.ROM
   ```

2. Disconnect SLAVE, power-cycle, and load one over the CP2102 UART:

   ```sh
   tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_BLOCKS.ROM'
   tools/hwlab/hwlab shot --label vdp-blocks
   tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_SPLIT_BLOCKS.ROM'
   tools/hwlab/hwlab shot --label vdp-split-blocks
   ```

3. For the split image, sample pixels in the active area: rows 0-99 use green
   for colour 1, rows 100-191 use red, and rows 192-211 are the black 212-line
   border. Compare the captured PPM with the host renderer rather than relying
   on a screenshot alone. `VDP` and `VIDEO` report the VDP registers, VRAM
   samples, source-frame hash, and physical framebuffer diagnostics.

## Host check

```sh
bash host-test/run_vdp_test_rom_test.sh
```

The test regenerates all four images, boots each through C-BIOS for 300 MSX2
frames, checks that the CPU remains in cartridge code, and verifies the exact
block placement and green/red raster bands. It uses the same V9938 core as the
bare-metal app.

Expected split registers: `R0=00 R1=60 R2=06 R3=80 R4=00 R9=80 R19=64 R23=00`;
rows 0-99 contain green background pixels and rows 100-191 contain red
background pixels (rows 192-211 are border/blank).
