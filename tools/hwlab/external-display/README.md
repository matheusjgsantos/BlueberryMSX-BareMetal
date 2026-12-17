# External display config

Use this config when the target is a normal HDMI monitor/TV instead of the
lattepanda HD31 capture path.

- `hdmi_mode=4` (720p60 CEA) is widely supported by monitors.
- `disable_overscan=1` prevents firmware cropping.
- `cmdline.txt` keeps a 640x480 framebuffer; the app letterboxes the native
  VDP frame to 4:3 and the GPU scales the framebuffer to the 720p output.

The lab HD31 capture config remains in `../uart-dev/` because HD31 was verified
stable at 640x480 (`hdmi_mode=1`) in this setup.
