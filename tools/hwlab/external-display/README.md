# External display config

This profile is deliberately generic. It does not force HDMI group, mode,
drive, boost, hotplug or overscan settings; the Pi firmware negotiates the
monitor's preferred mode through EDID.

The application is also left at its built-in framebuffer default (800x480,
with a centered 4:3 letterbox). If a slower display or a strict frame-budget
target needs a smaller framebuffer, add `width=640 height=480` to
`cmdline.txt`; that is an application setting, not an HDMI output mode.
`msx.ini` can override both the default and the cmdline setting with
`video.width`/`video.height` (for example `800` and `600`), applied before the
blitter initializes. Recommended presets are 640x480, 800x600 and, after a
`PERF` check, 1024x768. For a monitor that does not scale correctly, force a
matching 4:3 timing in `config.txt` (DMT 800x600 is `hdmi_group=2`,
`hdmi_mode=9`; 1024x768 is mode 16) and `disable_overscan=1`.
CM4S hardware verification on 2026-12-29 confirmed both 800x600 and 1024x768
framebuffer overrides. The 1024x768 software blit measured about 17.8 ms, so
keep that mode for output scaling with an 800x600 framebuffer.

The lab HD31 capture config remains in `../uart-dev/` because HD31 was verified
stable only with a fixed 640x480 timing (`hdmi_group=1`, `hdmi_mode=1`).
