# CM4S DWC2 USB variant

Date: 2026-12-18

The Compute Module 4S (BCM2711, SODIMM form factor) exposes a DWC2 USB 2.0
OTG controller, not the xHCI controller used by Circle's normal `RASPPI=4`
USB build. Without this variant the emulator boots but no keyboard is
available.

`circle-dwc2.patch` is an opt-in patch for an isolated Circle 51 tree. It
changes the USB API selection so that, when `CM4S_DWHCI` is defined:

- `CUSBHCIDevice` aliases `CDWHCIDevice`;
- the DWHCI driver objects are built instead of the xHCI objects;
- common USB classes use their DWHCI paths (endpoint PID/interval, device
  addressing, hub routing);
- the SMSC951x hub/Ethernet function remains enabled, which is required for
  devices attached through the Waveshare carrier's hub.

Normal Pi 3 and Pi 4B/CM4 builds are untouched: the patch is inert unless
`CM4S_DWHCI=1` is passed to both the USB library and app builds.

## Build

Use an isolated copy of the Circle tree (do not patch the shared source tree
in place). Set `BARE_METAL` to this repository, then clone and prepare the
upstream base:

```sh
BARE_METAL=/path/to/BlueberryMSX-BareMetal
mkdir -p "$HOME/src"
git clone https://github.com/rsta2/circle.git "$HOME/src/circle"
git -C "$HOME/src/circle" checkout Step51
git -C "$HOME/src/circle" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-platform.patch"
git -C "$HOME/src/circle" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-fat-lfn-fix.patch"
git -C "$HOME/src/circle" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-usb-floppy-defer.patch"
git -C "$HOME/src/circle" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-usb-bot-defer.patch"
git -C "$HOME/src/circle" apply \
    "$BARE_METAL/tools/circle-patches/blueberrymsx-dwhci-timeout.patch"
cp -a "$HOME/src/circle" "$HOME/src/circle-cm4s-build"
cd "$HOME/src/circle-cm4s-build"
git apply "$BARE_METAL/tools/hwlab/cm4s-dwc2/circle-dwc2.patch"
```

Configure and build Circle, the add-ons, the DWC2 USB library and the app:

```sh
./configure -r 4 --multicore -f
./makeall clean && ./makeall
for addon in addon/SDCard addon/vc4/vchiq addon/vc4/sound addon/linux; do
    make -C "$addon" clean && make -C "$addon"
done
make -C lib/usb clean && make -C lib/usb CM4S_DWHCI=1
make -C "$BARE_METAL/src/app" clean \
    RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME="$HOME/src/circle-cm4s-build"
make -C "$BARE_METAL/src/app" \
    RASPPI=4 CM4S_DWHCI=1 CIRCLEHOME="$HOME/src/circle-cm4s-build"
```

The app Makefile adds `-DCM4S_DWHCI` only when `CM4S_DWHCI=1`.
The `[cm4]` configuration section must include `otg_mode=1` (the generic
external-display profile already does).

## Hardware verification

- Boot log: `Stage 4: USB Initialized`, `USB keyboard detected, registering
  handler`, `USB keyboard ready`.
- A Microsoft Nano Transceiver v2.0 receiver was enumerated through the
  carrier hub.
- The user pressed SPACE on the attached keyboard and confirmed Space
  Manbow started.
- After the boot-time serial diagnostics end, `PERF` measures 59.96 FPS with
  the keyboard attached. The large periodic stalls seen in serial logs are
  the existing 120-frame heartbeat while serial is enabled, not USB.

The canonical `../msx-pi4.img` in the parent validation bundle is this CM4S
DWC2 variant (including the CM4S HDMI-audio default). Build a separate
standard `RASPPI=4` image without `CM4S_DWHCI` for Pi 4B/CM4.
