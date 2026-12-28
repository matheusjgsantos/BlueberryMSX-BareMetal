# C-BIOS 0.38 hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (641,696 bytes,
SHA-256 `c6e6340153af426f242169b7dfc0c9c5c0b81ccae048f7a7b478fd1ddd0950a7`).
The BIOS payload was installed from `bios/cbios-0.38/`; `cbios_disk.rom`
readback matched SHA-256 `51e8553c7f624cffe54d6ab203e821ac507b19d84c0ba70a4eeec87687e67095`.

| Check | Result |
|---|---|
| C-BIOS 0.38 BASIC, no disk configured | PASS: machine booted MSX2 BASIC with `pc=113C`. |
| Non-resetting disk insertion | PASS: `DISK DISKS/WRTEST.DSK` returned `+OK disk inserted`; frames advanced 10156 -> 10450 and PC remained `113C`. |
| Explicit ALT+F12 disk boot | PASS: after `UI f12`, `cart=DISK FROM FILE`, `pc=C065`, `PEEK C210=57`. |

C-BIOS 0.38's release fix is the Disk BASIC file-number validation for file
numbers 7 and higher. The existing host BASIC, WD2793 and disk boot suites
also pass against the 0.38 payload. The full host log is
`/tmp/msx-cbios038-host-suite-20261228T071932Z.log`.

The USB floppy build was tested with the TEAC drive attached to the Waveshare
USB host port. Serial enumeration showed `usbdev1-5: Device ven644-0`,
`Product: TEACV0.0`, `Interface int8-4-0`, and `ufd: Capacity is 1440 KBytes`.
The app finds the device as a block device (`ufd1`, TRUE) and logs
`USB FLOPPY: detected ufd1; probing media`. The driver clears the media-change
unit attention (`Sense key 0x6, ASC 0x28`), issues START STOP UNIT, then polls
a few times at a low rate instead of continuously retrying (which had made the
drive click). The TEAC reports `Sense key 0x2, ASC 0x3A` (medium not present),
so drive A remains empty and boot completes without hanging. A known-good,
seated disk that the drive recognizes is still needed to verify A: adoption
and USB read/write. `PING`/`STATUS` pass after the probe.
