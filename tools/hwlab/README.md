# hwlab — hardware-in-the-loop test adapter

Autonomous build → deploy → observe → collect loop for the BlueberryMSX
bare-metal emulator running on the Waveshare Compute Module PoE board.

## Lab topology (verified 2026-12-07)

| Item | Value |
|---|---|
| Lab host | `matheusjgsantos@raspberrypi3b.local` (Raspberry Pi, Debian ARM64) |
| Target board | Waveshare CM PoE board, **Compute Module 3+ 1GB** (revision `a02100`) |
| Debug UART | CP2102 → `/dev/ttyUSB0`, by-id `usb-Silicon_Labs_CP2102_USB_to_UART_Bridge_Controller_0001-if00-port0`, 115200 baud |
| Aux serial (SLAVE candidate) | CH340 → `/dev/ttyUSB1`, by-id `usb-1a86_USB_Serial-if00-port0` |
| HDMI capture | MacroSilicon HD31 → `/dev/video0` (capture), `/dev/video1` (metadata); MJPG up to 1920x1080@60 |
| Host tools | `screen`, `ffmpeg`, `v4l2-ctl`, python3 + pyserial 3.5; **no node** (flashy unavailable) |

The names `/dev/usb0` / `/dev/usb1` do not exist; always use the by-id paths
above (they survive `ttyUSB*` renumbering).

The CP2102 is confirmed as the emulator debug UART (it carried the full
Circle boot log). The CH340 role is **not yet confirmed**: it may be a second
tap on the same UART or the SLAVE/bootloader path. Run `reset-capture` and
compare the two logs to decide.

## Architecture

- `hwlab_agent.py` runs **on the lab host**. One command per invocation,
  JSON summary on stdout, artifacts next to `--out`.
- `hwlab` runs **on the dev machine** (this repo). It pushes the agent over
  SSH, runs it, and pulls artifacts into
  `test-images/hwlab-runs/<UTC timestamp>-<label>/`.

All SSH is non-interactive (`BatchMode=yes`); a broken key fails loudly.

## Commands

```bash
tools/hwlab/hwlab discover                 # inventory + who holds each device
tools/hwlab/hwlab serial --seconds 30      # passive UART capture (CP2102)
tools/hwlab/hwlab serial --port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
tools/hwlab/hwlab serial --until 'boot: releasing emulation core' --seconds 90
tools/hwlab/hwlab shot                     # one HDMI frame (1280x720 MJPG)
tools/hwlab/hwlab record --seconds 10      # short HDMI recording (.mkv)
tools/hwlab/hwlab reset-capture --seconds 60   # both ports around a manual reset
tools/hwlab/hwlab flash --image path/msx.img --port <DEV>   # explicit port!
```

`serial` writes `<base>.bin` (raw bytes), `<base>.log` (elapsed-time-stamped
lines) and `<base>.json` (summary). The summary reports the boot milestones
with their first-seen elapsed seconds:

```
boot_banner → video_ready → machine_created → cbios_loaded →
cartridge_ready → core_released → first_frame → capture_written
```

plus any `FATAL` lines. A boot that stops before `video_ready` is a boot
failure, not a pass; serial evidence and HDMI evidence are always kept
separate.

## SD-card deployment over SLAVE (rpiboot)

The SLAVE connector is the CM USB device port. With the nRPIBOOT jumper
fitted and the board powered, it enumerates as `0a5c:2764 BCM2710 Boot`;
`sudo rpiboot` on the lab host then exposes the target SD card as a USB
mass-storage disk (`/dev/sdX`, **never** the host's own `mmcblk0`).

```bash
ssh lab-host sudo rpiboot          # board must be in boot mode
tools/hwlab/hwlab card-inspect     # read-only: partitions, files, config.txt
tools/hwlab/hwlab deploy --image src/app/msx.img
# then remove the boot jumper / normal-reset the board and capture:
tools/hwlab/hwlab serial --until 'boot: releasing emulation core' --seconds 90
tools/hwlab/hwlab shot
```

`card-deploy` only touches USB-transport disks, refuses an already-mounted
boot partition, writes plain file names into the boot partition, verifies
SHA-256 after copy, and syncs before unmount. It never writes the data
partition and never publishes releases.

Host gotcha (2026-12-07): the Pi3 `dwc_otg` controller can wedge during
rpiboot ("FSM NP transfer" timeouts). `dwc_otg.speed=1` was tried and made
bootcode transfer fail consistently; HS mode transferred bootcode fine.
Keep the host at default speed; on a wedge, reboot the host and power-cycle
the board rather than retrying in a loop.

## Flashing (Circle serial bootloader)

`flash` implements the legacy Circle protocol (`circle/tools/flasher.py`):
send `R`, stream the raw kernel image, send `g` to launch. Requirements:

1. The board's SD card must contain the Circle **bootloader** boot files
   (see `circle/doc/bootloader.txt`); the current release card boots
   `msx-pi3.img` directly and does NOT run the bootloader.
2. The serial port used for flashing must be wired to the CM UART
   (GPIO14/15). Which connector that is must be confirmed by
   `reset-capture` before the first flash.
3. The board must be reset into the bootloader before flashing; a board
   running the emulator will not accept the transfer.

`flash` never writes SD cards, never touches `release/`, and requires an
explicit `--port`.

## Safety rules

- Observation commands (`discover`, `serial`, `shot`, `record`) never
  transmit on any device.
- A busy device (e.g. the user's `screen` or VLC) is reported as an error;
  the harness must ask before stopping user sessions.
- No command publishes a release image. Release publication stays a manual,
  confirmed step per the repository rules.
- CM4 qualification requires a full clean Circle + addon rebuild with
  `RASPPI=4` before flashing (see AGENTS.md); never mix Pi 3/Pi 4 objects.

## Evidence layout

```
test-images/hwlab-runs/20261207T221500Z-reset-capture/
    *-uart.bin / *-uart.log / *-uart.json    CP2102 capture
    *-aux.bin  / *-aux.log  / *-aux.json     CH340 capture
    uart-stdout.json / aux-stdout.json       agent exit summaries
```

Keep raw logs in the repo; store only durable summaries in Mem0.