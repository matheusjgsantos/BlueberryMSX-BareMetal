# Pi 3 performance budget, XGA external-display profile

Date: 2026-12-18
Board: Waveshare CM3+ / Pi 3 lab
Image: `src/app/msx.img`, 603,048 bytes
SHA-256: `05203ea6df824fda647d970320757dc4b3b05b3244a3a66a0e176a5f3a22465c`

## Configuration

Current profile note: `tools/hwlab/external-display/` now leaves HDMI
mode/hotplug/drive/boost/overscan at firmware defaults and does not force a
framebuffer size; the app defaults to 800x480. The measurements below were
collected with the previous fixed XGA/640x480 profile. A later default-mode
check measured ~60 FPS with a 5.6 ms blit at 800x480, so the performance
conclusion is unchanged.

Measured configuration:

- HDMI output: VESA DMT 1024x768 at 60 Hz (`hdmi_group=2`, `hdmi_mode=16`)
- Internal framebuffer: 640x480 (`cmdline.txt`), scaled to XGA by the Pi
- `disable_overscan=1`

A native 1024x768 software framebuffer misses the frame budget on Pi 3.
The XGA output mode is preserved; only the internal framebuffer is smaller.

## Method

The app's `PERF` UART command reports the number of rendered frames and the
average/max VDP render and framebuffer blit time since the previous call.
For each row the command was read once to reset the accumulators, a
10-15 second interval elapsed, and it was read again. FPS is rendered frames
divided by the measured wall-clock interval. Render/blit times exclude CPU
emulation and audio, which are included in the FPS measurement.

## Results

| Workload | FPS | render avg | blit avg |
|---|---:|---:|---:|
| C-BIOS menu | 59.98 | 1.06 ms | 4.95 ms |
| Zanac Ex | 60.04 | 2.72 ms | 4.93 ms |
| Space Manbow | 60.04 | 1.06 ms | 4.96 ms |
| Aleste | 59.96 | 1.12 ms | 4.98 ms |
| Xevious | 60.03 | 1.13 ms | 4.97 ms |
| XeGrader trial | 60.00 | 1.06 ms | 4.97 ms |
| Brunilda | 59.97 | 2.40 ms | 4.94 ms |
| VDP_512.ROM | 60.06 | 1.71 ms | 4.93 ms |
| VDP_INTERLACE.ROM | 59.96 | 1.07 ms | 4.96 ms |

The C-BIOS steady-state SB telemetry also reports `fps100=6000`,
`work=10446 us`, `wmax=10763 us`.

## Optimizations measured

- Letterboxed RGB565 blit: one source-x lookup per output column and two
  pixels per 32-bit framebuffer store. 640x480 blit dropped from ~9.2 ms to
  ~4.95 ms.
- VDP raster: per-line palette expansion hoisted out of the pixel loop and
  packed 2bpp/4bpp fast paths (SCREEN 5/6/7) replace per-dot address/shift
  helpers. VDP_512 render dropped from ~11.5 ms to ~1.7 ms; Brunilda from
  ~13.7 ms to ~2.4 ms.
- Heartbeat diagnostics that scanned all VRAM and the framebuffer every 120
  frames are now skipped after the serial kill switch, removing ~90 ms
  periodic stalls.

## Host verification

- `bash host-test/run_v9938_test.sh`
- `sh host-test/run_vdp_hw_verification_test.sh`
- `sh host-test/run_vdp_advanced_test_rom_test.sh`
- `sh host-test/run_msx2_boot_test.sh`
- `sh host-test/run_msx1_boot_test.sh`
- `sh host-test/run_mapper_policy_test.sh`
- `sh host-test/run_msx2_mapper_test.sh`
- `gcc -O1 -Wall -Wextra -Isrc/app host-test/framebuffer_blit_test.c ...`

All passed. `make -C src/app RASPPI=3` passed; `_end=0x001b27f0 <= 0x208000`.
