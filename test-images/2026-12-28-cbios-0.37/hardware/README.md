# CM4S hardware verification (2026-12-28)

Board: Waveshare Compute Module 4S, CM4S DWC2 image
`msx-pi4-cm4s-dwc2.img` (641,568 bytes,
SHA-256 `7a7ac05cef0af6eef56f94d8d43da39a6fffe872f02f8e3f0dccaf8fe5d05f50`).
`config.txt` kept `ignore_lcd=1` for the HDMI capture path.

| Check | Result |
|---|---|
| C-BIOS 0.37 BASIC, no disk configured | PASS: screenshot and OCR show `C-BIOS BASIC version 2.0`, `Disk BASIC version 1.0`, `23430 Bytes free`, `Ok`; UART `pc=113D`. |
| C-BIOS 0.37 cartridge boot | PASS: `ROM SPMANBOW.ROM` returned `+OK loading ROM`, `cart=ROM FROM FILE`, `pc=47F7`; HDMI capture changed to non-black gameplay output. |
| Generated `DISK.DSK` boot | PASS: `pc=C029`; PEEK C200-C20B decoded to `DISK-BOOT-OK`. |
| `WRTEST.DSK` sector write + SD writeback | PASS: `pc=C065`, `C210=57`; after readback, `WRTEST.DSK` retained its name and offset 512 held the exact 512-byte `00..FF, 00..FF` pattern. |
| Long-name safety | PASS: `LONGDISK1.DSK` was mounted read-only and logged the 8.3 warning; the write-test marker was not written. |
| Overlay DSK selection | PASS on the final image: `F11` -> `DISK FROM FILE` -> `DISKS/` -> `WRTEST.DSK`; title `LOAD DSK FROM SD`, DSK files/directories only, `cart=DISK FROM FILE`, `pc=C065`, `C210=57`. |
| MSX1 DSK selection | PASS: machine `MSX1 / TMS9918`, `disk.drivea=DISKS/WRTEST.DSK` booted at `pc=C065`, `C210=57`; the overlay opened and booted a DSK from `DISKS/` with long-named files. |
| Disk-switch writeback | PASS: `DISK DISKS/DISK.DSK` booted the new image at `C029`; `WRTEST.DSK` retained its written pattern and `DISK.DSK` sector 2 stayed zeroed, proving writeback used the old active path. |

Artifacts:

- `cbios-basic-nomedia.png` and `cbios-basic-ocr.txt` (raw OCR; normalized
  text is `C-BIOS BASIC version 2.0`, `Disk BASIC version 1.0`, `23430 Bytes
  free`, `Ok`)
- `cart-spmanbow.png`
- `disk-marker.txt`
- `disk-write.txt`
- `disk-browser-dir.png`
- `msx1-disk-browser.png`

HDMI remained selected with `ignore_lcd=1` throughout. `release/v1.0/` was
not modified.
