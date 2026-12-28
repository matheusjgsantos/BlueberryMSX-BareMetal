# Experimental 15-pin DSI dt-blob files

These files are for a Raspberry Pi-compatible DSI display connected to a
Waveshare Compute Module carrier. They are **experimental and not yet
hardware-verified**.

`dt-blob.bin` is read by the VideoCore firmware before the emulator starts.
It selects the DSI port and display I2C wiring; it is not a Linux device-tree
overlay and it does not replace the emulator image. The firmware only supports
panels it knows. If the panel is not the official Raspberry Pi 7-inch DSI
Touch Display (or a close compatible), the exact panel model is required and
these files may not help.

## Files

| Module | File to try | DSI port | Display I2C |
|---|---|---|---|
| CM3/CM3+ | `dt-blob-cm3-disp1.bin` | DSI1 | I2C0, GPIO0/1 |
| CM4S | `dt-blob-cm4s-dsi1-i2c01.bin` | DSI1 | I2C0, GPIO0/1 |
| CM4S alternate wiring | `dt-blob-cm4s-dsi1-i2c2829.bin` | DSI1 | I2C0, GPIO28/29 |
| CM4S alternate port | `dt-blob-cm4s-dsi0-i2c01.bin` | DSI0 | I2C0, GPIO0/1 |

`dt-blob-cm3-disp1.bin` is the official Raspberry Pi `disp1-only` blob
(CM3/CM4 DSI1 settings; it has no CM4S section). The CM4S variants add a
`pins_cm4s` section with the display definitions shown above. Sources are the
Raspberry Pi documentation/firmware `dt-blob` files; the `.dts` sources are
included for the CM4S variants.

## Test procedure

1. Power off the board.
2. Connect the 15-pin FFC to the carrier's DSI connector with the contacts in
   the orientation marked on the board. Do not connect the panel to HDMI.
3. Mount the card's boot partition on a PC.
4. Back up any existing `dt-blob.bin`, then copy the first candidate for the
   module to the boot-partition root as `dt-blob.bin`:

   ```sh
   cp dt-blob-cm4s-dsi1-i2c01.bin /mnt/msx-boot/dt-blob.bin
   sync
   ```

   For CM3 use `dt-blob-cm3-disp1.bin` instead.
5. Unmount, boot, and observe the panel.
6. For CM4S, if the first file gives no image, repeat with
   `dt-blob-cm4s-dsi1-i2c2829.bin`, then `dt-blob-cm4s-dsi0-i2c01.bin`.

If none of these works, provide the exact display model/link or a photo of its
label. A non-official DSI panel may need a different firmware display driver;
a dt-blob only changes pin/port selection and cannot add support for an
unknown panel.

## Rebuild

With `dtc` installed:

```sh
dtc -I dts -O dtb -o dt-blob.bin dt-blob-cm4s-dsi1-i2c01.dts
```

The `dtc` warnings about unit addresses are expected for this firmware blob
format.