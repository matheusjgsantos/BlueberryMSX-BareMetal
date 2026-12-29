# msx.ini framebuffer override verification (2026-12-29)

Board: Waveshare Compute Module 4S, CM4S DWC2 image built from the
configurable-resolution working tree.

- Image: `src/app/msx.img`, 652,896 bytes, SHA-256
  `9d096ef6aed77052271913d017386f688c278652773d541134c3e001641fb3c0`.
- The board's original `msx.ini` was backed up before the test and restored
  afterward.

## 800x600

`msx.ini` on the data partition:

```ini
video.width=800
video.height=600
```

`hwlab control --command VIDEO`:

```
VIDEO: ready=1 rgb0=2424FF different=1172 hash=7578D1C5 fb=800x600 pitch=1600 depth=16 blit=1 fbd=11445 fbh=E7DD6B85 fbpx=0000213F/0000213F
```

## 1024x768

`msx.ini` on the data partition:

```ini
video.width=1024
video.height=768
```

`hwlab control --command VIDEO`:

```
VIDEO: ready=1 rgb0=2424FF different=1172 hash=7578D1C5 fb=1024x768 pitch=2048 depth=16 blit=1 fbd=18752 fbh=625613C5 fbpx=0000213F/0000213F
```

`hwlab control --command PERF`:

```
+PERF: frames=600 render_avg_us=416 render_max_us=537 blit_avg_us=17788 blit_max_us=17887 fb=1024x768
```

The 1024x768 blit average exceeds the 16.7 ms 60 Hz frame budget. Use
1024x768 as an output timing with an 800x600 framebuffer rather than as the
emulator framebuffer on this board.