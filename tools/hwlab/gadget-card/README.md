# CDC control-channel boot option

`cmdline.txt` selects the USB CDC-ACM gadget in the bare-metal app. For the
one-time setup, deploy this plain file to the boot partition while the CM is
exposed by rpiboot:

```sh
tools/hwlab/hwlab deploy \
  --file tools/hwlab/gadget-card/cmdline.txt:cmdline.txt
```

This changes USB OTG from host mode (physical USB keyboard) to gadget mode
(SLAVE CDC-ACM control port). It does not modify `config.txt`, the data
partition, or any release bundle. Restore host mode by deploying a
`cmdline.txt` containing `usbmode=host` or by removing the app option.

This boot option enables control commands only. Image upload and switchless
image selection still require the separate persistent boot-manager work in
`Docs/REMOTE_LAB_CONTROL.md`.
