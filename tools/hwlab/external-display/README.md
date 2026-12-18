# External display config

Use this config when the target is a normal HDMI monitor instead of the
lattepanda HD31 capture path.

- `hdmi_group=2`, `hdmi_mode=16` selects VESA DMT **1024x768 at 60 Hz**
  (XGA), a standard 4:3 mode supported by many older monitors.
- `disable_overscan=1` prevents firmware cropping.
- `cmdline.txt` also requests a 1024x768 framebuffer, so the app letterboxes
  the native VDP frame directly to XGA without GPU resampling.

The lab HD31 capture config remains in `../uart-dev/` because HD31 was verified
stable at 640x480 (`hdmi_group=1`, `hdmi_mode=1`) in this setup.
