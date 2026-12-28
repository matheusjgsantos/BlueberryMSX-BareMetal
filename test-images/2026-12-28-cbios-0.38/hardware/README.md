# C-BIOS 0.38 hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (642,592 bytes,
SHA-256 `2b31e84f4fe38733598122387327097345050c525d5eeead8dfd8073fecce3a7`).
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

The USB-floppy deferred-enumeration build booted normally with the board's USB
host scan enabled. This lab run did not expose a `ufd1` device in `BOOT.LOG`,
so USB floppy media read/write verification remains pending with the physical
drive connected and visible to the board.
