BlueberryMSX Bare-Metal (Circle)
================================

Bare-metal MSX emulator built with [Circle](https://github.com/rsta2/circle).
Release **v1.0** is hardware-verified on Raspberry Pi Zero 2 W, 3A+/B+, 4, and
400. It boots directly from the Pi firmware and loads C-BIOS from the SD data
partition.

Features include ASCII8, Konami, and Konami-SCC MegaROM emulation; physical
cartridges through the RPMC/MSX bus; bank-aware cartridge dumps; a USB-keyboard
controlled SD ROM/disk browser; PSG audio; and time-driven 60 Hz CPU pacing.

## SD card setup

Use an SD card with two FAT32 partitions, in this order:

| Partition | Purpose | Files |
|---|---|---|
| 1 (boot) | Pi firmware and directly booted Circle application | Raspberry Pi boot firmware/DTBs, `config.txt`, `msx-pi3.img`, `msx-pi4.img`, `armstub7-rpi4.bin` |
| 2 (data; Circle device `emmc1-2`) | Emulator configuration and content | `msx.ini`, `BIOS/`, optional `ROMS/`; runtime dumps are written here |

Do not put `msx.ini` or `BIOS/` on the boot partition. The emulator reads them
from partition 2, and keeps its cartridge/frame dumps off the boot files.
`BIOS/` must contain the C-BIOS files shipped in the release bundle. `ROMS/` is
optional; ROM images can also be placed in subdirectories on the data partition.

## C-BIOS 0.38, BASIC and disk status

The development payload in `bios/cbios-0.38/` upgrades the emulator to
[C-BIOS 0.38](https://github.com/cbios/cbios). Its main ROMs include the
clean-room BASIC, and with no cartridge inserted C-BIOS reaches the BASIC
prompt. The payload also contains the WD2793 disk ROM, MSX-DOS 2 ROM, MSX-MUSIC
ROM and Kanji images. Rebuild it from the pinned sources with:

```sh
tools/cbios/build-0.38.sh
```

C-BIOS 0.38 retains the split SUB ROM layout, so the loader uses
`cbios_sub_msx2.rom` for MSX2 and `cbios_sub_msx2+.rom` for the MSX2+ BIOS set;
the old `cbios_sub.rom` is not part of 0.38. C-BIOS 0.38 also fixes Disk BASIC
file numbers 7 and higher, which now correctly report `Bad file number`.
Copy the *contents* of `bios/cbios-0.38/` into `BIOS/` on the data partition
(preserving local files such as `colecovision.rom`). `bios/cbios-0.38/README.md`
lists the per-machine layout and checksums. `release/v1.0/` intentionally keeps its verified payload
until a new release is qualified.

The BASIC integration is host-tested by `sh
host-test/run_cbios_basic_boot_test.sh`, which boots to the MSX1, MSX2 and
MSX2+ C-BIOS BASIC prompts. This does not make MSX2+ a supported machine
profile.

The MSX1 and MSX2 profiles load `cbios_disk.rom` in slot 3-1 and attach a
National-style WD2793 controller. Set `disk.drivea=path/to/image.dsk` and
optionally `disk.driveb=path/to/image2.dsk` in `msx.ini` to mount raw floppies
in drives A and B; `disk.write=off` makes them read-only. With no image,
C-BIOS reports an empty drive and returns to Disk BASIC. Dirty images are
written back independently in the background and before reset.
When a CBI USB floppy drive is detected on the USB host port, its inserted
standard 360K/720K image is copied to emulated drive A and written back
on disk writes. USB floppy media is probed after USB enumeration rather than
during boot; this avoids the boot hang caused by some drives blocking their
control endpoint while media is present. If no readable USB media is present,
the configured `disk.drivea` image remains the fallback. On the Waveshare CM4S,
the onboard LAN9514 hub's split-transaction path currently fails data reads
from the TEAC USB floppy; the drive is detected and boot stays safe, but A:
adoption and writeback remain hardware-blocked on that board.
Writable images must use an 8.3 leaf name such as `DISK.DSK`: Circle's FAT
writer would rename a long leaf, so long-named images are mounted read-only
with a warning. The host suite covers CHS sector reads/writes, write-protect,
missing-sector errors, two-drive selection, time-driven seek/DRQ and LOST
status, standard IBM track formatting, a generated disk booting through
C-BIOS, and the no-media fallback. Exact rotational latency and copy-protection
raw formats remain open, so the whole-disk release gate is not complete.

### Create a bootable SD card from an empty card

#### 1. Clone Circle and set the paths

These instructions use two paths; change them to match your system:

- `CIRCLE`: a Circle checkout, used for the Pi boot firmware and (optionally)
  to build the emulator.
- `BARE_METAL`: this repository.

```sh
mkdir -p "$HOME/src"
git clone https://github.com/rsta2/circle.git "$HOME/src/circle"
git -C "$HOME/src/circle" checkout Step51

CIRCLE="$HOME/src/circle"
BARE_METAL=/path/to/BlueberryMSX-BareMetal
```

The checkout above is the upstream base used by this project. To build the
emulator from source, apply the project's Circle platform patches once:

```sh
git -C "$CIRCLE" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-platform.patch"
git -C "$CIRCLE" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-fat-lfn-fix.patch"
git -C "$CIRCLE" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-usb-floppy-defer.patch"
git -C "$CIRCLE" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-usb-bot-defer.patch"
git -C "$CIRCLE" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-dwhci-timeout.patch"
```

If you only copy the prebuilt release images below, the patch is not needed;
the same Circle `boot/` directory supplies the firmware.

#### 2. Partition and format the card

This is the tested layout for the Waveshare CM3+ lab board (Pi 3 family). It
uses an MBR partition table with two FAT32 partitions. **These commands erase
the selected device**; replace `/dev/sdX` with the card reader device, not the
Linux host's system disk.

```sh
lsblk -o NAME,SIZE,TRAN,MODEL,MOUNTPOINTS
sudo umount /dev/sdX1 /dev/sdX2 2>/dev/null || true

# 512 MiB boot partition, remainder for emulator data
sudo parted /dev/sdX --script mklabel msdos
sudo parted /dev/sdX --script mkpart primary fat32 4MiB 516MiB
sudo parted /dev/sdX --script set 1 boot on
sudo parted /dev/sdX --script mkpart primary fat32 516MiB 100%
sudo mkfs.fat -F 32 -n MSXBOOT /dev/sdX1
sudo mkfs.fat -F 32 -n MSXDATA /dev/sdX2

sudo mkdir -p /mnt/msx-boot /mnt/msx-data
sudo mount /dev/sdX1 /mnt/msx-boot
sudo mount /dev/sdX2 /mnt/msx-data
```

#### 3. Copy the firmware and emulator payload

Copy the Pi firmware from the Circle checkout, then the release payload:

```sh
cd "$BARE_METAL"

sudo cp "$CIRCLE"/boot/bootcode.bin "$CIRCLE"/boot/start.elf \
        "$CIRCLE"/boot/fixup.dat "$CIRCLE"/boot/start4.elf \
        "$CIRCLE"/boot/fixup4.dat /mnt/msx-boot/
sudo cp "$CIRCLE"/boot/*.dtb /mnt/msx-boot/

sudo cp release/v1.0/config.txt release/v1.0/msx-pi3.img \
        release/v1.0/msx-pi4.img release/v1.0/msx.img \
        release/v1.0/armstub7-rpi4.bin /mnt/msx-boot/
sudo cp release/v1.0/msx.ini /mnt/msx-data/
sudo cp -a release/v1.0/BIOS /mnt/msx-data/
```

`config.txt` selects `msx-pi3.img` on Pi Zero 2 W, Pi 3 and CM3, and
`msx-pi4.img` on Pi 4 and Pi 400. `msx.img` is the Pi 3 compatibility alias.
For a CM4S, replace `msx-pi4.img` with the DWC2 image built according to
`tools/hwlab/cm4s-dwc2/README.md`; it uses the same destination filename.
For a 15-pin DSI panel, keep the DSI `dt-blob.bin` installed and select DSI
or HDMI with `ignore_lcd` in `config.txt`; see
`tools/hwlab/dsi-display/README.md`.

For a development image built from this branch, copy the image you produced
in place of the corresponding release image (see **Build both Pi targets**
below). For the UART/remote-development setup, also copy
`tools/hwlab/uart-dev/cmdline.txt` to the boot partition and
`tools/hwlab/uart-dev/msx.ini` to the data partition instead of the release
`msx.ini`.

Verify the copies, then unmount:

```sh
sudo sha256sum release/v1.0/msx-pi3.img /mnt/msx-boot/msx-pi3.img \
                release/v1.0/msx-pi4.img /mnt/msx-boot/msx-pi4.img
sync
sudo umount /mnt/msx-boot /mnt/msx-data
```

`tools/hwlab/uart-dev/msx.ini` sets `msxbus=off`, `log=uart`, and
`machine=msx2`; its `cmdline.txt` selects USB-host mode. This is the
configuration that makes the CP2102 UART available to the remote development
harness. With `msxbus=on`, GPIO14/15 belong to the RPMC bus and the UART must
stay disabled.

After booting, the harness provides:

```sh
tools/hwlab/hwlab serial --seconds 30 --label msx2-boot
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command PING
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command STATUS
tools/hwlab/hwlab control --port /dev/ttyUSB0 --command 'TYPE HELLO'
tools/hwlab/hwlab shot
```

For the Waveshare lab, `tools/hwlab/hwlab provision` performs the same
card-writing operation through rpiboot: connect the normal SLAVE cable, run
the command, then disconnect SLAVE and power-cycle. It writes the boot files
and development `msx.ini` and verifies every write by SHA-256. It also accepts
`--rom FILE` to place a test ROM on the data partition. See
`tools/hwlab/README.md` and `Docs/REMOTE_LAB_CONTROL.md`.

### Install the v1.0 release

Start with a card whose first partition has the Raspberry Pi boot firmware for
these boards and whose second FAT32 partition is the emulator data partition.
The firmware files (for example `start.elf`, `fixup.dat`, `start4.elf`,
`fixup4.dat`, `bootcode.bin`, and model DTBs) come from the matching Raspberry
Pi firmware distribution or the Circle `boot/` assets; they are not generated
by building the MSX application. Keep the matching DTB for each board on the
boot partition; the release includes the Zero 2 W DTB, and the firmware bundle
provides the Pi 3/Pi 4/Pi 400 DTBs.

Mount partition 1 at `/mnt/msx-boot` and partition 2 at `/mnt/msx-data`, then
copy the payload into the corresponding partition roots:

```sh
cd "$BARE_METAL"
cp release/v1.0/config.txt release/v1.0/msx-pi3.img \
   release/v1.0/msx-pi4.img release/v1.0/msx.img \
   release/v1.0/armstub7-rpi4.bin \
   release/v1.0/bcm2710-rpi-zero-2-w.dtb /mnt/msx-boot/
cp release/v1.0/msx.ini /mnt/msx-data/
cp -a release/v1.0/BIOS /mnt/msx-data/
sync
```

`config.txt` selects `msx-pi3.img` on Pi Zero 2 W and Pi 3 (including 3A+/B+),
and `msx-pi4.img` on Pi 4 and Pi 400. `msx.img` is a Pi 3 compatibility alias.
After copying, safely unmount both partitions and boot the Pi.

### Legacy `sd_card/` artifacts

The `sd_card/*.gz` files are leftovers from an older workflow. They are not
validated as mountable FAT32 partition images and are not used by the current
build; do not write them to a card. Use the explicit procedure above or
`hwlab provision`.

## Build both Pi targets

The app sources are under `src/`; the entry point and Circle application are in
`src/app/`. Use an `arm-none-eabi` toolchain with hard-float newlib. Set the
paths first (see **Clone Circle and set the paths** above):

```sh
CIRCLE="$HOME/src/circle"
BARE_METAL=/path/to/BlueberryMSX-BareMetal
```

Apply the five `tools/circle-patches/` patches to the Circle tree once before
building: the platform patch, `blueberrymsx-fat-lfn-fix.patch`,
`blueberrymsx-usb-floppy-defer.patch`, `blueberrymsx-usb-bot-defer.patch`, and
`blueberrymsx-dwhci-timeout.patch`.
Circle's static libraries are shared between targets and
Make does not track changes to the `RASPPI` compiler define. **Clean and rebuild
Circle's libraries whenever switching between Pi 3 and Pi 4.** Otherwise a Pi 4
image can accidentally link the Pi 3 SDHOST backend.

For each target (`4`, then `3`), configure Circle and rebuild its libraries,
SDCard/Linux/VCHIQ add-ons, and the app for the same target. Example for Pi 4:

```sh
cd "$CIRCLE"
./configure -r 4 --multicore -f
./makeall clean
./makeall
for lib in addon/SDCard addon/linux addon/vc4/vchiq addon/vc4/sound; do
    make -C "$CIRCLE/$lib" clean
    make -C "$CIRCLE/$lib"
done
make -C "$BARE_METAL/src/app" clean RASPPI=4 CIRCLEHOME="$CIRCLE"
make -C "$BARE_METAL/src/app" RASPPI=4 CIRCLEHOME="$CIRCLE"
```

The app build produces `src/app/msx.img` (plus `msx.elf`, `msx.lst`, and
`msx.map`). Copy that image to `release/v1.0/msx-pi4.img`. Repeat after
configuring Circle with `-r 3` and building the app with `RASPPI=3`; copy that
image to `msx-pi3.img` and to the `msx.img` compatibility alias. The release's
`config.txt` maps models to their matching image. Circle's `boot/` directory
contains the Pi boot support assets; the app build itself creates the
`msx.img` kernel, not the Pi firmware.

For the CM4S, additionally apply `tools/hwlab/cm4s-dwc2/circle-dwc2.patch` and
build with `CM4S_DWHCI=1` for both `lib/usb` and the app:

```sh
make -C "$CIRCLE/lib/usb" clean
make -C "$CIRCLE/lib/usb" CM4S_DWHCI=1
make -C "$BARE_METAL/src/app" clean RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME="$CIRCLE"
make -C "$BARE_METAL/src/app" RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME="$CIRCLE"
```

See `tools/hwlab/cm4s-dwc2/README.md` for the full CM4S build procedure.

## Display resolution

There are two independent display settings:

- **`config.txt`** selects the physical HDMI output timing. Use a mode the
  panel supports; add `disable_overscan=1` if the edges are cropped. This is
  the setting that controls whether a monitor scales the picture to fill the
  screen.
- **`msx.ini`** selects the emulator's framebuffer size. Set both
  `video.width` and `video.height`; the blitter still preserves the MSX 4:3
  image with black letterbox bars. The boot-partition `cmdline.txt` options
  `width=`/`height=` remain available, and an `msx.ini` override takes
  precedence over them.

Recommended 4:3 presets:

| Framebuffer / output | Use |
|---|---|
| 640x480 | Safest and fastest; `hdmi_group=1`, `hdmi_mode=1`. |
| 800x600 | Best general external-display choice; `hdmi_group=2`, `hdmi_mode=9`. |
| 1024x768 | More detail, but a larger software blit; check `PERF` first. `hdmi_group=2`, `hdmi_mode=16`. On slower boards keep an 800x600 framebuffer and use this as the output mode so the Pi scales it. || 800x480 | Built-in default with a 4:3 letterbox; appropriate for the DSI panel or widescreen displays that scale correctly. |

For a display that shows the emulator in a small window, force a matching
4:3 output mode in `config.txt` instead of increasing the framebuffer. For
example:

```ini
[all]
hdmi_group=2
hdmi_mode=9
disable_overscan=1
```

with this in `msx.ini` on the data partition:

```ini
video.width=800
video.height=600
```

Hardware verification on 2026-12-29 (CM4S) confirmed that `msx.ini` selects
both 800x600 and 1024x768 framebuffers (`VIDEO ... fb=800x600` and
`fb=1024x768`). The 1024x768 framebuffer measured about 17.8 ms per blit,
above the 16.7 ms 60 Hz budget, so use 1024x768 as the output mode with an
800x600 framebuffer rather than as the emulator's native framebuffer.

Avoid 1280x720 or 1920x1080 framebuffers on the Pi: the extra software
scaling costs frame time. Use those only as output timings if the display
requires them, while keeping a 640x480 or 800x600 emulator framebuffer.

## Hardware test matrix

Before promoting this branch to `main`, test the exact images on every
supported board family and record the result:

| Board | Image to install | Notes |
|---|---|---|
| Raspberry Pi Zero 2 W | `msx-pi3.img` (`msx.img` alias) | `[pi02]` selects the Pi 3-family image. |
| Raspberry Pi 3B+ / 3A+ | `msx-pi3.img` (`msx.img` alias) | `[pi3]` |
| Compute Module 3 / Waveshare CM3+ | `msx-pi3.img` (`msx.img` alias) | SDHOST path; the app links `sdhost` symbols. |
| Raspberry Pi 4 / 400 | `msx-pi4.img` | Standard `RASPPI=4` xHCI build, no `CM4S_DWHCI`. |
| Compute Module 4S | `msx-pi4.img` | Must be the `CM4S_DWHCI=1` build from `tools/hwlab/cm4s-dwc2/`; standard xHCI has no keyboard. |

For each board, check boot/C-BIOS, video modes (including 192/212 and
256/512 where applicable), USB input, SD ROM loading, audio, reset and
ALT+F10 capture. Keep the generic EDID display profile for normal monitors;
the fixed 640x480 profile is only for the HD31 lab capture device. For DSI
panels, use the `ignore_lcd` display selector documented in
`tools/hwlab/dsi-display/README.md`; do not move `dt-blob.bin` between boots.

## Configuration and controls

`msx.ini` controls machine type, logging, cartridge selection, and physical bus
behavior. Common settings include `machine=msx1`, `cart.mapper=auto|ascii8|
konami|konamiscc|none`, `msxbus=on|off`, `msxbus.dump=on|off`, and
`msxbus.dumpmapper=linear|konami|konamiscc|ascii8`. `machine=msx2` selects the
in-progress MSX2 profile; MSX2+ is not qualified and `machine=msx2+` currently
falls back to MSX1. See `Docs/RESUME.md` for the current handoff and
`Docs/MSX2_COMPLETION.md` for the remaining gates and
`bios/cbios-0.38/README.md` for the C-BIOS payload layout.

Use the overlay menu to open **ROM FROM FILE** and load `.rom`, `.bin`, `.mx1`,
`.mx2`, or `.col` files from the data partition. On the MSX1 and MSX2 profiles,
**DISK FROM FILE** opens the same browser filtered to `.dsk` images; selecting
one inserts it in drive A without rebooting, so multi-disk games can continue.
Press **ALT+F12** when a reboot/boot from the inserted disk is wanted. USB
keyboard F11 opens the overlay; use arrows and Enter to navigate. The UART
`ROM <path>` command boots a ROM immediately, while `DISK <path>` inserts a
DSK without resetting (then use ALT+F12 or the remote F12 action to reboot).

## Release notes

`release/v1.0/` is the current release bundle. Previous versions are preserved
under `release/`. See [RELEASE.md](RELEASE.md) for the changelog and image
checksums. Images embed build date/time, so a rebuild of identical source has a
different checksum; record checksums from the exact binaries copied into a
release bundle.
