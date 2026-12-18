# hwlab — hardware-in-the-loop test adapter

Autonomous build → deploy → observe → collect loop for the BlueberryMSX
bare-metal emulator running on the Waveshare Compute Module PoE board.

## Lab topology (lattepanda verified 2026-12-15)

| Item | Value |
|---|---|
| Lab host | `matheusjgsantos@lattepanda.local`, Arch Linux x86_64, kernel `6.18.67-1-lts` (`HWLAB_HOST` overrides) |
| Previous lab host | `matheusjgsantos@asus-c433t.local` (Intel x86_64, CachyOS, kernel 7.3; historical evidence only) |
| Target board | Waveshare CM PoE board, **Compute Module 3+ 1GB** (revision `a02100`) |
| Debug UART | CP2102 (115200 baud), by-id `usb-Silicon_Labs_CP2102_USB_to_UART_Bridge_Controller_0001-if00-port0` → `/dev/ttyUSB0` |
| HDMI capture | MacroSilicon HD31, by-id `usb-MACROSILICON_HD31_video-video-index0` → `/dev/video0` (metadata `/dev/video1`), MJPG 1280x720@30 |
| Relay control | Internal Arduino Micro, by-id `usb-Arduino_LLC_Arduino_Micro-if00` → `/dev/ttyACM0`; active-low **A2 = board power, A5 = SLAVE** (user-confirmed 2026-12-15); see `tools/hwlab/relay/README.md` |
| Host tools | `python3` 3.14, pyserial 3.5, `ffmpeg`, `v4l2-ctl`, `mtools`, `git`, `make`, `gcc`, `usbutils`; no node |
| rpiboot | built from `~/usbboot` (commit `7def881b`) and symlinked to `/usr/local/bin/rpiboot`; `/etc/udev/rules.d/99-msx-lab.rules` installed |

`hwlab discover` verified the by-id paths above on the new host. The user is in
the `video` and `uucp` groups. `/dev/usb0` and `/dev/usb1` still do not exist.
The old Pi3 host had a CH340 aux port; the lattepanda has none, and
`reset-capture` skips the aux capture when absent.

**rpiboot is installed and provisioning now works on the lattepanda.** The
managed USB hub caused bulk-write failures (`Failed to read correct length,
returned 0`); removing it and connecting the board's SLAVE USB directly to
the lattepanda let `rpiboot` complete the second stage and expose `/dev/sda`
with `MSXBOOT`/`MSXDATA`. `hwlab provision` then wrote and read back the
current image, config, cmdline, dev `msx.ini` and VDP test ROMs successfully.
Keep the provisioning path direct; the Arduino/relay controller is on the
managed hub and may be unavailable when that hub is removed.

## Lattepanda relay sequence

The internal Arduino is now command-controlled; its old two-second auto-toggle
sketch was replaced. Use `tools/hwlab/hwlab relay` rather than manual guessing:

```bash
tools/hwlab/hwlab relay STATUS
tools/hwlab/hwlab relay 'ALL OFF'
```

1. **Provisioning:** fit `nRPIBOOT` / `EMMC_DISABLE`, enable A5 (`SLAVE ON`),
   then power the board with A2 (`POWER ON`). `hwlab rpiboot` must see
   `BCM2710 Boot` and expose an `sd*` disk before `hwlab provision` is run.
2. **Runtime:** remove `nRPIBOOT` / `EMMC_DISABLE`, disable A5 (`SLAVE OFF`),
   then power-cycle A2 (`POWER OFF`, pause, `POWER ON`). The board should boot
   from SD and the CP2102 UART / HD31 HDMI are used for development.

If the managed hub is removed, the Arduino relays are unavailable; perform the
same transitions manually. Keep the SLAVE USB path direct to the lattepanda
for provisioning; do not route it through the managed hub.

Both relays are active-low and are forced OFF by the sketch at Arduino boot.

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
tools/hwlab/hwlab relay STATUS             # read lattepanda Arduino relay state
tools/hwlab/hwlab relay 'ALL OFF'          # force both relays off
tools/hwlab/hwlab serial --seconds 30      # passive UART capture (CP2102)
tools/hwlab/hwlab serial --port /dev/serial/by-id/usb-Silicon_Labs_CP2102_USB_to_UART_Bridge_Controller_0001-if00-port0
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

Two capture gotchas (verified 2026-12-08):

- **The first UVC frames are black.** The HD31 emits black frames until it
  locks onto the HDMI signal, so a plain `-frames:v 1` grab always saves a
  4352-byte black PNG. `shot` now decodes and discards `--warmup` frames
  (default 20, i.e. ~0.7 s at 30 fps) before saving; a good 1280x720 frame is
  ~160 KB. `record` still starts on the black lead-in — skip the first second
  when analysing the clip.
- **UART goes quiet once the RPMC bus is enabled.** With `msxbus=on`,
  `LoadMsxConfig` hands GPIO 14/15 to the bus and turns the serial log off
  before the boot milestones are emitted. Early boot evidence then lives in
  `boot.log` on the data partition (read back through rpiboot), not on the
  CP2102.

## SLAVE/rpiboot provisioning for the UART development loop

A normal SLAVE cable forces the CM PoE board into its boot-ROM download mode,
so it cannot be used for runtime control. It is still the fastest way to
provision the card without removing it:

```bash
# Lattepanda: fit nRPIBOOT/EMMC_DISABLE, enable Arduino A5 (SLAVE), then
# power with Arduino A2. With the managed hub removed, do this manually:
# board OFF, SLAVE USB direct to the lattepanda, board ON.
# The CM should enumerate as BCM2710 Boot.
tools/hwlab/hwlab provision
# Then disable SLAVE, power-cycle the board, and use UART/HDMI for runtime.
tools/hwlab/hwlab discover
tools/hwlab/hwlab serial --seconds 30 --label msx2-boot
tools/hwlab/hwlab control --command PING
tools/hwlab/hwlab shot
```

`provision` uses rpiboot mass storage and writes:

- boot: `msx.img`, `msx-pi3.img`, `config.txt`, `cmdline.txt`
- data: `msx.ini` from `tools/hwlab/uart-dev/`

Every write is read back and SHA-256 verified. This is an **explicit
provisioning** operation; ordinary `hwlab deploy` remains boot-partition-only.
The development config sets `msxbus=off`, `log=uart`, and `machine=msx2`, so
the CP2102 carries logs and the line-oriented control protocol. With the bus
enabled the UART is unavailable and runtime control must use another path.

## UART development loop (no SLAVE cable)

After provisioning and a normal boot with SLAVE disconnected:

```bash
tools/hwlab/hwlab serial --seconds 30 --label msx2-boot
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command PING
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command STATUS
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'KEY SPACE'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'UI F10'
tools/hwlab/hwlab shot
```

`control` defaults to the CP2102 UART (the Arduino's `/dev/ttyACM0` is
reserved for `hwlab relay`). It skips interleaved log lines and returns the
first `+` or `-ERR` protocol response. Read-only commands (`PING`, `STATUS`,
`VDP`, `PERF`, `VIDEO`, `PEEK`, `HELP`) retry a lost reply up to three times;
state-changing commands are sent once only. `VDP` and `VIDEO` expose
non-destructive VDP/framebuffer diagnostics. `PERF` returns render/blit
average and maximum microseconds since the previous call and resets its
accumulators; use two calls around a timed interval to profile a workload. `UI F10`/`SHOT` queue the normal
capture action; capture files go to the data partition's configured
`capture.dir`. Use the block-pattern test ROMs for HD31 captures; one-pixel
stripes alias into a solid dark image.

## Deployment paths

Two ways to get a built image onto the board:

1. **rpiboot mass storage (primary, proven on the Intel host).** Put the CM in
   USB boot mode, run `hwlab rpiboot`, then `hwlab card-inspect` /
   `hwlab deploy`. No SD-card swapping and no serial bootloader.
2. **UART serial bootloader (fallback, needs one-time card prep).** See below.

## UART serial bootloader (primary)

The Circle bootloader (`circle/tools/bootloader`, IHEX-F protocol) runs from
the SD card and receives kernels over the CM UART (GPIO14/15 = the CP2102
debug link, 115200 baud as built).

One-time card prep (needs physical card access once):

1. Copy the contents of `tools/hwlab/bootloader-card/` onto the SD card's
   **boot (FAT) partition**, replacing its boot files:
   `bootcode.bin`, `start.elf`, `fixup.dat`, `kernel7.img`, `config.txt`.
   Keep the existing data partition (msx.ini, BIOS/, ROMs) untouched.
2. Put the card back, power the board normally (no boot jumper). It now
   boots into the bootloader and prints `IHEX-F` on the UART.

Then each deploy is fully scriptable:

```bash
tools/hwlab/hwlab flash-ihex --image src/app/msx.img   # streams IHEX, sends 'g'
tools/hwlab/hwlab serial --until 'boot: releasing emulation core' --seconds 90
tools/hwlab/hwlab shot
```

`flash-ihex` sends the 256x0x80+'R' reset, waits for the `IHEX` banner,
streams Intel-HEX records of the raw image at 0x8000, waits `#EOF:ok`, then
`g`. To re-flash, reset the board into the bootloader again (power cycle);
a reboot-magic string can automate this later if added to the emulator.

## SD-card deployment over SLAVE (rpiboot) — primary

The SLAVE connector is the CM USB device port. With the nRPIBOOT jumper
fitted and the board powered, it enumerates as `0a5c:2764 BCM2710 Boot`;
`rpiboot` on the lab host then exposes the target SD card as a USB
mass-storage disk (`/dev/sdX`, **never** the host's own `mmcblk0`).

```bash
tools/hwlab/hwlab rpiboot              # runs ~/usbboot/rpiboot -d msd (90 s cap)
tools/hwlab/hwlab card-inspect         # read-only: partitions, files, config.txt
tools/hwlab/hwlab deploy --image src/app/msx.img
# then remove the boot jumper / normal-reset the board and capture:
tools/hwlab/hwlab serial --until 'boot: releasing emulation core' --seconds 90
tools/hwlab/hwlab shot
```

Card access is direct through **mtools** (`mdir`/`mcopy -i /dev/sdX1`), so no
mount and no sudo are required once the user can read/write the block device.
The agent falls back to a `sudo mount` path if mtools is unavailable.

One-time host setup (needs sudo once) for block-device + UART access:

```bash
sudo tee /etc/udev/rules.d/99-msx-lab.rules >/dev/null <<'EOF'
# CM mass-storage gadget exposed by rpiboot
SUBSYSTEM=="block", KERNEL=="sd*", ATTRS{idVendor}=="0a5c", ATTRS{idProduct}=="0001", MODE="0666"
# CP2102 debug UART
SUBSYSTEM=="tty", ATTRS{idVendor}=="10c4", ATTRS{idProduct}=="ea60", MODE="0666"
EOF
sudo udevadm control --reload-rules && sudo udevadm trigger
```

`card-deploy` only touches USB-transport disks, refuses an already-mounted
boot partition, writes plain file names into the boot partition, verifies
SHA-256 by reading the file back, and syncs. It never writes the data
partition and never publishes releases.

Card gotcha (2026-12-08): this card's `config.txt` carried `dmi_drive=2`
instead of `hdmi_drive=2`, so HDMI mode was never forced. Deploying
`release/v1.0/config.txt` along with the image fixes it:
`hwlab deploy --image src/app/msx.img --file release/v1.0/config.txt:config.txt`.

Host gotcha (2026-12-07/08): the Pi3's `dwc_otg` controller wedged during
rpiboot; the Intel xHCI host completes the same transfer, so deployment now
runs there. A failed rpiboot attempt still wedges the CM; power-cycle it
before retrying.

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