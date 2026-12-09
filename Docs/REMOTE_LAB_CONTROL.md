# Remote lab control

## Development provisioning over SLAVE

A normal SLAVE cable forces the CM PoE board into its boot-ROM download mode
because VBUS feeds the `nBOOT0EN` path. That makes it unsuitable for runtime
control, but it is a reliable **provisioning** link:

```sh
tools/hwlab/hwlab provision
```

This enters rpiboot mass-storage mode if needed, then writes and SHA-256
verifies the boot image/config and the development `msx.ini` on the data
partition. Ordinary `hwlab deploy` remains boot-partition-only; the data
write is limited to the explicit provisioning command.

After provisioning, disconnect SLAVE and power-cycle. The development config
(`tools/hwlab/uart-dev/msx.ini`) uses `msxbus=off`, `log=uart`, and
`machine=msx2`, so the CP2102 UART carries logs and the same line protocol:

```sh
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command PING
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'KEY SPACE'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'UI F10'
tools/hwlab/hwlab shot
```

`control` skips log lines and returns the first `+`/`-ERR` response. HDMI
capture and UART observation are the development loop; SLAVE runtime boot and
CDC control are not required for it.

## Control channel (CP2102 UART)

For development the control protocol runs on the CP2102 UART. This requires
`msxbus=off`; with the RPMC bus enabled GPIO14/15 are IORQ/MREQ and the UART is
deliberately disabled. The development config is
`tools/hwlab/uart-dev/msx.ini` (`log=uart`, `machine=msx2`).

The host wrapper sends one command and waits for one response, skipping log
lines that share the UART:

```sh
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command PING
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command STATUS
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'KEY SPACE'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'HOLD SPACE 500'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'RELEASE ALL'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'TYPE RUN'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'ROM VDP_SPLIT_BLOCKS.ROM'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'UI F11'
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command SHOT
tools/hwlab/hwlab shot
```

Commands currently supported by the firmware are `PING`, `STATUS`, `VDP`,
`VIDEO`, `PEEK`, `KEY`, `HOLD`, `RELEASE`, `TYPE`, `ROM`, `UI`, `SHOT`, `MENU`,
`RESET`, `PAUSE`, `RESUME`, `REBOOT`, and `HELP`. `ROM <path>` loads a
cartridge from the data partition and resets the machine. `VDP` reports V9938
registers/palette/VRAM samples without reading status ports; `VIDEO` reports
the source frame and physical framebuffer hashes; `PEEK <hex>` reads a CPU
memory address. `RESET` resets the emulated machine; `REBOOT` restarts the
board. `SHOT` queues the same F10 capture action used by the local UI.

The host retries a timed-out `PING`, `STATUS`, `VDP`, `VIDEO`, `PEEK`, or `HELP`
up to three attempts. State-changing commands are never repeated automatically:
the first copy may already have run even if its response was lost. The JSON
result includes the attempt count.

UART control remains available after the normal serial log kill switch because
it depends on UART hardware availability (bus off), not on whether logging is
enabled. Replies are emitted under the log lock so log lines cannot be
interleaved inside a protocol response.

### USB CDC gadget (experimental, not required for the lab loop)

The emulator can expose a USB CDC-ACM serial device on the CM3+ SLAVE/USB
device port. Select it with `usbmode=gadget`; the default is `usbmode=host`.
The host device is `/dev/ttyACM0` when the gadget enumerates. This path is not
used by the current lab workflow because the carrier's VBUS boot-mode wiring
makes a normal SLAVE connection force `BCM2710 Boot`; blocking VBUS allowed
the emulator to boot but did not produce a usable data connection in testing.

## Image boot status

There is no switchless image boot in the current workflow. `REBOOT` restarts
the installed image and does not upload or select a new one. Use
`hwlab provision` for image deployment over rpiboot, then disconnect SLAVE and
power-cycle for normal SD boot. A persistent boot manager remains future work
and must retain a recoverable known-good boot image.

## Waveshare boot-mode hardware note

The Waveshare CM PoE carrier connects the SLAVE connector's VBUS to the CM3
`nBOOT0EN` path. A normal USB cable therefore forces the boot ROM into
download mode whenever it is connected at power-on, regardless of the other
jumpers. This is why the board always appeared as `BCM2710 Boot` with SLAVE
attached, while SD boot worked with SLAVE disconnected.

Runtime SLAVE/USB gadget control is therefore not part of the current
workflow. A VBUS-blocked data cable was tried: the board booted normally, but
the data connection was not usable. The supported lab loop is
**rpiboot provisioning + CP2102 UART control + HD31 HDMI capture**.

A `BCM2710 Boot` device means the host sees the CM boot ROM. Running
`rpiboot -d msd` changes it to the mass-storage gadget (`0a5c:0001`), and a
further power cycle is needed before another boot-ROM transfer. On BCM2837/CM3,
a custom `rpiboot -d <kernel-directory>` loads `bootcode.bin`, `start.elf`,
`fixup.dat`, and `config.txt` but failed while writing the second config pass
and returned to the boot ROM; it is not a usable substitute for booting the
emulator from its media.

The CP2102 path is hardware-verified on the CM3+: `PING`, `STATUS`, `KEY`,
`HOLD`, `RELEASE`, `TYPE`, `ROM`, `UI`, `SHOT`, `PAUSE`, `RESUME` all returned
successful protocol responses, and `PAUSE`/`RESUME` plus `UI F11`/ESC were
observed through `STATUS`.
