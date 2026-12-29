# C-BIOS 0.38 test images (2026-12-28)

Development bundle for the C-BIOS 0.38 loader update. **Not a release.**
The host regression suite and clean Circle builds are complete, and the C-BIOS
0.38 CM4S checks passed. Physical USB-floppy write support is parked pending
replacement hardware; `release/v1.0/` is unchanged.

## Images

| File | Target | Build |
|---|---|---|
| `msx-pi3.img` | Pi Zero 2 W, Pi 3A+/3B+, CM3/CM3+ | `RASPPI=3`, isolated Circle tree `/data/Projects/MSX/circle-msx2-build` |
| `msx-pi4.img` | Pi 4B, CM4, Pi 400 | `RASPPI=4`, standard xHCI USB |
| `msx-pi4-cm4s-dwc2.img` | CM4S | `RASPPI=4 CM4S_DWHCI=1`; use with `[cm4] otg_mode=1` |

Build results:

- Pi 3: 612,968 bytes, `_end=0x001b4eb0`.
- Pi 4 xHCI: 660,520 bytes, `_end=0x001c08f8`.
- CM4S DWC2: 643,232 bytes, `_end=0x001bc578`.
- All are below Circle's `0x208000` kernel limit. The only compiler warnings
  were the existing `ARM_ALLOW_MULTI_CORE` redefinitions.

The Pi 4 tree's USB library must be rebuilt for the selected variant; mixing
xHCI and DWC2 archives causes a link failure. The images above were produced
from clean app builds after rebuilding `lib/usb` for the matching variant.

## BIOS payload

Copy the contents of `bios/cbios-0.38/` into `BIOS/` on the **data
partition**, preserving unrelated local files. In particular, C-BIOS 0.38
requires the split `cbios_sub_msx2.rom` / `cbios_sub_msx2+.rom` names; the old
`cbios_sub.rom` is not part of this release.

The payload's exact SHA-256 sums are in `bios/cbios-0.38/SHA256SUMS`.

## Host verification

Passed on 2026-12-28:

- `run_v9938_test.sh` (V9938, conformance, raster split, command and
  incremental-command tests)
- `run_vdp_test_rom_test.sh`
- `run_vdp_advanced_test_rom_test.sh`
- `run_vdp_hw_verification_test.sh`
- `run_msx2_mapper_test.sh`
- `run_msx2_rtc_test.sh`
- framebuffer blit test
- `run_msx1_boot_test.sh`
- `run_msx2_boot_test.sh`
- `run_cbios_basic_boot_test.sh` (MSX1, MSX2 and MSX2+ ROM-set BASIC prompts)
- `run_disk_fdc_test.sh` (National WD2793 registers and sector read/write/errors)
- `run_cbios_disk_boot_test.sh` (generated boot disk and no-media fallback)
- `run_coleco_machine_test.sh`
- Circle FAT16/FAT32 path test (102 files, no cross-links)
- C-BIOS 0.38 payload rebuild from pinned C-BIOS/pasmo commits: all ROMs and
  `SHA256SUMS` match byte-for-byte.

## Hardware verification

CM4S verified the C-BIOS 0.38 payload, BASIC boot, non-resetting DSK insertion,
and explicit ALT+F12 disk boot. USB development builds also enumerated the TEAC
as `ufd1`, adopted a 720 KB disk as A:, and booted its software; the DWHCI split
path makes the copy slow. Physical 2DD/720 KB write support was not qualified
and is parked pending replacement hardware (an Adafruit Floppy FeatherWing).
The final parked image set has not yet had a physical write-persistence test.
See `hardware/README.md` for UART and image checksums.

CM4S passed: BASIC (no media), cartridge boot, MSX1 and MSX2 disk boot,
exact sector writeback, and long-name read-only protection. Disk insertion via
the overlay or UART is non-resetting, allowing multi-disk swaps; ALT+F12 is
the explicit reboot. See `hardware/README.md` for the evidence and
UART/PEEK results. The remaining board families should be checked with the
procedure below:

1. Ensure HDMI is selected (`ignore_lcd=1` in `config.txt` for the HDMI
   capture setup; DSI uses `ignore_lcd=0`).
2. Install the matching image boot-only and copy the C-BIOS 0.38 payload to
   `BIOS/` on the data partition.
3. Verify MSX1 and MSX2 reach the clean-room BASIC prompt with no cartridge.
4. Verify a cartridge still boots through the C-BIOS 0.38 slot search.
5. Optional disk check: copy `DISK.DSK` to the data partition and set
   `disk.drivea=DISK.DSK` in `msx.ini`. The generated boot sector copies
   a marker and loops at `C029`; `PEEK C200` should return `44` (`'D'`).
   Removing `disk.drivea` should return to the Disk BASIC prompt. For the
   write-path check, use `WRTEST.DSK` instead: its boot sector writes a
   known pattern to sector 2 and stores `W` at `C210`; after writeback the
   image must contain that pattern at offset 512. Use 8.3 leaf names for
   writable images; long names are mounted read-only because Circle's FAT
   writer would otherwise rename them. The overlay's **DISK FROM FILE** row
   (MSX1/MSX2) opens the same browser filtered to `.dsk` files, and the UART
   `DISK <path>` command selects the same media. Both insert the image without
   rebooting so multi-disk games can continue; press **ALT+F12** (or send the
   remote F12 action) to reboot/boot from the inserted disk.
6. Record board, image SHA-256, UART log, capture and result here.

This bundle also includes the National WD2793 disk controller and raw-image
media path. Track formatting, exact rotational timing and the MSX2+ disk layout
remain open; the whole-disk release gate is not complete.
