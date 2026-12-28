# Circle platform patches

`blueberrymsx-platform.patch` is the project's Circle platform delta against
upstream Circle **Step51** (`6177984e30fac5e65582d171d43f1563368a94ac`). It
contains the FAT path/long-name handling, boot-delay and logging changes, USB
gadget fixes and the other platform integration used by this emulator.

`blueberrymsx-fat-lfn-fix.patch` applies on top of it and resets stale VFAT
long-name state when a deleted directory entry is encountered. Without it a
short-only file following an orphaned LFN chain can be skipped by FileOpen.

`blueberrymsx-usb-floppy-defer.patch` applies after the platform patch (and
after the CM4S DWC2 patch when used). It prevents Circle's USB floppy driver
from probing media during USB enumeration. Some CBI floppy drives block their
control endpoint when a disk is inserted; the emulator probes and copies the
media only after the MSX machine is initialized, avoiding a boot hang. Media
reads/writes are single-attempt with a bounded readiness poll and a 3 s timeout
on the CBI interrupt-status transfer, so a stalled or not-ready drive cannot
wedge boot.

`blueberrymsx-usb-bot-defer.patch` applies the same deferred-enumeration and
single-attempt I/O policy to Circle's bulk-only USB mass-storage driver, which
many USB floppy drives use (`int8-6-50`, registered as `umsd1`).

`blueberrymsx-dwhci-timeout.patch` adds a bounded wait for DWHCI blocking
transfers. It is required by the floppy patches: a stalled control/data
transfer now aborts after 3 s instead of spinning forever, including when
`USE_USB_SOF_INTR` is enabled.

Apply it to a fresh checkout before building the emulator:

```sh
git clone https://github.com/rsta2/circle.git "$HOME/src/circle"
git -C "$HOME/src/circle" checkout Step51
git -C "$HOME/src/circle" apply \
    /path/to/BlueberryMSX-BareMetal/tools/circle-patches/blueberrymsx-platform.patch
git -C "$HOME/src/circle" apply \
    /path/to/BlueberryMSX-BareMetal/tools/circle-patches/blueberrymsx-fat-lfn-fix.patch
git -C "$HOME/src/circle" apply \
    /path/to/BlueberryMSX-BareMetal/tools/circle-patches/blueberrymsx-usb-floppy-defer.patch
git -C "$HOME/src/circle" apply \
    /path/to/BlueberryMSX-BareMetal/tools/circle-patches/blueberrymsx-usb-bot-defer.patch
git -C "$HOME/src/circle" apply \
    /path/to/BlueberryMSX-BareMetal/tools/circle-patches/blueberrymsx-dwhci-timeout.patch
```

Then configure/build Circle and the app with `CIRCLE="$HOME/src/circle"` and
`CIRCLEHOME="$CIRCLE"` as described in the top-level `README.md`.

For the CM4S DWC2 keyboard variant, apply
`tools/hwlab/cm4s-dwc2/circle-dwc2.patch` to the same tree **in addition** to
this platform patch, then build with `CM4S_DWHCI=1`. See
`tools/hwlab/cm4s-dwc2/README.md` for the exact commands.

The patch is optional when only copying the Pi firmware from `boot/` to make a
card with prebuilt release images.
