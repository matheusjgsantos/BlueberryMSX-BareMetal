# C-BIOS 0.37 payload

Version: C-BIOS 0.37 (2026-12-27)
Source: <https://github.com/cbios/cbios>
Source commit: `dce609cd8ccac490addb14e7ad3ab3c6d5d7f13b`

Build with:

```sh
tools/cbios/build-0.37.sh
```

The script clones C-BIOS and pasmo when needed, builds with pasmo and copies
the ROMs used by the emulator into this directory. `SHA256SUMS` records the
exact payload.

## What changed for the emulator

- C-BIOS 0.37 includes the clean-room BASIC (MSX BASIC 1.0/2.0/3.0 in the
  MSX1/MSX2/MSX2+ main ROMs) and starts BASIC when no cartridge is present.
- The SUB ROM is now split:
  - `cbios_sub_msx2.rom` for MSX2;
  - `cbios_sub_msx2+.rom` for MSX2+.
  `biosrom.cpp` loads the matching file.
- `cbios_disk.rom` is the WD2793/National disk ROM, `cbios_dos2.rom` is the
  MSX-DOS 2 ROM, and `cbios_kanji.rom`/`cbios_kanji_driver.rom` are included
  for future MSX2+/disk/kanji integration.

For MSX2, the loader places `cbios_disk.rom` in slot 3-1 and the core attaches
its WD2793-compatible controller at the National register window
(`0x7FB8-0x7FBC`). Drive A can mount one raw floppy image; a missing image
leaves an empty, not-ready drive and C-BIOS returns to Disk BASIC. Sector
writes are queued and written back through the host filesystem. The MSX2
overlay's **DISK FROM FILE** row browses `.dsk` images, mounts the selection in
drive A and reboots without a cartridge. Use an 8.3 leaf name for writable
images (for example `DISK.DSK`); long leaf names are mounted read-only so the
Circle FAT writer cannot rename them.

## Card installation

Copy the contents of this directory into `BIOS/` on the SD data partition
(keeping any local machine-specific files such as `colecovision.rom`). The
loader expects these names:

| Machine | Files |
|---|---|
| MSX1 | `cbios_main_msx1.rom`, `cbios_logo_msx1.rom` |
| MSX2 | `cbios_main_msx2.rom`, `cbios_logo_msx2.rom`, `cbios_sub_msx2.rom`, `cbios_disk.rom` |
| MSX2+ | `cbios_main_msx2+.rom`, `cbios_logo_msx2+.rom`, `cbios_sub_msx2+.rom`, `cbios_music.rom` (disk layout is reserved for the gated MSX2+ profile) |

The old `cbios_sub.rom` is not part of C-BIOS 0.37.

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
