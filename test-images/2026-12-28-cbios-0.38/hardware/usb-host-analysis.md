# TEAC USB floppy: host-side analysis (2026-12-28)

The drive and 720 KB MSX disk were connected to `lattepanda.local` and inspected
read-only. This gives the emulator a known-good reference for the same media.

## Device

- `/dev/sda`, model `TEACV0.0`, USB ID `0644:0000`
- 720 KiB, 1440 logical sectors of 512 bytes, no partition table
- USB full-speed, Mass Storage / UFI (`bInterfaceClass=8`, `bInterfaceSubClass=4`,
  `bInterfaceProtocol=0` = CBI)
- Endpoints: bulk IN `0x82`, bulk OUT `0x01`, interrupt IN `0x83` (2 bytes)
- Linux driver: `usb-storage`

## Disk contents

Image SHA-256: `cc63545af4d0494fc0e9f59c109410caedb6e181bf00c5ca710196dd65eb8b77`
(local copy: `/tmp/msx-disk.img`).

The boot sector is Nextor 2.0 / FAT12: 2 sectors/cluster, 112 root entries,
media descriptor `0xF9`, 3 sectors/FAT, 9 sectors/track, 2 heads, 1440 sectors.
Linux mounts it read-only as `msdos`; `mdir` lists 56 files (387,351 bytes used,
302,080 bytes free). The volume label is `GOLDDISK#2`; files include
`AUTOEXEC.BAS`, `MSXDOS.SYS`, `COMMAND.COM`, `GOLDDISK.*`, `SLRACE.*`,
`SPACTRAX.*`, `TESTCARD.*` and others.

The emulator boots this image through `disk.drivea=USBTEST.DSK` (MSX2,
`pc=64ED`), so the Nextor filesystem and 720 KB image are compatible with the
emulated WD2793/C-BIOS path.

## USB command sequence observed on xHCI

`usbmon` captures show CBI commands in the class control request data phase,
with command status returned on the interrupt IN endpoint:

- `0x12` INQUIRY
- `0x25` READ CAPACITY -> 1440 blocks
- `0x5A` MODE SENSE(10)
- `0x1E` PREVENT/ALLOW MEDIUM REMOVAL
- `0x03` REQUEST SENSE
- `0x00` TEST UNIT READY (polled until it returns status `0000`)
- `0x28` READ(10), with both 1-sector and multi-sector transfers

Kernel messages while probing included `Write Protect is on` and a capacity
change `1440 -> 0 -> 1440` over roughly six seconds. The mode-sense data
(`00 46 02 80`) and `/sys/block/sda/ro` both report write protection.

## Emulator implications

- Wait for media/capacity to settle after enumeration; an immediate probe lands
  in the capacity-change window.
- Issue READ CAPACITY before adopting the image.
- Match the host's 512-byte/multi-sector READ(10) pattern.
- Respect media write protection when deciding whether to mount writable.
- The TEAC works on the lattepanda's xHCI controller, but on the Waveshare
  CM4S its read fails with DWHCI `Transaction failed (status 0xA)`. The USB-A
  port is behind the LAN9514 hub, so this is a split-transaction path issue.
  Drive detection, timeout handling and boot safety are implemented; a
  compatible hub/direct USB path is still needed for live A: media access.
