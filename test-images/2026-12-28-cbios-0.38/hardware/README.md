# C-BIOS 0.38 hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S. The C-BIOS checks below used the CM4S
DWC2 image that was current on 2026-12-28. The final parked CM4S DWC2 image is
`msx-pi4-cm4s-dwc2.img` (643,232 bytes, SHA-256
`19645f928a5319d4c5bb0699e975e24c9134a4d95480ba2de938efefb898e4d2`); it has
not yet completed a physical USB-floppy write-persistence test.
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
USB host port through an externally powered USB 2.0 hub. Serial enumeration
showed `usbdev5-1: Device ven644-0`, `Product: TEACV0.0`, `Interface int8-4-0`,
and `ufd: Capacity is 720 KBytes`. The app finds the device as a block device
(`ufd1`, TRUE) and logs `USB FLOPPY: detected ufd1; probing media`. The driver
clears media-change unit attention, advances the byte offset after each
transfer, removes timed-out SOF-queued URBs, and uses bounded waits driven by
the free-running 1 MHz clock. A development image then logged
`USB FLOPPY: drive A = 737280 bytes (writable)` and booted the 720 KB Nextor
disk from A:. The split-transaction path is slow (roughly 70-80 s to become
responsive) but functional for reads. Physical 2DD/720 KB writing was not
qualified and is parked pending an Adafruit Floppy FeatherWing; the final
image also latches a failed USB write so it is not retried every second.
See `usb-host-analysis.md` for the host-side capture and disk layout.
