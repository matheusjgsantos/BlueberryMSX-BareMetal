# UART development card configuration

Copy `msx.ini` to the data partition root and `cmdline.txt` to the boot
partition root for lab development without the RPMC physical bus. Use
`config.txt` as the boot-partition config for the Waveshare + HD31 lab. It
selects 640x480 (HDMI CEA mode 1) and disables firmware overscan; the
`cmdline.txt` sets the matching 640x480 framebuffer. This keeps the VDP's
4:3 active image full-screen and avoids the shifted/cropped logo seen with a
scaled 800x480 framebuffer and overscan enabled. Provision with:

```sh
tools/hwlab/hwlab provision --config tools/hwlab/uart-dev/config.txt
```

`msxbus=off` is required: with the bus enabled, GPIO14/15 become IORQ/MREQ and
the CP2102 UART is deliberately disabled. `usbmode=host` keeps the physical
USB keyboard available if needed.

With the board booted and the CP2102 connected to the lab host:

```sh
tools/hwlab/hwlab serial --seconds 30 --label msx2-boot
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_SPLIT_BLOCKS.ROM'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command PING
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command STATUS
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'KEY SPACE'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'UI F10'
tools/hwlab/hwlab shot
```

`log=uart` shares the UART between log lines and protocol replies. The host
`control` command skips log lines and returns the first `+` or `-ERR` response.
`SHOT` queues the same F10 capture action as the overlay hotkey; the resulting
PPM/VDS/CMD files are written to the data partition (or the configured
`capture.dir`).

`machine=msx2` loads C-BIOS from `BIOS/`. Install `msx-pi3.img` and `msx.img`
on the boot partition from the current `src/app/msx.img`.
