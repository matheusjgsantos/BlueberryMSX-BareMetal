# External display config

This profile is deliberately generic. It does not force HDMI group, mode,
drive, boost, hotplug or overscan settings; the Pi firmware negotiates the
monitor's preferred mode through EDID.

The application is also left at its built-in framebuffer default (800x480,
with a centered 4:3 letterbox). If a slower display or a strict frame-budget
target needs a smaller framebuffer, add `width=640 height=480` to
`cmdline.txt`; that is an application setting, not an HDMI output mode.

The lab HD31 capture config remains in `../uart-dev/` because HD31 was verified
stable only with a fixed 640x480 timing (`hdmi_group=1`, `hdmi_mode=1`).
