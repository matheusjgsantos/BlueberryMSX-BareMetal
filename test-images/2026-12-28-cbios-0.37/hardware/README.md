# CM4S hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (641,568 bytes,
SHA-256 `5d0653168c202b8fe39ebafd65a75af7fefb057734d586a227ea78a687889639`).
`config.txt` kept `ignore_lcd=1` for the HDMI capture path.

| Check | Result |
|---|---|
| C-BIOS 0.37 BASIC, no disk configured | PASS: screenshot and OCR show `C-BIOS BASIC version 2.0`, `Disk BASIC version 1.0`, `23430 Bytes free`, `Ok`; UART `pc=113D`. |
| C-BIOS 0.37 cartridge boot | PASS: `ROM SPMANBOW.ROM` returned `+OK loading ROM`, `cart=ROM FROM FILE`, `pc=47F7`; HDMI capture changed to non-black gameplay output. |
| Generated `DISK.DSK` boot | PASS: `pc=C029`; PEEK C200-C20B decoded to `DISK-BOOT-OK`. |
| `WRTEST.DSK` sector write + SD writeback | PASS: `pc=C065`, `C210=57`; after readback, `WRTEST.DSK` retained its name and offset 512 held the exact 512-byte `00..FF, 00..FF` pattern. |
| Long-name safety | PASS: `LONGDISK1.DSK` was mounted read-only and logged the 8.3 warning; the write-test marker was not written. |
| Overlay DSK selection | PASS on the final image: `F11` -> `DISK FROM FILE` -> `DISKS/` -> `WRTEST.DSK`; title `LOAD DSK FROM SD`, DSK files/directories only, `cart=DISK FROM FILE`, `pc=C065`, `C210=57`. |
| Disk-switch writeback | PASS: `DISK DISKS/DISK.DSK` booted the new image at `C029`; `WRTEST.DSK` retained its written pattern and `DISK.DSK` sector 2 stayed zeroed, proving writeback used the old active path. |

Artifacts:

- `cbios-basic-nomedia.png` and `cbios-basic-ocr.txt` (raw OCR; normalized
  text is `C-BIOS BASIC version 2.0`, `Disk BASIC version 1.0`, `23430 Bytes
  free`, `Ok`)
- `cart-spmanbow.png`
- `disk-marker.txt`
- `disk-write.txt`
- `disk-browser-dir.png`

HDMI remained selected with `ignore_lcd=1` throughout. `release/v1.0/` was
not modified.
