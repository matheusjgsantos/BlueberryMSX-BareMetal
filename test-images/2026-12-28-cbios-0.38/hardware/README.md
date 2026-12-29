# C-BIOS 0.38 hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (642,720 bytes,
SHA-256 `f19d8c2e1d28bb47a03e4ad8fc38807873a713b788b3a57e62e5df4937cdcffa`).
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

`WRTEST.DSK` was regenerated on 2026-12-29 so its boot code disables
interrupts and handshakes DRQ for every byte; this matches the time-driven FDC
instead of the older whole-sector burst model. The earlier hardware result
used the previous revision and must be rerun with the new image. The current
hash is in `SHA256SUMS`.

The USB floppy build was tested with the TEAC drive attached to the Waveshare
USB host port, both directly and through an externally powered USB 2.0 hub.
Serial enumeration showed `usbdev5-1: Device ven644-0`, `Product: TEACV0.0`,
`Interface int8-4-0`, and `ufd: Capacity is 720 KBytes`. The app finds the
device as a block device (`ufd1`, TRUE) and logs
`USB FLOPPY: detected ufd1; probing media`. The driver clears the media-change
unit attention (`Sense key 0x6, ASC 0x28`), issues READ CAPACITY, and uses
bounded control/bulk waits driven by the free-running 1 MHz clock so USB load
cannot starve the timeout. The TEAC still reports `Sense key 0x2, ASC 0x3A`; a
direct read fails with DWHCI `Transaction failed (status 0xA)`. The same drive
and disk read correctly on the lattepanda's xHCI host, which points to the
Waveshare's LAN9514-hub split-transaction path, not the disk or FAT layer.
Drive A therefore remains empty, but boot completes without hanging and
`PING`/`STATUS` pass. See `usb-host-analysis.md` for the host-side capture and
disk layout.
