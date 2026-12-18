# Pi 4 / CM4S validation

Date: 2026-12-18
Branch: `feature/modular-emulation-architecture`
Base commit: `4b21c49` (plus the CM4S DWC2 USB build in `tools/hwlab/cm4s-dwc2/`)

## Hardware

The lab carrier is a Waveshare CM3+ board fitted with a **Compute Module 4S
1 GB** (BCM2711). Circle identifies it as `Compute Module 4S 1GB`.

## Final image

`msx-pi4.img` (634,272 bytes), SHA-256
`4d50255e28483fdd2f1d0e08f03e61639fba9d5a8bc13f7d740ed7e1844aca13`.
`_end=0x001ba278 <= 0x208000`; 0 `sdhost` symbols (Pi 4 EMMC2 path).
It was clean-built for the CM4S DWC2 USB variant in the isolated Circle tree
`/data/Projects/MSX/circle-v9938-test-build` using `CM4S_DWHCI=1` and the
reproducible patch in `tools/hwlab/cm4s-dwc2/`. The tree also carries the
current Circle FAT/USB platform changes. `armstub7-rpi4.bin` and the generic
external-display `config.txt`/`cmdline.txt` are included. `src/app` was then
clean-rebuilt back to `RASPPI=3` so the working tree does not retain Pi 4
objects. A standard Pi 4B/CM4 image must be built without `CM4S_DWHCI`.

The card was provisioned boot-partition-only. The original CM4 boot failure
was diagnosed as a missing `msx-pi4.img` and `armstub7-rpi4.bin`; both were
restored.

## Important lab findings

- **HD31 must be streaming before power-on.** If the HD31 is idle, the Pi 4
  firmware reports `HDMI0:EDID error reading EDID block 0` and the emulator
  stalls during display initialization, with no UART control response. Start
  `hwlab record`/`ffmpeg` first, then power the board. A normal monitor with
  always-present EDID does not have this lab artifact.
- **CM4S uses DWC2 USB.** Circle 51's normal RASPPI=4 xHCI driver cannot
  see the CM4S controller. The opt-in `tools/hwlab/cm4s-dwc2/` patch builds
  the existing DWC2 host driver for RASPPI=4; it enumerates the carrier hub
  and Microsoft wireless keyboard receiver and is verified with physical
  key input. Standard Pi 4B/CM4 builds keep the normal xHCI path.
- **CM4S audio defaults to HDMI.** AUTO does not produce HDMI audio on CM4S
  (the module has no 3.5 mm jack). `src/app/kernel.cpp` now arms the existing
  deferred `m_nAudioDestReq` path for CM4S, so the scheduler loop applies
  `SetOutput(MSX_OUTPUT_HDMI)` after VCHIQ starts.
- The HD31 needs the forced lab HDMI timing (`tools/hwlab/uart-dev/`) for
  audio capture. With generic EDID the video is correct but the HD31 does not
  provide a usable audio EDID. A normal HDMI display with audio EDID remains
  the release configuration.

## Final VDP matrix (generic external-display profile)

| Workload | FPS | Evidence |
|---|---:|---|
| `VDP_512.ROM` | 59.76 | `C100=A5`, VDP hash `7A3BD3C5`, all eight 64-dot bands |
| `VDP_INTERLACE.ROM` | 59.86 | `C100=01`, `C101=01`, `C103=8E`, hash `D66BEDC5` |
| `VDP_COMMAND.ROM` | 60.02 | `C100=A5`, hash `7E919DC5` |
| `VDP_REG_SPLIT.ROM` | 60.01 | hash `75AD49C5`; band samples match host render |

Screenshots are in `screenshots/`. The register-split capture was checked by
sampling the centre of each band (top red/blue, middle green/black, blank
blue, bottom white) because the HD31's scaler geometry changes between
sessions. The earlier full-frame comparison on Pi 3 remains in
`test-images/2026-12-18-vdp-register-verification/`.

## Final game matrix (generic external-display profile)

All 16 titles booted from the data partition (`ROM <path>`), stayed in game
code, produced non-C-BIOS video and held ~60 FPS. `final-game-results.jsonl`
has the complete UART state and `PERF` data; screenshots are in
`screenshots/game-*.png`.

| Title | Path | FPS |
|---|---|---:|
| Zanac Ex | `ROMS/MSX2/zanacex.rom` | 60.01 |
| Space Manbow | `ROMS/MSX2/SPMANBOW.ROM` | 60.11 |
| Aleste | `ROMS/MSX2/ALESTE.ROM` | 60.06 |
| Xevious | `ROMS/MSX2/XEVIOUS.ROM` | 59.94 |
| XeGrader trial | `ROMS/MSX2/XGR1Trial.rom` | 60.03 |
| Brunilda | `ROMS/MSX2/brunilda.rom` | 60.06 |
| V-Killer | `ROMS/MSX2/VKILLER.ROM` | 59.90 |
| Gradius | `ROMS/MSX1/GRADIUS.ROM` | 60.11 |
| Nemesis 3 | `ROMS/MSX1/NEMESIS3.ROM` | 60.03 |
| Pac-Man | `ROMS/MSX1/PACMAN.ROM` | 60.06 |
| The Goonies | `ROMS/MSX1/GOONIES.ROM` | 60.02 |
| F1 Spirit | `ROMS/MSX1/F1SPIRIT.ROM` | 59.96 |
| Salamander | `ROMS/MSX1/salamand.rom` | 59.95 |
| Desolato | `ROMS/MSX1/desolato.rom` | 59.78 |
| F1 Spirit II | `ROMS/MSX1/f1spiri2.rom` | 60.03 |
| Hero | `ROMS/MSX1/hero.rom` | 60.05 |

C-BIOS menu `PERF` on the same image measured 59.99 FPS with about 0.54 ms
render and 7.76 ms blit at 800x480.

## Input, SD, capture and audio

- UART `HOLD SPACE 500` on Space Manbow changed `VIDEO` from
  `different=862 hash=5378DDA2` to `different=8321 hash=5256C213`, proving
  the emulated input path. Physical USB was then verified on the DWC2 build:
  the receiver enumerated as `USB keyboard ready`, and the user pressed SPACE
  on the attached keyboard and confirmed Space Manbow started. `PERF` after
  the serial-off point measured 59.96 FPS with the keyboard attached.
- SD reads are proven by the 16 ROMs above and by C-BIOS/ROM loading from
  `emmc1-2`.
- `SHOT` (ALT+F10) produced new `F00004F9` and `F00006DF` PPM/VDS/CMD
  triplets. They are preserved in `captures/`; `F00006DF.PPM` is a valid
  256x212 binary PPM and the VDS/CMD files are non-empty. The configured
  `MSX/CAPTURE` directory was unavailable, so the kernel used its documented
  root fallback and logged `UI: capture files written`.
- Audio was captured with the forced lab HDMI timing and the CM4S HDMI
  default: `spmanbow-audio.wav` has 468,848 non-zero samples out of
  478,782 (97.9%), peak 11588. For comparison, the generic-EDID HD31 capture
  was silent, and the earlier AUTO-destination capture was also silent.
- `captures/BOOT.LOG` was collected from the data partition. It contains the
  boot stages, ROM loads, PACE/PSG/SB telemetry and capture log lines.

## Files

- `msx-pi4.img`, `armstub7-rpi4.bin`, `config.txt`, `cmdline.txt`,
  `SHA256SUMS` - final CM4S image/configuration.
- `../../tools/hwlab/cm4s-dwc2/` - reproducible DWC2 patch and build steps.
- `final-vdp-results.jsonl`, `final-game-results.jsonl` - final-image matrix.
- `post-check-results.json`, `final-input-capture.json` and `*.wav` -
  input/capture/audio checks.
- `screenshots/` - C-BIOS, VDP and game captures.
- `captures/` - PPM/VDS/CMD triplets and `BOOT.LOG`.

Release artifacts were not modified.