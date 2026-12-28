# C-BIOS 0.38 payload

Version: C-BIOS 0.38 (2026-12-28)
Source: <https://github.com/cbios/cbios>
Source commit: `4ec024f84916c41ad12000ff61adc73bbe82060d`

Build with:

```sh
tools/cbios/build-0.38.sh
```

The script clones C-BIOS and pasmo when needed, builds with pasmo and copies
the ROMs used by the emulator into this directory. `SHA256SUMS` records the
exact payload.

## What changed for the emulator

- C-BIOS 0.38 includes the clean-room BASIC (MSX BASIC 1.0/2.0/3.0 in the
  MSX1/MSX2/MSX2+ main ROMs) and starts BASIC when no cartridge is present.
- The SUB ROM is now split:
  - `cbios_sub_msx2.rom` for MSX2;
  - `cbios_sub_msx2+.rom` for MSX2+.
  `biosrom.cpp` loads the matching file.
- `cbios_disk.rom` is the WD2793/National disk ROM, `cbios_dos2.rom` is the
  MSX-DOS 2 ROM, and `cbios_kanji.rom`/`cbios_kanji_driver.rom` are included
  for future MSX2+/disk/kanji integration.

For MSX1 and MSX2, the loader places `cbios_disk.rom` in slot 3-1 and the core
attaches its WD2793-compatible controller at the National register window
(`0x7FB8-0x7FBC`). Drive A can mount one raw floppy image; a missing image
leaves an empty, not-ready drive and C-BIOS returns to Disk BASIC. Sector
writes are queued and written back through the host filesystem. The MSX1/MSX2
overlay's **DISK FROM FILE** row browses `.dsk` images and inserts the selected
image in drive A without rebooting, so multi-disk games can continue. Press
**ALT+F12** to reboot and boot the inserted disk without a cartridge. Use an
8.3 leaf name for writable images (for example `DISK.DSK`); long leaf names are
mounted read-only so the Circle FAT writer cannot rename them.

## Card installation

Copy the contents of this directory into `BIOS/` on the SD data partition
(keeping any local machine-specific files such as `colecovision.rom`). The
loader expects these names:

| Machine | Files |
|---|---|
| MSX1 | `cbios_main_msx1.rom`, `cbios_logo_msx1.rom`, `cbios_disk.rom` |
| MSX2 | `cbios_main_msx2.rom`, `cbios_logo_msx2.rom`, `cbios_sub_msx2.rom`, `cbios_disk.rom` |
| MSX2+ | `cbios_main_msx2+.rom`, `cbios_logo_msx2+.rom`, `cbios_sub_msx2+.rom`, `cbios_music.rom` (disk layout is reserved for the gated MSX2+ profile) |

The old `cbios_sub.rom` is not part of C-BIOS 0.38.

C-BIOS 0.38 fixes Disk BASIC file numbers 7 and higher: they now return
`Bad file number` instead of potentially restarting the machine and damaging
the disk in drive B.

## Changelog/version mapping

The upstream 0.38 changelog confirms this machine-to-ROM mapping:

| Machine | Main ROM / BASIC | SUB ROM | Other ROMs |
|---|---|---|---|
| MSX1 | `cbios_main_msx1.rom` / BASIC 1.0 | none | `cbios_logo_msx1.rom`; optional `cbios_disk.rom` in 3-1 with RAM in 3-0 |
| MSX2 | `cbios_main_msx2.rom` / BASIC 2.0 | `cbios_sub_msx2.rom` | `cbios_logo_msx2.rom`; `cbios_disk.rom` in 3-1 |
| MSX2+ | `cbios_main_msx2+.rom` / BASIC 3.0 | `cbios_sub_msx2+.rom` | `cbios_logo_msx2+.rom`, `cbios_music.rom` |

The changelog also notes that BASIC is present in every machine, that Disk
BASIC is available on machines with a disk drive, and that the 0.36 split
SUB-ROM names remain required in 0.38. Our payload is built from the 0.38
release commit `4ec024f84916c41ad12000ff61adc73bbe82060d`; the host tests
verify the MSX1 1.0 and MSX2 2.0 prompt strings, and the MSX2+ 3.0 prompt
under the MSX2 core profile.

## Host verification

From the repository root:

```sh
sh host-test/run_cbios_basic_boot_test.sh
```

This boots the MSX1, MSX2 and MSX2+ C-BIOS ROM sets to their clean-room BASIC
prompts. The MSX2+ check runs the ROM set on the MSX2 core profile; MSX2+
machine qualification remains a separate, unfinished gate.

Disk integration checks:

```sh
sh host-test/run_disk_fdc_test.sh
sh host-test/run_cbios_disk_boot_test.sh
```

The first exercises the WD2793 register window, CHS reads/writes, write-protect
and record-not-found handling. The second boots a generated 720 KiB boot disk
through C-BIOS and verifies the no-media fallback to Disk BASIC.
