# C-BIOS 0.38 hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (641,376 bytes,
SHA-256 `da2a74144eec1ca64f46302250aefdd9962e3a68b19d5506c09c70865a04d064`).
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
The app now finds the device as a block device (`ufd1`, TRUE) and logs
`USB FLOPPY: detected ufd1; probing media`. Boot completes to BASIC without
hanging. With no readable disk in the drive the app logs
`USB FLOPPY: no readable standard floppy media (drive A empty)` and leaves the
emulated drive empty; this replaces the previous boot-time hang. Media
read/write with a known-good inserted disk remains to be verified.
