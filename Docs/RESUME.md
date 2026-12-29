# Resume checkpoint — MSX2 / v2.0

Last updated: 2026-12-29

This is the handoff point for continuing the MSX2 release work without the
chat history. `Docs/MSX2_COMPLETION.md` remains the authoritative release gate;
this file records the current branch, hardware, and next actions.

## Repository state

- Remote: `git@github.com:matheusjgsantos/BlueberryMSX-BareMetal.git`.
- Active branch: `feature/modular-emulation-architecture`. The handoff
  documentation commit contains this file; the latest functional commit is
  `4b7283d Add msx.ini framebuffer resolution override`.
- Previous functional commit: `30f0ce8 Complete virtual FDC timing, two-drive
  media and track codec`.
- Stable branch: `main` at `8205529`; `release/v1.0/` is unchanged. Do not
  merge or tag v2.0 until the gate below is closed.
- Parked USB-floppy branch: `parked/usb-floppy-teac` at `094c9af` (`Park TEAC
  USB floppy support after read-boot validation`). It contains the TEAC
  read/A:-boot work and is intentionally not part of the active MSX2 line.
- Do not commit the pre-existing untracked `tools/hwlab/relay/` directory.
  Untracked `test-images/hwlab-runs/` directories are lab evidence, not source.

## What landed on the active branch

### Virtual FDC and two-drive media (`30f0ce8`)

- Independent A/B media, dirty state, locking and writeback.
- `disk.driveb` / `disk.b` in `msx.ini`.
- Time-driven WD2793 seek/step/restore and DRQ, LOST-byte status.
- Standard IBM-style 6250-byte Read Track/Write Track codec for 512-byte
  sectors.
- Regenerated `WRTEST.DSK` now disables interrupts and handshakes DRQ per byte.
  SHA-256
  `a0c970e603ae905ab5951f8e3ca4e87d555eaad730df57dc604098c6abaa23ba`.
- Full documented host suite passes, including `disk_fdc_test` and
  `cbios_disk_boot_test` normally and under ASan/UBSan.

### Framebuffer resolution (`4b7283d`)

- `msx.ini` accepts `video.width` and `video.height`. Both are required and
  validated; `CScreenDevice::Resize()` runs before `VDPBlit_Init()`.
- `cmdline.txt` `width=`/`height=` still works, but `msx.ini` takes precedence.
- Physical HDMI timing remains a `config.txt`/EDID setting.
- Recommended presets: 640x480, 800x600, and 1024x768 as an output timing
  with an 800x600 framebuffer. A native 1024x768 framebuffer measured
  `blit_avg_us=17788` on CM4S, above the 16.7 ms 60 Hz budget.
- Hardware evidence: `test-images/2026-12-29-video-resolution/README.md`.

## Build and test commands

Run the host suite from the repository root:

```sh
bash host-test/run_v9938_test.sh
bash host-test/run_vdp_test_rom_test.sh
sh host-test/run_vdp_advanced_test_rom_test.sh
sh host-test/run_vdp_hw_verification_test.sh
sh host-test/run_msx2_mapper_test.sh
sh host-test/run_msx2_rtc_test.sh
sh host-test/run_msx1_boot_test.sh
sh host-test/run_msx2_boot_test.sh
sh host-test/run_cbios_basic_boot_test.sh
sh host-test/run_disk_fdc_test.sh
sh host-test/run_cbios_disk_boot_test.sh
sh host-test/run_coleco_machine_test.sh
sh host-test/circle_fat/run_fat_path_test.sh
```

The framebuffer blit test is built separately with
`gcc -O1 -Wall -Wextra -Isrc/app host-test/framebuffer_blit_test.c -o /tmp/framebuffer_blit_test`.

Circle builds use the isolated trees and must rebuild the USB library when
switching variants:

```sh
# Pi 3
make -C /data/Projects/MSX/circle-msx2-build/lib/usb clean
make -C /data/Projects/MSX/circle-msx2-build/lib/usb -j4
make -C src/app clean RASPPI=3 CIRCLEHOME=/data/Projects/MSX/circle-msx2-build
make -C src/app -j4 RASPPI=3 CIRCLEHOME=/data/Projects/MSX/circle-msx2-build

# Pi 4 xHCI
make -C /data/Projects/MSX/circle-v9938-test-build/lib/usb clean
make -C /data/Projects/MSX/circle-v9938-test-build/lib/usb -j4
make -C src/app clean RASPPI=4 CIRCLEHOME=/data/Projects/MSX/circle-v9938-test-build
make -C src/app -j4 RASPPI=4 CIRCLEHOME=/data/Projects/MSX/circle-v9938-test-build

# CM4S DWC2
make -C /data/Projects/MSX/circle-v9938-test-build/lib/usb clean
make -C /data/Projects/MSX/circle-v9938-test-build/lib/usb -j4 CM4S_DWHCI=1
make -C src/app clean RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME=/data/Projects/MSX/circle-v9938-test-build
make -C src/app -j4 RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME=/data/Projects/MSX/circle-v9938-test-build
```

Restore `src/app` to the Pi 3 configuration after a build session. Current
build results at the handoff:

- Pi 3: 622,056 B, `_end=0x001b7230`, SHA-256
  `60f2fec4ba1303208360c73366f918cd75975eee1c693039c84c536a58e44437`.
- Pi 4 xHCI: 670,056 B, `_end=0x001c2e38`, SHA-256
  `67d4a694dfea914e8efe37a488b49cc523687db46964190e247b9117b268aae2`.
- CM4S DWC2: 652,896 B, `_end=0x001beb38`, SHA-256
  `e22a8bbee040e5502d15ab96c208e555586579b6b6367af5b211e9bfa1ef9745`.

## SD card prepared for the next hardware session

A new 14.9 GB card was written on `lattepanda.local` as `/dev/sdb` and
verified file-by-file. It has not yet been boot-tested in a Pi.

- MBR, 512 MiB FAT32 `MSXBOOT`, remainder FAT32 `MSXDATA`.
- `MSXBOOT`: firmware, `config.txt`, `cmdline.txt`, `msx-pi3.img`,
  `msx-pi4.img`, `msx-cm4s.img`, and the Pi 3 `msx.img` alias.
- `MSXDATA`: C-BIOS 0.38 `BIOS/`, `msx.ini`, `README.txt`.
- `config.txt` uses generic EDID display handling and selects
  `msx-cm4s.img` under `[cm4]`, `msx-pi4.img` under `[pi4]`, and
  `msx-pi3.img` under `[pi3]`/`[pi02]`.
- `msx.ini`: `machine=msx2`, `msxbus=on`, `bootlog=on`,
  `video.width=800`, `video.height=600`, `mfrprobe=off`.
- Note that `msxbus=on` disables UART; set `msxbus=off` for serial control.
- Staging copy: `/tmp/msx-sd-staging` on the development host. `/tmp` is not
  durable; the card itself is the authoritative copy.

The CM4S board was also used for the resolution test with image SHA-256
`9d096ef6aed77052271913d017386f688c278652773d541134c3e001641fb3c0`.
Its original `msx.ini` was restored after that test.

## Parked physical USB floppy

The TEAC USB floppy is parked until the Adafruit Floppy FeatherWing arrives.
The parked branch has working TEAC read/A:-boot fixes (offset advancement,
queued-URB timeout removal, free-running timeout clock, 32 KiB reads), but
2DD/720 KB writeback was not qualified. Do not resume the old writable-disk
test or promote those images. The active branch still contains older USB
code, so v2.0 must either explicitly exclude/disable USB floppy or merge and
finish the parked work.

## v2.0 release blockers

`Docs/MSX2_COMPLETION.md` still has three unchecked mandatory items:

1. External superimposition (V9938 video input) is not implemented.
2. The disk gate remains open for exact rotational timing, copy-protection/raw
   formats, and final hardware verification of the new FDC paths. MSX2+ disk
   layout can be deferred only by explicitly descoping MSX2+.
3. BIOS/BASIC/firmware expectations still need final-image hardware coverage
   across the board-family matrix.

Many VDP/mapper/RTC/physical-slot items also carry hardware-pending notes.
Some older evidence exists, but it is not all on the current final code.
MSX2+ remains gated.

Before release, either implement the remaining gate items or formally
descope them in `Docs/MSX2_COMPLETION.md`; do not silently ship them.

## Next actions

1. Boot-test the prepared SD card on CM4S, then run the final hardware matrix
   on Zero 2 W, Pi 3, CM3/CM3+, Pi 4/400 and CM4S.
2. Decide the USB-floppy scope for v2.0: exclude/disable it, or merge and
   finish the parked branch after FeatherWing hardware is available.
3. Close or explicitly descope the three unchecked MSX2 gate items and update
   the document with final-image evidence.
4. Create `release/v2.0/` with separate Pi 3, Pi 4 xHCI and CM4S DWC2 images,
   C-BIOS 0.38, `config.txt`, `msx.ini`, and `SHA256SUMS`.
5. Update `RELEASE.md`, merge to `main`, and tag only after the hardware gate
   is satisfied.

## Pending documentation request

Add a Credits/Acknowledgements section linking the `zerobas`, C-BIOS and
`Circle-rpi` repositories. Verify the exact upstream URLs from the existing
references/remotes before publishing; this was requested on 2026-12-29 and is
not a functional release blocker.