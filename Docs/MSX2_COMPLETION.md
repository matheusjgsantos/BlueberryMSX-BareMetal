# MSX2 completion gate (v2)

For the current branch, hardware, SD-card and next-action handoff, see
`Docs/RESUME.md` (last updated 2026-12-29).

MSX2 is **not complete**. A game booting, a passing synthetic test, or a correct
HUD is not a release qualification. Do not release v2 or begin the MSX2+
implementation phase until the MSX2 gate below is satisfied. No game-name,
cartridge-hash, PC, or sprite-specific exceptions belong in the VDP.

## Reference hierarchy

1. Yamaha V9938 data book / MSX2 Technical Handbook, including command,
   sprite, timing, register and port definitions.
2. `../BlueberryMSX/BlueberryMSX-2.0plus/Src/VideoChips/`:
   `VDP.c` (ports/timing/table masks), `SpriteLine.h` (sprite evaluation),
   `Common.h` (scanout) and `V9938.c` (command engine).
3. `../openMSX/src/video/`: `VDP.cc`, `SpriteChecker.cc`,
   `SpriteConverter.hh`, `VDPCmdEngine.cc`, `PixelRenderer.cc` and bitmap
   converters. Cross-check disagreements rather than copying old shortcuts.
4. Runtime openMSX MCP at `http://raspberrypi3b.local:3000/mcp`. Verify actual
   gameplay by screenshot; attract/story mode may also enable line interrupts.
5. MSXBarePi: `https://github.com/sandersouza/msxbarepi` (public source;
   `docs/machine-profiles/msx2.md` and
   `src/backend/msx/modules/fmsx/fmsx_local/V9938.c`). It uses a modified
   fMSX VDP, not this project's blueMSX-derived chip; compare its whole-machine
   profile and time-driven command execution, but do not import its
   BIOS-PC-specific timing boosts or assume its VDP is an independent Yamaha
   conformance oracle.

Register encodings and coordinates must be tested against reference semantics,
not inferred from a single title. The reference's internal border-buffer X
bias is not an output-pixel offset. Physical VRAM is the common dump format;
CPU/table addresses are mapped separately for planar modes.

## Audit findings and current implementation tranche

### Active display and presentation

The old renderer and app hardcoded 256x192. A centred 212-line crop removed
the HUD; retaining the top 192 rows restored it but removed 20 bottom rows.
Neither policy implements a 212-line display.

Current implementation: `v9938_render()` reports 192/212 active rows for
SCREEN 4-8 and scans out the native horizontal dot count: 512 for SCREEN 6/7
and TEXT2, 256 for the other modes. Callers allocate
`V9938_MAX_DISPLAY_WIDTH` x `V9938_MAX_DISPLAY_LINES`, the app scales the
complete source into a centered 4:3 active rectangle (black letterbox borders
on wider/taller framebuffers) and the frame dump hook, periodic PPM and
ALT+F10 capture all write the real width and height. There is no crop,
downsample or source-side resampling. The `.VDS` binary format is unchanged.
Hardware verification on 2026-12-17 (HD31, 640x480) used the lab
`tools/hwlab/uart-dev/config.txt` (`hdmi_group=1`, `hdmi_mode=1`,
`disable_overscan=1`) and `cmdline.txt` (`usbmode=host width=640 height=480`).
The C-BIOS logo and menu both fill 640x480 without the earlier shifted/cropped
geometry, and a 10-second final capture was stable (`VIDEO ready=1 fb=640x480
pitch=1280 depth=16 blit=1`). Evidence:
`test-images/hwlab-runs/20261217T023037Z-work-sd-final-verify/` and the
fresh-boot transition capture `20261217T022152Z-cbios-logo-transition-640/`.
A stable-SD A/B capture (`20261217T022556Z-stable-sd-logo-transition/`) showed
large margins/non-full-frame geometry on the old card, confirming the fix.
A follow-up game smoke suite (`20261217T031400Z-hw-game-suite/`) loaded
ALESTE, GRADIUS, NEMESIS3, PACMAN, GOONIES and F1SPIRIT through the UART
`ROM <file>` command. Every title returned `+OK loading ROM`, advanced
frames with `cart=ROM FROM FILE`, and produced non-black VDP framebuffer
output; captures are in the per-game `hw-game-*` run directories.
Legacy-mode output remains 256x192. Legacy SCREEN 1-3 now uses the V9938
programmable palette and per-raster register state through a TMS9918
single-line renderer, rather than an end-of-frame snapshot and the fixed MSX1
palette. The line state holds the display/mode registers and a palette
snapshot, so legacy tile bases, bitmap/text tables, mode changes and palette
writes all split at the raster line where the CPU write occurred. The frame is
as wide as its widest line; 256-dot lines inside a 512-dot frame keep their
native dots and use backdrop for the remaining dots.

### Text modes

TEXT2 used to be fed through the TMS9918 adapter as 80 columns of 3-dot cells,
which folded the line into 240 dots. It now has its own scanout:

- 80 columns of 6-dot glyphs (480 dots) between 8-dot background borders in the
  512-dot line, foreground R#7 high nibble and background R#7 low nibble.
- Name table `R#2<<10` masked to a 4 KiB window, 80 bytes per character row;
  pattern generator `R#4<<11` masked to a 2 KiB window; glyph dots are the six
  high pattern bits `0x80..0x04`.
- The blink table is `(R#3<<6)` masked to a 512-byte window: one bit per
  character, ten bytes per character row. While the blink phase is ON, a set bit
  swaps in the R#12 high/low colours.
- Blink is frame-clocked: R#13's high nibble is the ON period and the low nibble
  the OFF period in units of ten frames, and any R#13 write restarts the phase
  in the ON state (openMSX `VDP::frameStart` / `changeRegister`). A zero period
  is a stable colour. The undocumented R#1 bit 2 "fast blink" line-clock mode is
  not emulated.
- R#23 scrolls the whole text plane in dot lines, so the character row and the
  pattern row both follow it (blueMSX `RefreshLineTx80`). openMSX only rotates
  the pattern row; the two disagree once the scroll crosses a character cell and
  blueMSX is the primary reference here.
- Text modes display no sprites (blueMSX `RefreshLineTx80` never evaluates the
  sprite line; openMSX `DisplayMode::getSpriteMode` returns 0). The V9938 legacy
  adapter therefore disables sprite output for TEXT1 as well.

TEXT1 (40 columns) now uses its own V9938 scanout: 40 six-dot glyphs between
8-dot background borders at x=0..7 and x=248..255, R#2-masked name-table
addressing, R#4 pattern table, R#7 text colours and R#23 scrolling. It outputs
192 or 212 active rows according to R#9, with no sprites. Contrary to the
earlier checklist assumption, **TEXT1 does not use a blink table**: blueMSX
`RefreshLine0` and openMSX `CharacterConverter::renderText1` use only R#7.
R#3/R#12/R#13 affect TEXT2 blink but not TEXT1; the regression asserts this.
The two references differ on whether R#23 also scrolls TEXT1's character row;
this implementation follows blueMSX (the project's primary reference), as
for TEXT2. Host-tested, not yet hardware-verified.

### Sprite mode 2

The previous port assumed the colour table was always `SAT - 512`, mixed a
ten-line crop into sprite Y, conflated collision occupancy with display
priority, and approximated CC chains with a per-pixel flag. All are device
semantics errors, not game quirks.

Current working-tree changes:

- Decode the sprite table as the reference masked 1 KiB window, including
  R#5's colour-index mask bits. Test both normal and unusual SAT halves.
- Map SAT/colour/pattern reads to physical VRAM in SCREEN 7/8.
- Use the same active-line origin as bitmap output, preserving the legitimate
  SAT `Y + 1` convention but removing the mode-dependent `+10`.
- Evaluate eight sprites per line (leading CC sprites still count); preserve
  leading-CC suppression and consecutive following-CC OR composition.
- Draw back-to-front; transparent zero does not hide lower-priority sprites.
- Separate collision from drawing; IC or CC excludes either participant;
  record the first collision coordinates with the documented +12/+8 bias.
- Clear S#0's F/overflow/collision flags on acknowledgment.
- Use the fixed SCREEN 8 sprite palette. In SCREEN 6 each sprite dot covers
  two screen dots at the same palette colour (reference GRAPHIC6 sprite
  branch); SCREEN 7 is 1:1 in the 512-dot grid and SCREEN 5 keeps its
  documented one-dot approximation.

Sprite status is still evaluated by the frame renderer, not the emulated beam.
This tranche does not claim cycle/line-accurate sprite-status completion.

Sprite scanout now uses the same per-raster-line register state as bitmap
scanout: R#1 (display/size/magnification), R#5/R#11 (attribute/colour table),
R#6 (pattern table), and R#8 (sprite disable/colour zero), alongside R#23.
The old renderer applied final-frame sprite registers to *every* line even if
software changed the sprite tables during the frame. Both the reference
blueMSX `VDP.c` register update (which calls `sync` before changing a
register) and openMSX's time-dependent sprite checker require raster-time
table selection. `host-test/vdp_raster_split_test.c` now tests mid-frame table,
pattern, size, enable, and blanking-to-active transitions without game data.
New `.CMD` raster lines include these sprite registers; offline replay also
accepts old `.CMD` files, using their final `.VDS` sprite registers because
older captures did not record the earlier values.

Hardware `capture/F000104B.{PPM,VDS,CMD}` (corrected source-stride image)
replays byte-for-byte as captured. Removing sprites in offline replay removes
177 pixels in the top ten rows, and the new capture set has different final
R#5/R#6 values across frames. This does **not** establish which sprite
register values were in force on the HUD raster lines of those old captures,
or prove that sprite latching resolves the observed HUD leak. Fresh hardware
capture and comparison with reference gameplay are required. `.VDS` records
end-of-frame VRAM only, so even the new register trace cannot reconstruct
pixels that were overwritten earlier in the frame; beam-time VRAM and sprite
status remain separate completion work.

### CPU VRAM protocol

Current working-tree changes: apply the SCREEN 7/8 planar mapping to CPU
prefetch/read/write; keep pointer increment in the logical address domain;
increment R#14 at wrap in extended modes rather than legacy modes; cancel a
pending control word on reads/data writes and palette pairing on R#16 writes.
Register masks, some indirect-register behavior and CPU-access timing still
need the full port conformance matrix.

### Commands and status

Implemented from `V9938.c` (`SrchEngine`, `LineEngine`, `LmcmEngine`) and
cross-checked against `VDPCmdEngine.cc` (`executeSrch`, `executeLine`):

- `LINE` (§ opcode `0x70`): major axis from ARG bit 0, X/Y direction from bits
  2/3, minor-axis accumulator starting at `(NX-1)/2`, `NX+1` dots, the
  documented extra minor step, and the top-border stop (`TY<0 && DY<0`); the
  bottom border wraps.
- `LMCM` (opcode `0xA0`): one pixel per read of R#44 through the indirect port,
  with the TR fetch / CPU-read / next-fetch handshake and CE cleared only after
  all pixels are handed over. `0xA0` is no longer decoded as a byte fill.
- `SRCH`: stops on `(pixel == CL) XOR ARG.EQ` (so ARG.EQ set means "find a
  pixel that differs"), sets S#2 BD on a match, clears it when the line boundary
  ends the search, and publishes the result X in S#8/S#9 (`0xFE | bit 8`)
  instead of writing R#32/R#33. Reading S#9 resets BD.

The command engine now also has a machine-timed incremental path. When the MSX
machine enables VDP timing, commands start with CE set and advance a budgeted
number of bytes/pixels per emulated master tick from `v9938_set_frame_time`;
the budget model uses the display/sprite timing table, so active display and
sprites slow command progress. CPU->VDP (LMMC/HMMC) writes latch CL and
clear TR; the command engine consumes the latched byte on its command clock,
so software may stream OTIR writes without polling TR. VRAM->CPU (LMCM)
uses the TR fetch/read handshake, and CMD=0 aborts an active command.
Direct `v9938_create()` users keep the immediate semantics used by the device
unit tests. `host-test/vdp_incremental_command_test.c` covers HMMM,
HMMC/LMCM backpressure, C-BIOS-sized HMMC streaming across frame wraps,
POINT/PSET/SRCH/LINE, LMMV/LMMM, HMMV/YMMM, abort and sprite/display
contention.

## Mandatory release blockers

Unchecked items are not implemented/verified, even if some happy paths work.

### VDP scanout

- [x] GRAPHIC1-7 and MULTICOLOR mode coverage, including 192/212-line
      selection where applicable. GRAPHIC1/2 and MULTICOLOR now have
      per-raster register/palette state and 212-line legacy scanout.
- [x] Full native horizontal resolution for SCREEN 6/7 and TEXT2: 512 dots
      end-to-end (renderer, blit, PPM/capture, replay).
- [x] TEXT2 80-column text renderer: 6-dot glyphs between 8-dot borders,
      R#3 blink table with R#12 colours and the R#13 frame period.
- [x] TEXT1: 40 six-dot columns between 8-dot borders, masked name/pattern
      tables, R#7 colours and 192/212-line output; TEXT1 has no blink table
      in blueMSX/openMSX. Host-tested; hardware verification pending.
- [x] R#1 blanking and R#8 TP/color-zero policy in backgrounds and sprites;
      mid-frame mode/blanking/palette/sprite-table changes latched correctly.
      R#1 display-off and R#8 TP are covered in the native SCREEN 4-8,
      TEXT1/TEXT2 and sprite-2 scanout paths; SCREEN 8 direct-colour zero stays
      opaque, and SCREEN 6 uses the separate even/odd two-bit R#7 backdrop.
      Host tests include SCREEN 5-8, TEXT1/TEXT2 and sprites plus an
      R#1/R#8 raster split and VBlank carry. Legacy SCREEN 1-3, mid-frame
      legacy/bitmap mode changes, and mid-frame palette writes have per-line
      coverage (`test_legacy_raster_register_split`,
      `test_midframe_mode_split`, `test_midframe_palette_split`).
      Hardware verification on 2026-12-18 used `VDP_REG_SPLIT.ROM`, with
      bands for TP=0, TP=1 + alternate sprite table + palette write, R#1
      blanking and a SCREEN 4 mode switch. The HD31 capture matched the
      host render at 99.58% overall / 99.53% foreground palette agreement;
      evidence is in `test-images/2026-12-18-vdp-register-verification/`.
- [ ] External superimposition (V9938 video input) is not implemented and is
      tracked separately from the register/raster policy above.
- [x] Tile-table masking/vertical scroll, R#18 set-adjust and border
      placement. Legacy GRAPHIC1/2/3 and MULTICOLOR now apply R#23 with an
      8-bit line counter to both the name row and the pattern/colour row,
      with 10-bit name-table windows and R#3/R#4 8 KiB table masks; R#25 bit
      0 clears name-table bit 15. R#18's high nibble is the vertical
      set-adjust (`(R#18 >> 4) ^ 7`, matching openMSX) and moves both the
      active-area origin and the R#19 line interrupt. The low nibble is the
      horizontal set-adjust (`((R#18 & 15) ^ 7) - 7`, matching openMSX and
      blueMSX): the composited raster (tiles/bitmap, sprites and borders)
      shifts by that many dots, with backdrop filling the exposed edge.
      `test_r18_horizontal_set_adjust` covers left/right shifts and edge
      fill in SCREEN 4; TEXT1/TEXT2 retain their 8-dot borders.
      Hardware-confirmed with Space Manbow's scrolling on Pi 3.
- [x] R#9 interlace and even/odd page selection, field status and output.
      S#2 bit 1 (EO) toggles on every `v9938_frame_start()` (openMSX
      `VDP::frameStart` / blueMSX `vdpStatus[2] ^= 0x02`); R#9 bit 2
      alternates bitmap pages (even field forces page 0, odd field uses the
      R#2 bit 5 page, with R#25 bit 0 still forcing page 0); R#9 bit 3 is the
      interlace enable. `v9938_interlaced()` and `v9938_field_odd()` expose
      the field/interlace state for host presentation/deinterlacing. The
      renderer outputs the current field's 192/212 active rows; the
      odd-field half-line offset and two-field composition are presentation
      concerns outside the VDP renderer. Host-tested; hardware verification
      pending.
- [x] NTSC/PAL frame timing/pacing and beam/status consistency. R#9 bit 1
      selects PAL timing (313 lines, 50 Hz) and is latched at frame start;
      `v9938_frame_lines()`/`v9938_pal_timing()` expose it, `display_line_zero`
      uses the 36-line PAL top border, and `v9938_set_frame_time` maps the
      frame using the active line count. The app now uses `msx_frame_ticks()`
      (NTSC 357954 / PAL 429545) for CPU/VDP time and a 60/50 Hz frame pacer
      (`frame_pacer_finish_hz`). S#2 VR (bit 6) is computed from the beam
      position outside the active display, HR/EO are preserved, and S#0 F /
      S#2 VR are independent. Host-tested; hardware verification pending.

### Commands and status

- [x] LINE and LMCM, including directions, extents and CPU read handshake.
      Host-tested in SCREEN 5; extent/clip edges and SCREEN 7/8 still untested.
- [x] SRCH EQ polarity, boundary/BD handling, result in S#8/S#9 (not R#32/33).
      Host-tested; S#8/S#9 backed by `status[8]`/`status[9]`.
- [x] POINT/PSET/LMMV/LMMM/LMMC/HMMV/HMMM/YMMM/HMMC across SCREEN 5-8,
      all logical operations, zero extents, clipping, overlap and argument
      bits. `host-test/vdp_command_test.c` covers PSET/POINT, LMMV logical
      operations 0-15 and transparent colour zero, LMMM overlap direction
      (DIX/DIY), HMMV/HMMM/YMMM, LMMC/HMMC and LMCM DIY clipping in all four
      bitmap modes, plus zero/small NX and NX/DX edge cases. Byte-command
      extents now match the reference: NX/PPB == 0 means a full line, and an
      out-of-range DX/SX processes one element instead of underflowing.
      Host-tested; hardware verification pending.
- [x] Completion-register updates, CL/R#44/S#7 consistency and abort
      behavior. Completed commands update SY/DY/NY as the reference does
      (LMMV/HMMV/LMMC/HMMC: DY/NY; LMMM/HMMM/YMMM: SY/DY/NY; LMCM: SY/NY;
      LINE: DY), while NX and SX/DX keep their programmed values. POINT sets
      CL (R#44) as well as S#7, and an S#7 read clears TR. R#46 reads LO plus
      CM while a transfer is active and LO after completion/abort; CMD=0
      aborts the active command. Host-tested; hardware verification pending.
- [x] Incremental time-driven execution with CE/TR/backpressure, display and
      sprite contention; delaying CE after instantaneous writes is insufficient.
      The MSX machine enables a timing mode in the V9938: command start sets CE
      and queues work, and `v9938_set_frame_time()` advances a master-tick
      budget. Byte commands use the reference VDP timing tables (HMMM
      92/136/92/97, HMMC/HMMV 49/65/49/62 cycles per byte) with
      sprite/display contention, pixel commands scale by pixels-per-byte,
      CPU transfers latch CL/clear TR, and CMD=0 aborts.
      `host-test/vdp_incremental_command_test.c` covers HMMM, HMMC/LMCM
      backpressure, POINT/PSET/SRCH/LINE, LMMV/LMMM, HMMV/YMMM and abort;
      direct `v9938_create()` tests keep immediate semantics. Hardware
      verification on 2026-12-17 used `VDP_CMD_BLIT.ROM` (LMMV/HMMV/LMMM/
      HMMM/YMMM/PSET/LINE/SRCH/POINT) and `VDP_CMD_CPU.ROM` (LMMC/HMMC/LMCM
      with TR-driven readback), with `VDP_SPRITE.ROM` covering mode-2
      patterns/colours/collision/overflow. UART markers matched the host and
      HD31 captures agreed with host palette-classified renders (sprite
      99.47%, blit 94.35%, CPU transfer 98.06%); evidence is under
      `test-images/hwlab-runs/20261217T030141Z-hw-vdp-sprite-640/`,
      `20261217T030813Z-hw-vdp-cmd-blit-timing/` and
      `20261217T030334Z-hw-vdp-cmd-cpu-640/`. The HMMM CE polling count
      is `0x019E` (414) on both host and hardware, so the timed engine's
      duration is hardware-verified in addition to the opcode result paths.
      A follow-up C-BIOS logo fix uses the fast HMMC/HMMV timing table and
      preserves the command clock across frame wraps; CPU R#44 writes now
      latch CL instead of being dropped while TR is clear. The full 10,880-byte
      C-BIOS logo stream is covered in `vdp_incremental_command_test.c`.
      Hardware-confirmed on 2026-12-17 with Pi 3 image SHA-256
      `5322b631c291e7bd928d4667b2e0676e57d356c47b2c702a475c4ba018d96768`:
      the C-BIOS MSX2 logo is no longer garbled or slanted, while Space
      Manbow remains correct in the same SCREEN 5 mode.
- [x] S#0 F latch independent of IE0; enable changes recompute interrupt line.
      F now latches even with IE0 off, and writes to R#0/R#1 recompute the
      shared INT line from F/IE0 and the line latch/IE1. Host-tested;
      hardware verification pending.
- [x] S#1 line latch/acknowledgment and correct rescheduling/enable semantics.
      R#19 matches that land beyond the line-counter reset point after
      wrapping are marked as never occurring (openMSX scheduleHScan), the
      latch re-arms each frame after acknowledgement, and IE1 enable changes
      recompute INT. Host-tested; hardware verification pending.
- [x] S#2 VR/HR/EO and command flags dynamic at documented boundaries.
      EO toggles at frame start; VR is set outside the active display plus
      the one-line pre-display window, HR follows the horizontal phase,
      CE tracks command execution, and TR follows transfer readiness.
      Host-tested; hardware verification pending.
- [x] S#3-6 collision coordinate reads/clear semantics; S#8/9 command results.
      S#4/S#6 return the high-bit masks (0xFE/0xFC), reading S#5 clears all
      four collision coordinate bytes, and S#9 reads reset BD after SRCH
      results in S#8/S#9. Host-tested; hardware verification pending.
- [x] CPU INT follows remaining VDP sources after any status read, rather than
      unconditionally clearing for port 0x99 reads. S#0 and S#1 acknowledge
      only their own source; unrelated status reads leave INT asserted.
      Host-tested; hardware verification pending.
- [x] Sprite overflow/collision status evaluated at beam time, independent of
      rendering/capture frequency; no capture-induced machine-state mutation.
      `v9938_set_frame_time` evaluates each active line as the beam crosses it
      (mode 2 through `render_sprites2_line` with no draw buffer, mode 1
      through `tms9918_sprite_status_line`), sets `spriteStatusEvaluated`,
      and the renderer then leaves S#0/S#3-6 untouched. Direct render-only
      callers keep the old behavior. Host-tested; hardware verification
      pending.
- [x] Register masks/reset values, latch cancellation and R#17 restrictions.
      V9938 control-register write masks (including R#24-31 reserved and
      R#17 bit 6) and command-register widths are applied; power-on presets
      are R#21=0x3B/R#22=0x05 with the other control registers zero
      (data book), and control/palette/CL latches cancel as documented.
      Host-tested; hardware verification pending.

### Whole-machine MSX2 requirements

- [x] Expanded slot and memory mapper tests against BIOS-visible behavior.
      `msx_create_profile(MSX_MACHINE_MSX2)` installs a 128 KiB (8 segment)
      memory mapper in subslot 3-3; ports 0xFC-0xFF read back the segment
      with the documented high-bit mask, and each 16 KiB region maps its
      selected segment. `host-test/msx2_mapper_test.c` covers register
      read-back, all eight segments, shared/independent pages and slot
      reuse; `host-test/msx2_boot_test.c` verifies C-BIOS CHKRAM programs
      mapper pages 3,2,1,0. Host-tested; hardware verification pending.
- [x] RP5C01 RTC ports/banks and reset/persistence policy.
      `src/core/msx_rtc.c` implements B4 register select / B5 data with
      four 13-register blocks (time, alarm, two 4-bit RAM blocks), mode/
      test/reset registers 13-15, register masks, and time advance driven by
      the host-provided `rtc_now` (Unix seconds, UTC; the app feeds
      `CTimer::GetTime()`). Reset loads the supplied time, restores the
      timer-enabled mode and clears the latch; RAM blocks are preserved.
      No battery-file persistence yet (documented policy). Host-tested;
      hardware verification pending.
- [ ] Disk controller/ROM/media boot and software-visible timing/errors.
      C-BIOS 0.38's `cbios_disk.rom` loads in slot 3-1 for MSX1/MSX2 and a
      National-style WD2793 (`src/core/msx_disk.c`) answers at
      `0x7FB8-0x7FBC`. Raw drive-A/B images come from `disk.drivea` and
      `disk.driveb` in `msx.ini`; empty drives report not-ready and C-BIOS
      returns to Disk BASIC, and dirty images are written back through core 0.
      The controller now has independent A/B media, time-driven Type-I seek
      and Type-II DRQ pacing, LOST-byte status, read/write-track support for
      standard IBM-style 512-byte-sector tracks, and per-drive dirty/writeback
      state. Host coverage includes CHS reads/writes, write-protect, RNF,
      timed DRQ/seek, formatting, two-drive selection and the C-BIOS
      boot/no-media tests, plus CM4S disk boot and exact sector writeback.
      Exact rotational latency, copy-protection/raw formats, and the MSX2+
      3-1 music / 3-3 disk layout remain open, so the whole-disk gate is not
      complete.
- [ ] BIOS/BASIC boot and applicable firmware expectations explicitly tested.
      C-BIOS 0.38 clean-room BASIC reaches its MSX1, MSX2 and MSX2+ ROM-set
      prompts in `host-test/cbios_basic_boot_test.c` (run with
      `run_cbios_basic_boot_test.sh`). The MSX2+ check runs on the MSX2 core
      profile; it is not MSX2+ machine qualification. CM4S hardware verified
      the MSX2 BASIC prompt, MSX1/MSX2 disk boot and cartridge boot on
      2026-12-28; the remaining board-family matrix stays open.
- [x] Physical slot, mapper, keyboard, joystick and PSG regressions remain
      intact. Host regressions pass: `mapper_policy_test` (ASCII8/16,
      Konami, Konami-SCC, non-power-of-two bank counts and guess),
      `megarom_bus_test` (bus-backed slot and cartridge mapper writes),
      `hid_keydiff_test` (USB keyboard repacking), and `psg_test`
      (including the joystick read sequence). Host-tested; physical-hardware
      verification pending.
- MegaROM mapper fixes (2026-12-18): ASCII16 now has its own 16 KiB bank
      decode (`0x6000`/`0x7000`) instead of being approximated by ASCII8;
      bank reads wrap modulo the actual bank count, so 56 KiB (7 banks) and
      1,248 KiB (156 banks) images no longer corrupt bank numbers; auto
      detection now selects ASCII16 for XEVIOUS and Zanac Ex, ASCII8 for
      XGR1Trial, and Konami-SCC for Brunilda. All four reached and stayed in
      game code with non-black output on Pi 3 hardware; full play testing
      remains with the user.
- [x] Pi 3 performance budget with native-height output and deterministic
      pacing. Measured 2026-12-18 using the app's `PERF` UART command and the
      PACE/SB telemetry. C-BIOS, Zanac Ex, Space Manbow, Aleste, Xevious,
      XeGrader, Brunilda, `VDP_512.ROM` and `VDP_INTERLACE.ROM` all held
      ~60 FPS; render was 1.1-2.7 ms and the optimized blit ~5 ms per frame
      with a 640x480 internal framebuffer. The external profile is now
      deliberately generic: HDMI mode/hotplug/drive/boost/overscan are left
      to firmware/EDID defaults and the app uses its built-in 800x480
      framebuffer (measured ~5.6 ms blit, still ~60 FPS). A native 1024x768
      software framebuffer misses the budget, so the hardware scaler is
      preferred for XGA output. Evidence and host checks:
      `test-images/2026-12-18-pi3-performance/`.

YJK/YAE, V9958-specific horizontal scrolling/masking and later CPU/platform
extensions are **not V9938/MSX2 requirements**. Track them in MSX2+ and later
phases, rather than expanding this gate with unrelated features.

## Conformance and evidence

Run the cheapest device checks before app builds:

```sh
bash host-test/run_v9938_test.sh
bash host-test/run_vdp_test_rom_test.sh
sh host-test/run_vdp_advanced_test_rom_test.sh
sh host-test/run_vdp_hw_verification_test.sh
sh host-test/run_msx2_mapper_test.sh
sh host-test/run_msx2_rtc_test.sh
gcc -O1 -Wall -Wextra -Isrc/app host-test/framebuffer_blit_test.c \
    -o host-test/framebuffer_blit_test
./host-test/framebuffer_blit_test
sh host-test/run_msx1_boot_test.sh
sh host-test/run_msx2_boot_test.sh
sh host-test/run_cbios_basic_boot_test.sh
sh host-test/run_disk_fdc_test.sh
sh host-test/run_cbios_disk_boot_test.sh
sh host-test/run_coleco_machine_test.sh
bash host-test/circle_fat/run_fat_path_test.sh
make -C src/app RASPPI=3
```

`v9938_conformance_test.c` covers native row 211 and output bounds, 192/212
sprite alignment, planar tables and CPU uploads/readback, table-window masks,
CC grouping/leading CC/transparent priority, IC/CC collisions and ninth-sprite
status, 16x16 quadrants, EC/magnification, and latch cancellation. The raster
suite checks VBlank carry and page/scroll splits; `vdp_command_test.c` covers
the command engine across SCREEN 5-8, logical operations, zero extents,
clipping, overlap, argument bits, completion registers, CL/S#7 and abort.
Add boundary and negative cases for every new device behavior; a test
preserving an old incorrect assumption is not a reference oracle.

For game validation, capture matching state and inspect real gameplay. Compare
physical VRAM/palette/registers first, then reference rendering of those same
bytes. A synthetic test pass is not a claim that the numbered pickup sprites
are fixed on hardware. Require visible full-height output, correct layered
sprites and no regressions across a fixed multi-title/multi-mode matrix on
both Pi 3 and Pi 4 before release. Keep host, emulator-reference and hardware
results separate in reports.

## Verification record

### 2026-12-29 (Configurable framebuffer resolution)

- `msx.ini` now accepts `video.width` and `video.height`. The app applies
  the pair through `CScreenDevice::Resize()` after configuration is loaded
  but before `VDPBlit_Init()`, so the VDP's native 256/512-dot output is
  unchanged and the existing 4:3 letterbox scales to the new framebuffer.
  Invalid/missing pairs are rejected with a log message; unsupported sizes
  fall back to the previous framebuffer. The boot-partition `cmdline.txt`
  `width=`/`height=` options remain supported, with `msx.ini` taking
  precedence.
- Physical HDMI timing remains a `config.txt`/EDID setting. The README now
  documents the 640x480, 800x600 and 1024x768 4:3 presets and the matching
  DMT/CEA mode numbers for displays that do not scale correctly.
- Host verification: the full documented suite passes (V9938, VDP test ROMs,
  advanced/hw VDP, mapper, RTC, MSX1/MSX2 boot, C-BIOS BASIC/disk, WD2793,
  Coleco). Builds pass: Pi 3 `msx.img` 622,056 B, `_end=0x001b7230`;
  Pi 4 xHCI `msx.img` 670,056 B, `_end=0x001c2e38`; CM4S DWC2 `msx.img`
  652,896 B, `_end=0x001beb38` (each Pi 4 USB library rebuilt for its
  variant).
- CM4S hardware verification: setting `video.width=800`,
  `video.height=600` produced `VIDEO ... fb=800x600 pitch=1600 depth=16
  blit=1`; `1024x768` produced `fb=1024x768 pitch=2048 depth=16 blit=1`.
  The latter's `PERF` measured `blit_avg_us=17788`, above the 16.7 ms 60 Hz
  budget, so 1024x768 is recommended only as an output timing with an
  800x600 framebuffer. The board's original `msx.ini` was restored after
  the test.

### 2026-12-29 (Virtual FDC timing, two drives and track codec)

- `src/core/msx_disk.c` now drives Type-I seek/step/restore and Type-II byte
  DRQ from the emulated master clock. `msx_step_frame()` advances the FDC
  alongside the VDP, so polling software observes BUSY/DRQ transitions and
  LOST status instead of instantaneous commands. Direct register-window unit
  tests can still disable timing with `msx_disk_set_timing_mode()`.
- Drive A and B have independent media, geometry, dirty state, and host
  locking/writeback APIs. The app accepts `disk.drivea` and `disk.driveb`
  (`disk.a`/`disk.b` aliases), preserves an 8.3 writable-leaf rule per image,
  and flushes each dirty drive independently.
- Read Track and Write Track implement a standard IBM-style 6250-byte MFM
  track with ID/data marks, CRC bytes, 512-byte sectors, and gap fill. The
  host test formats a 9-sector track, verifies all sector payloads, then
  reads the track back and checks its ID/data fields. This is not a
  copy-protection/raw-flux format and does not claim exact rotational latency.
- Host verification passed: `run_v9938_test.sh`, `run_vdp_test_rom_test.sh`,
  `run_vdp_advanced_test_rom_test.sh`, `run_vdp_hw_verification_test.sh`,
  `run_msx2_mapper_test.sh`, `run_msx2_rtc_test.sh`,
  `run_msx1_boot_test.sh`, `run_msx2_boot_test.sh`,
  `run_cbios_basic_boot_test.sh`, `run_disk_fdc_test.sh`,
  `run_cbios_disk_boot_test.sh`, `run_coleco_machine_test.sh`, framebuffer
  blit, and the Circle FAT16/FAT32 path suite. `disk_fdc_test` also passes
  under ASan/UBSan, including two-drive, timing and track-format cases.
  `cbios_disk_boot_test` now also boots `WRTEST.DSK`, whose regenerated boot
  code disables interrupts and handshakes DRQ per byte, then verifies the
  exact 00..FF x2 pattern in sector 2.
- Circle builds passed: Pi 3 `msx.img` 621,416 B, `_end=0x001b6fb0`;
  Pi 4 xHCI `msx.img` 669,480 B, `_end=0x001c2bf8`; CM4S DWC2 `msx.img`
  652,256 B, `_end=0x001be8b8`. The Pi 4 USB library was rebuilt for the
  selected xHCI/DWC2 variant before each app build. Hardware verification of
  the new FDC timing/format/drive-B paths remains pending. Physical USB-floppy
  work is parked on `parked/usb-floppy-teac` at `094c9af` pending FeatherWing
  hardware.

### 2026-12-18 (Pi 3 performance and XGA profile)

- The Pi 3 performance gate is closed. The optimized scaler, packed raster
  paths and serial-off heartbeat gate bring all measured workloads to
  ~60 FPS; see `test-images/2026-12-18-pi3-performance/README.md`.
  The normal external-display profile now leaves HDMI mode/hotplug/drive/
  boost/overscan at firmware defaults and does not force a framebuffer size
  (the app default is 800x480). The lab HD31 profile remains fixed at
  640x480 because it needs a stable capture timing.
- `PERF` is a read-only UART control command returning render/blit timing
  since the previous call; `tools/hwlab/hwlab_agent.py` treats it as
  read-only for retries.

### 2026-12-18 (Pi 4 / CM4S clean build and hardware matrix)

- The lab carrier now uses a **Compute Module 4S 1 GB**. A clean
  `RASPPI=4 CM4S_DWHCI=1` Circle/addon/app build was produced in the isolated
  `/data/Projects/MSX/circle-v9938-test-build` tree using the reproducible
  `tools/hwlab/cm4s-dwc2/circle-dwc2.patch` (0 `sdhost` symbols,
  `_end=0x001ba278 <= 0x208000`). Final image
  `test-images/2026-12-18-pi4-validation/msx-pi4.img`, 634,272 bytes,
  SHA-256
  `4d50255e28483fdd2f1d0e08f03e61639fba9d5a8bc13f7d740ed7e1844aca13`.
  `src/app` was then clean-rebuilt back to `RASPPI=3`. A standard Pi 4B/CM4
  image is built without `CM4S_DWHCI`.
- The original CM4 boot failure was a card-payload error: `config.txt`
  selected `msx-pi4.img` and `armstub7-rpi4.bin`, but both were absent.
  Boot-partition-only deployment restored them. The final image and config
  are in the test-image bundle with checksum manifest.
- Final-image hardware matrix passed: `VDP_512` (59.76 FPS), interlace
  (59.86), command (60.02) and register split (60.01); all 16 tested MSX1/
  MSX2 cartridges booted from the data partition and held 59.78-60.11 FPS
  (Zanac Ex, Space Manbow, Aleste, Xevious, XeGrader, Brunilda, V-Killer,
  Gradius, Nemesis 3, Pac-Man, Goonies, F1 Spirit, Salamander, Desolato,
  F1 Spirit II, Hero). C-BIOS measured 59.99 FPS, ~0.54 ms render and
  ~7.76 ms blit at 800x480.
- UART input, SD reads and ALT+F10 capture were exercised on the final image.
  `HOLD SPACE 500` changed Space Manbow's framebuffer hash/state; `SHOT`
  wrote new PPM/VDS/CMD triplets with the root fallback (the configured
  `MSX/CAPTURE` directory was unavailable). Evidence and `BOOT.LOG` are in
  `test-images/2026-12-18-pi4-validation/`.
- **CM4S USB is now enabled.** Circle 51's normal RASPPI=4 USB stack targets
  xHCI; the CM4S has DWC2. `tools/hwlab/cm4s-dwc2/` supplies an opt-in patch
  that compiles the existing DWC2 host driver with the DWHCI USB API while
  keeping RASPPI=4 for the rest of the system. The patched build enumerates
  the carrier hub and a Microsoft Nano Transceiver v2.0 receiver, logs
  `USB keyboard ready`, and the user confirmed physical SPACE input starts
  Space Manbow. `PERF` after the serial-off point measured 59.96 FPS with the
  keyboard attached. Standard Pi 4B/CM4 builds retain xHCI.
- **Lab caveats:** the HD31 must be actively streaming before power-on or its
  missing EDID stalls display initialization; normal displays are unaffected.
  The periodic ~127 ms stalls seen in serial logs are the existing 120-frame
  heartbeat diagnostics while serial is enabled, not USB; post-serial FPS is
  ~60.
- CM4S audio defaults to HDMI through the existing deferred
  `m_nAudioDestReq` path (the module has no 3.5 mm jack and AUTO does not
  drive HDMI there). With the forced lab HDMI timing, gameplay audio is
  non-silent (97.9% non-zero samples, peak 11588). The generic EDID profile
  remains the release configuration; audio through a normal HDMI display
  with audio EDID still needs validation.

### 2026-12-15 (lattepanda setup and first MSX2 provisioning; hardware verification incomplete)

- The remote lab host moved to `matheusjgsantos@lattepanda.local`.
  `tools/hwlab/hwlab` now uses that SSH destination by default and
  `HWLAB_HOST` still overrides it. Non-interactive SSH from the development
  harness succeeds on Arch Linux x86_64, kernel `6.18.67-1-lts`. Installed
  `python`, `python-pyserial`, `ffmpeg`, `v4l-utils`, `mtools`, `git`, `make`,
  `gcc`, `libusb`, `pkgconf`, `usbutils` and `python-pyusb` via `sudo pacman`.
  Built `~/usbboot/rpiboot` (upstream commit `7def881b`) and symlinked it to
  `/usr/local/bin/rpiboot`. Added `/etc/udev/rules.d/99-msx-lab.rules` for the
  boot ROM, USB mass storage and CP2102, and added the user to `video`.
- Relay control moved to the command-controlled
  `tools/hwlab/relay/control_relay.ino` (active-low, both relays forced OFF at
  boot). The user corrected the physical mapping on 2026-12-15: **A2 = board
  power, A5 = SLAVE USB**. `SLAVE`/`POWER` and `A2`/`A5` aliases now match.
  A `PINS` command reads the actual pin levels directly and verified
  `A2=HIGH A5=HIGH` when off, `SLAVE ON` changes only A5 to LOW, and the
  regular-boot state is `A2=LOW A5=HIGH`.
- Fixed two lab-tool bugs: `hwlab serial --until` now preserves multi-word
  regexes, and `hwlab control` now defaults to the CP2102 UART rather than
  `/dev/ttyACM0` (the Arduino). `tools/hwlab/hwlab` help text and docs were
  updated with the corrected relay mapping and provisioning sequence.
- Initial `rpiboot` attempts through the managed USB hub saw `BCM2710 Boot`
  but failed the first bootcode bulk write (`Failed to read correct length,
  returned 0`; 512-byte and slow/chunked variants also failed). The user
  removed the managed hub and connected the board directly to the lattepanda:
  `rpiboot` then completed `Sending bootcode.bin`, `Second stage boot server
  done`, and exposed `/dev/sda` with `MSXBOOT`/`MSXDATA`. This is host USB
  topology evidence, not an emulator result. The 512-byte experimental
  `LIBUSB_MAX_TRANSFER` patch was reverted to the upstream 16 KiB value.
- Explicit `hwlab provision` wrote the current image, config, cmdline, dev
  `msx.ini` and all four VDP test ROMs. `src/app/msx.img` is 593,896 bytes,
  SHA-256 `5b2226aae8b58f6871639bb8901d8b3a3f859d71841cae9730d6e912810ee938`,
  matching commit `4d84150`. `ROM VDP_BLOCKS.ROM`, `ROM VDP_SPLIT_BLOCKS.ROM`
  and `ROM VDP_LEGACY.ROM` all returned `+OK loading ROM` and reset to
  `cart=ROM FROM FILE`; the split ROM reached `R0=00 R1=60 R2=06 R3=80 R4=00
  R9=80 R19=64 R23=00` with a live framebuffer (`machine=1`, increasing frame
  counter).
- Runtime control over the directly connected CP2102 works:
  `+PONG blueberrymsx`, `STATUS` advances frames, `VDP` reports the expected
  test state and `VIDEO` reports `ready=1`, `fb=800x480`, non-zero framebuffer
  hashes. The release 720p config (`hdmi_group=1`, `hdmi_mode=4`) produced a
  blinking picture on a directly attached monitor and a flat black HD31
  capture; `config_hdmi_boost=7` did not change it. This is **not** a proven
  VDP regression: deploying the known-good
  `test-images/2026-11-15-capture-path-fix/msx-pi3.img` (SHA-256
  `788c2bc643403e068318e4dc9c453915420f3d7a7ab2a0d5aaf3518bf98d96d5`)
  also blinked at 720p. The 720p mode is therefore a lab/display-path issue
  and remains open.
- With the same current image, a 640x480 config (`hdmi_group=1`,
  `hdmi_mode=1`) is stable and HD31 captures it. The split bundle
  `test-images/hwlab-runs/20261215T115848Z-hw-vdp-split-blocks-vga/` (see
  `MANIFEST.txt` and `split-report.txt`) has VDP `R0=00 R1=60 R2=06 R3=80
  R4=00 R9=80 R19=64 R23=00`, `VIDEO ready=1`, green captured rows
  101-345 and red rows 347-617 at 1280x720. Mapping the active 212-line area
  gives a split at source line 100.94 (the earlier hardware-verified capture
  measures 100.56), so this is a **hardware PASS for green source rows 0-99
  and red rows 100-191** on the current image. It is not a claim that 720p is
  stable or that interlace/512-dot/command/sprite/RTC/mapper tranches are
  hardware-complete. A second directly attached display subsequently showed
  the picture correctly, so the 720p problem is specific to the first
  display/HD31 path, not a general emulator failure.
- Added `make_vdp_advanced_test_rom.py` and host-test
  `vdp_advanced_test_rom_test.c` for 512-dot, interlace and command cases.
  `sh host-test/run_vdp_advanced_test_rom_test.sh` and its ASan/UBSan variant
  pass, as does the existing `run_vdp_test_rom_test.sh`.
- 512-dot hardware PASS: `test-images/hwlab-runs/20261215T232010Z-hw-vdp-512-final/`
  (`MANIFEST.txt`, `report.txt`) shows SCREEN 6 `R0=08 R1=40 R9=80` and the
  completion marker `PEEK C100=A5`; the HD31 capture contains all eight
  64-dot bands in K/G/R/W/K/G/R/W/K order with 142-144 px non-black band
  widths, not a folded 256-dot image.
- Interlace hardware PASS: `test-images/hwlab-runs/20261215T231911Z-hw-vdp-interlace-1/`
  has `R9=8C`, `PEEK C100=01` (even seen), `PEEK C101=01` (odd seen),
  `PEEK C103=93` (147 EO transitions), and four consecutive captures with
  green/green/red/green content, proving the even/odd page alternates.
- Command-engine hardware PASS: `test-images/hwlab-runs/20261215T232035Z-hw-vdp-command-final/`
  (`MANIFEST.txt`, `report.txt`) shows the HMMM destination rectangle at
  captured rows 236-279, matching the source rows 155-198 in X/size; the
  completion marker is `PEEK C100=A5`.
- Rebuilt the Pi 3 app after the timed-command tranche:
  `make -C src/app RASPPI=3` PASS, `msx.img` 598,376 bytes, SHA-256
  `84979ce9232f62255f225f9184b646d68903a166a7cd631c11e7776d3c74290f`,
  `_end=0x001b15a0 <= 0x208000`. Provisioned that image and reran the
  hardware cases: HMMM marker `PEEK C100=A5` with the same source/destination
  rectangles (capture `20261216T011411Z-hw-vdp-command-final-timed`), 512-dot
  bands (`20261216T011451Z-hw-vdp-512-final-timed`), and interlace
  `C100=C101=01`, `C103=62`. The timed HMMM path is hardware-verified.
- These are hardware passes for the specific 512-dot, interlace and HMMM
  cases, not blanket V9938/MSX2 completion. Sprite mode 2, other timed
  opcodes, disk/RTC and the remaining completion gates still need their own
  evidence. Current tree is `4d84150` plus uncommitted timed-command,
  lab tooling/docs/test-ROM changes; the Pi 3 build above is the current
  artifact, not a release.

### 2026-12-09

- RP5C01 RTC: new `src/core/msx_rtc.c`/`msx_rtc.h` implements B4 register
  select / B5 data with four 13-register blocks (time, alarm, two 4-bit
  RAM blocks), mode/test/reset registers 13-15 and the openMSX masks.
  `MSX_Machine` now carries `MSX_RTC *rtc` and a host-provided
  `rtc_now` (Unix seconds, UTC); `slot_read_io`/`slot_write_io` route
  B4/B5 and `io_is_internal` keeps them off the cartridge bus. The app
  feeds `CTimer::GetTime()` each frame. Reset loads the supplied time,
  sets mode 0x08 and clears the register latch; RAM blocks survive reset
  (no battery-file persistence yet). Time arithmetic is libc-free (civil
  date conversion), avoiding Circle/newlib `time_t` conflicts. New
  `host-test/msx2_rtc_test.c` (`run_msx2_rtc_test.sh`) covers port
  read-back, masks, RAM blocks, mode/test/reset reads, timer advance and
  freeze, and reset policy. `bash host-test/run_v9938_test.sh` (normal +
  ASan/UBSan), `run_vdp_test_rom_test.sh` (normal + ASan/UBSan),
  `run_msx2_mapper_test.sh`, `run_msx1_boot_test.sh`,
  `run_msx2_boot_test.sh`, Coleco, framebuffer blit, Circle FAT path and
  frame pacer tests pass. Pi 3 `make -C src/app RASPPI=3` passes
  (`msx.img` 593,896 bytes, `_end=0x001b0420 <= 0x208000`). Hardware
  verification pending.

- MSX2 memory mapper and whole-machine regressions: `MSX_SubSlot` can now
  be backed by a memory-mapper RAM device (`msx_memory_mapper_install`,
  multiple of 16 KiB, 16 KiB-4 MiB). `slot_read_mem`/`slot_write_mem` map
  the selected segment per 16 KiB region, and ports 0xFC-0xFF read/write
  all mapper devices (read-back high bits follow the segment count, openMSX
  `MSXMemoryMapperBase::peekIO`). `msx_create_profile(MSX_MACHINE_MSX2)`
  installs a 128 KiB (8 segment) mapper in subslot 3-3; `msx_set_slot`
  releases mapper backing when a subslot is reused. New
  `host-test/msx2_mapper_test.c` (`run_msx2_mapper_test.sh`) covers
  register read-back (0xF8 | segment), all eight segments, shared and
  independent pages, and slot reuse. `host-test/msx2_boot_test.c` now
  verifies C-BIOS CHKRAM leaves the mapper pages at 3,2,1,0 (read back
  FB/FA/F9/F8). Regressions: `mapper_policy_test`, `megarom_bus_test`,
  `hid_keydiff_test`, `psg_test` (including joystick), MSX1/MSX2 boot and
  Coleco pass. `bash host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), framebuffer blit,
  Circle FAT path and frame pacer tests pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 590,888 bytes,
  `_end=0x001af860 <= 0x208000`). Hardware verification pending.

- Beam-time sprite status: `v9938_set_frame_time` now evaluates sprite
  overflow/collision for each active line as the beam crosses it, using the
  per-raster line state. Sprite mode 2 calls `render_sprites2_line` with a
  null draw buffer (status only); legacy modes use the new
  `tms9918_sprite_status_line` on a TMS9918 adapter. `spriteStatusEvaluated`
  then makes `v9938_render` skip all S#0/S#3-6 writes, so a capture or a
  repeated render cannot mutate machine state; direct render-only callers
  (no `v9938_frame_start`/beam advance) keep the previous behavior.
  `render_sprites` in `tms9918.c` now tolerates a null output buffer.
  New regression in `host-test/v9938_conformance_test.c`:
  `test_beam_time_sprite_status` (collision set by beam advance, S#0 clears
  it, render leaves it clear). `bash host-test/run_v9938_test.sh` (normal +
  ASan/UBSan), `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2
  boot, Coleco, framebuffer blit, Circle FAT path and frame pacer tests
  pass. Pi 3 `make -C src/app RASPPI=3` passes (`msx.img` 589,736 bytes,
  `_end=0x001af3e0 <= 0x208000`). Hardware verification pending.

- Status-register semantics: `v9938_gen_sync_irq` now latches S#0 F
  regardless of IE0, and writes to R#0/R#1 recompute the shared INT line
  from F/IE0 and the line latch/IE1 (openMSX `updateIRQ`). The R#19 line
  interrupt now honours openMSX `scheduleHScan`'s line-counter reset rule:
  matches that wrap into the next frame beyond `8 + verticalAdjust` are
  marked never-occurring; the latch re-arms each frame after S#1
  acknowledgement. S#2 VR (bit 6), HR (bit 5) and EO (bit 1) are maintained
  at their documented beam/frame boundaries, CE tracks execution, and TR
  follows transfer readiness (CL writes clear it only while idle; an S#7
  read clears it). S#4/S#6 return high-bit masks (0xFE/0xFC), reading S#5
  clears all four collision coordinate bytes, and S#9 reads reset BD.
  S#0/S#1 acknowledge only their own source, so unrelated status reads
  leave INT asserted. Register masks now follow the data book/blueMSX:
  R#24-31 are reserved, R#17 bit 6 and R#45 bit 7 are zero, and command
  registers use their documented widths; power-on presets are R#21=0x3B
  and R#22=0x05 only (the data book's colour-burst values), with other
  control registers zero. Control-word, palette and CL latch cancellation
  is covered. New regressions in `host-test/v9938_test.c`:
  `test_v9938_interrupt_latches`, `test_v9938_line_interrupt_reschedule`,
  `test_v9938_register_masks_reset_latches`; and in
  `host-test/v9938_conformance_test.c`:
  `test_status_collision_and_irq_persistence`. `bash
  host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2 boot, Coleco,
  framebuffer blit, Circle FAT path and frame pacer tests pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 589,352 bytes,
  `_end=0x001af260 <= 0x208000`). Hardware verification pending.

- Command completion/CL/abort: `src/chips/vdp/v9938.c` now updates the
  CPU-visible command registers as commands advance (blueMSX
  `vdpCmd->SY/DY/NY`, openMSX `VDPCmdEngine`): LMMV/HMMV/LMMC/HMMC update
  DY/NY, LMMM/HMMM/YMMM update SY/DY/NY, LMCM updates SY/NY, and LINE
  updates DY only; NX and SX/DX keep their programmed values. Updates are
  masked to 10 bits and use the clipped row count (NY = initial NY - rows).
  POINT now sets both S#7 and CL (R#44) (blueMSX `vdpCmdSetCommand`, openMSX
  `executePoint`), and reading S#7 clears TR. R#46 readback returns LO plus
  CM while a transfer is active and LO after completion/abort (blueMSX
  `vdpCmdPeek`); CMD=0 aborts the active command and clears CE/CM. The
  existing LMMM test now reprograms SY/DY/NY between commands because the
  reference updates them. New regressions in `host-test/vdp_command_test.c`:
  `test_point_cl_and_s7`, `test_completion_registers`,
  `test_transfer_completion_registers`, `test_command_readback_and_abort`.
  `bash host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2 boot, Coleco,
  framebuffer blit, Circle FAT path and frame pacer tests pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 588,968 bytes,
  `_end=0x001af0e0 <= 0x208000`). Hardware verification pending.

- Command engine coverage: new `host-test/vdp_command_test.c` (added to
  `run_v9938_test.sh`) exercises PSET/POINT in SCREEN 5-8, LMMV with all 16
  logical operations (including transparent colour zero and dummy ops),
  LMMM forward/overlap copies with DIX/DIY, HMMV/HMMM/YMMM in all four
  bitmap modes, LMMC/HMMC CPU transfers, and LMCM DIY clipping. It also
  covers zero NX/NY (full line/1024 rows), NX < pixels-per-byte (full line),
  DIX/DIY edge clipping and out-of-range DX/SX (one element). Two extent
  bugs were fixed in `src/chips/vdp/v9938.c`: `command_byte_width` now
  divides NX by pixels-per-byte and treats a zero result as a full line
  (blueMSX `kNX/PPB`, openMSX `clipNX_1_byte`), and returns one byte for
  out-of-range DX/SX instead of unsigned underflow; LMCM now uses
  `command_pixel_height` so DIY clips the source extent. `bash
  host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2 boot, Coleco,
  framebuffer blit, Circle FAT path and frame pacer tests pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 587,880 bytes,
  `_end=0x001aeca0 <= 0x208000`). Hardware verification pending.

- NTSC/PAL timing and beam status: added `V9938_PAL_LINES` 313 and
  `V9938_MAX_FRAME_LINES`, `V9938.palTiming` latched at frame start from
  R#9 bit 1 (openMSX `VDP::frameStart`), `v9938_frame_lines()` and
  `v9938_pal_timing()`. `display_line_zero` uses the 36-line PAL top border
  (NTSC 9), and `v9938_set_frame_time` uses the active line count for beam
  mapping, the R#19 line interrupt, and S#2 VR (bit 6, set outside the
  active display plus the one-line pre-display window openMSX uses). The
  `lineState` array is 313 lines; kernel raster diagnostics use the active
  count and `vdp_capture_replay` accepts 313-line captures (infers PAL).
  App pacing: `MSX_FRAME_TICKS_PAL` 429545, `msx_frame_ticks()` (R#9 bit 1
  -> 50 Hz), `msx_task.cpp` uses it for `msx_step_frame` and
  `frame_pacer_finish_hz(&Pacer, nNow, nFrameHz)`; `frame_pacer_finish`
  remains a 60 Hz wrapper for the existing host test. Audio stays
  wall-clock based, so it follows the 50/60 Hz frame rate automatically.
  New regressions in `host-test/vdp_raster_split_test.c`:
  `test_pal_frame_timing_and_vr` (PAL line count/origin, frame-time mapping,
  VR in VBlank/active/top border, PAL R#19 interrupt, fixed-at-frame-start
  latch, NTSC restore). `bash host-test/run_v9938_test.sh` (normal +
  ASan/UBSan), `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2
  boot, Coleco, framebuffer blit, Circle FAT path, and
  `host-test/frame_pacer_test.c` pass. Pi 3 `make -C src/app RASPPI=3`
  passes (`msx.img` 587,816 bytes, `_end=0x001aec60 <= 0x208000`). Hardware
  verification pending.

- R#9 interlace/even-odd: `v9938_frame_start()` now toggles S#2 bit 1 (EO)
  on every frame boundary (openMSX `VDP::frameStart`, blueMSX
  `vdpStatus[2] ^= 0x02`), preserving all other S#2 bits. Bitmap scanout in
  `display_pixel_get` applies R#9 bit 2: even field (EO=0) clears the page
  bit, odd field keeps R#2 bit 5; R#25 bit 0 still forces page 0. This
  matches blueMSX `vdpIsOddPage` and openMSX `getEvenOddMask` for the
  active-area renderer. New API `v9938_interlaced()` (R#9 bit 3) and
  `v9938_field_odd()` (S#2 bit 1) expose field state for host presentation;
  the renderer still emits the current field's 192/212 rows, and the
  half-line offset/deinterlacing is outside the VDP. New regressions in
  `host-test/vdp_raster_split_test.c`: `test_interlace_field_toggle` and
  `test_even_odd_page_selection` (R#2 page selection, even/odd alternation,
  interlace bit independence, R#25 override, R#2 page 0). `bash
  host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2 boot, Coleco,
  framebuffer blit and Circle FAT path suites pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 587,112 bytes,
  `_end=0x001ae9a0 <= 0x208000`). Hardware verification pending.

- Legacy vertical scroll and table masks: the TMS9918 adapter now applies
  R#23 to GRAPHIC1/2 and MULTICOLOR with an 8-bit line counter
  (`(y + R#23) & 0xFF`) for both the name row and the pattern/colour row,
  and GRAPHIC3 (`render_graphic3_line`) does the same. Name-table indices
  are masked to the 10-bit window, R#25 bit 0 clears name-table bit 15, and
  GRAPHIC2/3 pattern/colour addresses use the blueMSX R#3/R#4 8 KiB masks
  (low bits mask the quarter). `render_legacy_line` now copies R#23 (and
  R#18) into the adapter; previously the adapter always saw scroll 0.
  R#18's high nibble vertical set-adjust was already implemented and is now
  covered by a line-interrupt timing regression (`(R#18 >> 4) ^ 7` matches
  openMSX `getVerticalAdjust()`). New host tests in
  `host-test/vdp_raster_split_test.c`:
  `test_legacy_vertical_scroll` (bands, 8-bit wrap, mid-frame split),
  `test_graphic2_vertical_scroll_and_masks` (quarter selection, R#3/R#4
  masks, R#25 name base), `test_multicolor_vertical_scroll`,
  `test_graphic3_vertical_scroll`, and `test_r18_vertical_set_adjust`.
  `bash host-test/run_v9938_test.sh` (normal + ASan/UBSan),
  `run_vdp_test_rom_test.sh` (normal + ASan/UBSan), MSX1/MSX2 boot, Coleco,
  framebuffer blit and Circle FAT path suites pass. Pi 3
  `make -C src/app RASPPI=3` passes (`msx.img` 587,176 bytes,
  `_end=0x001ae9e0 <= 0x208000`). Hardware verification of the scroll
  changes is pending.

- Legacy 212-line scanout: `v9938_render()` previously capped legacy
  SCREEN 1-3 output at 192 rows even when R#9 bit 7 selected 212 lines, and
  `tms9918_render_line` had a hardcoded `y >= 192` early return plus a
  `y1 > 192` cap. The renderer now passes the actual 192/212 height through
  the TMS9918 adapter, and the legacy tile renderers use the caller's
  `y0/y1` range instead of a hardcoded 24-row name-table limit, so 212-line
  legacy modes scan all 27 character rows. The split test ROMs now fill the
  full 27-row name table so rows 192-211 are deterministic (red/black block
  continuation) rather than leftover VRAM. Host regressions:
  `host-test/vdp_raster_split_test.c` `test_legacy_212_line_mode` verifies
  `v9938_render` returns 212 and rows 192-211 contain rendered content;
  `host-test/run_vdp_test_rom_test.sh` passes all four generated ROMs with the
  updated 27-row name table, including ASan/UBSan; `run_v9938_test.sh`
  (normal + ASan/UBSan), MSX1/MSX2 600-frame boot, Coleco and framebuffer
  blit suites pass. Pi 3 `make -C src/app RASPPI=3` passes (`msx.img`
  587,560 bytes, `_end=0x001aeb60 <= 0x208000`). Hardware verification on
  the Waveshare CM3+ (image
  `2307ecba0f3c63f29eb9ccb128ff865f5a9d5559ec306f4d07d16ec75e93bc76`) with
  CP2102 UART and the HD31:
  - `VDP_SPLIT_BLOCKS.ROM` (SHA-256
    `8b55dd07f5e5a250d8df319a91b2842f5ede189f57097b36f1a99bfba67dffa3`)
    stayed at PC `4045` with `R0=00 R1=60 R9=80 R19=64` and
    `VIDEO different=27136 hash=6F132DC5 fbd=192000 fbh=DF0543C5`. Capture
    `test-images/hwlab-runs/20261209T112934Z-hw-vdp-split-blocks-212/` (PNG
    SHA-256 `e4ce9f6a1e996bf7d62d4e471709c1717152ee70f51d196186d0a0c601435198`)
    shows green/black blocks through source row 99 and red/black blocks
    through source row 211: green HDMI rows 48-342, red rows 344-671, black
    border below. The previous build's red region ended at HDMI row 613, so
    the 20 extra source rows are visibly present. `VDP_BLOCKS.ROM` is
    unchanged (`VIDEO different=24576 hash=593F9DC5`, PNG SHA-256
    `92af420d...`). The detailed `VDP_SPLIT.ROM` and `VDP_LEGACY.ROM` still
    capture as solid dark frames because the HD31 aliases the one-pixel
    stripes; their framebuffers report `different=47488 hash=28CD21C5` and
    `different=43008 hash=0C635DC5`, and the host test verifies their pixels.
  - `VDP_SPLIT.ROM` (SHA-256
    `60bfc3915c2cef7a09662c74b3b0372d349ef8be0cdc872c23cd3bd9d8400c89`)
    stayed at PC `4025`; `VDP_LEGACY.ROM` stayed at PC `4013`.
- Legacy tile and split-raster tranche: `V9938_LineState` now carries the
  display/mode registers and a per-line palette snapshot. `v9938_render()`
  dispatches each row through the mode in force on that row: native
  SCREEN 4-8, TEXT1/TEXT2, or the TMS9918-compatible SCREEN 1-3 tile engine
  with the V9938 programmable palette. `v9938_display_width()` uses the widest
  mode present in the frame, and 256-dot lines inside a 512-dot frame keep
  their native dots with backdrop fill (no stretching).
- VBlank handling keeps the hardware frame alignment: frame time zero is the
  end of active display, so VBlank writes populate the active-line state that
  is about to be scanned in the same CPU frame. Mid-frame writes still replace
  only their suffix. `v9938_render()` marks the line history consumed, so
  direct write/render callers fall back to a single current-register snapshot
  until the next `v9938_frame_start()`. The Aleste and sprite-blanking
  regressions model the frame boundary explicitly, and the test ROM clears a
  stale VBlank flag before polling for the next one.
- New host regressions in `host-test/vdp_raster_split_test.c`:
  `test_legacy_raster_register_split` (SCREEN 1 name-table split),
  `test_midframe_mode_split` (SCREEN 1 -> SCREEN 5 at active row 32), and
  `test_midframe_palette_split` (palette entry 1 changes at active row 32).
  `bash host-test/run_v9938_test.sh` passes all V9938 and raster tests;
  MSX1/MSX2 600-frame boot, Coleco profile and framebuffer blit suites pass.
  Pi 3 `make -C src/app RASPPI=3` passes (`msx.img` 586,408 bytes,
  `_end=0x001ae6e0 <= 0x208000`, SHA-256
  `e5d2aeb70a1764e3ba6af041981047d9de8b9603aebb4cd0619c7927bbab95dd`).
- UART/HDMI development loop hardware-verified on the Waveshare CM3+:
  `msxbus=off`, `log=uart`, CP2102 carries logs and the line protocol. `PING`,
  `STATUS`, `KEY`, `HOLD`, `RELEASE`, `TYPE`, `ROM`, `UI`, `SHOT`, `PAUSE`,
  `RESUME` respond; `PAUSE/RESUME` and `UI F11`/ESC were checked through
  `STATUS` (`paused=`/`menu=`). A normal SLAVE cable forces `BCM2710 Boot`
  because VBUS feeds `nBOOT0EN`, so it is a provisioning-only path
  (`hwlab provision`), not a runtime control path.
- Test cartridges are generated by `tools/hwlab/test-rom/make_vdp_test_rom.py`.
  The generator emits both detailed and HD31-safe 8x8 block variants for the
  legacy and split tests. `host-test/run_vdp_test_rom_test.sh` regenerates all
  four images and boots each through C-BIOS for 300 MSX2 frames; it checks the
  cartridge PC range, native 192/212-line height, exact block placement, and
  green rows 0-99 / red rows 100-191 for the split. The split registers are
  `R0=00 R1=60 R2=06 R3=80 R4=00 R9=80 R19=64 R23=00`. The test also passes
  under AddressSanitizer/UBSan. These host checks are backed by the following
  hardware evidence.
- Hardware raster-split verification on the Waveshare CM3+ (image
  `c7f756c93091ae875417149bcbd562f244ad4f83aa0c788811ee54926e20ffe5`,
  587,688 bytes) with CP2102 UART control and the HD31:
  - `VDP_BLOCKS.ROM`: PC stayed at `4013`; `VIDEO` reported
    `different=24576 hash=593F9DC5 fbd=192000 fbh=FCE42DC5 blit=1`.
    Capture `test-images/hwlab-runs/20261209T104021Z-hw-vdp-blocks-final/`
    shows the black/green block grid (PNG SHA-256
    `92af420d414a0c868a13e4d7ea81558e99c0c364b61b59ce452650c5750071bb`).
  - `VDP_SPLIT_BLOCKS.ROM`: PC stayed at `4043`; VDP state was
    `R0=00 R1=60 R2=06 R3=80 R4=00 R7=00 R8=08 R9=80 R19=64 R23=00`, and
    `VIDEO` reported `different=24576 hash=75BF2DC5 fbd=174000 fbh=9A4A13C5
    blit=1`. Capture
    `test-images/hwlab-runs/20261209T104047Z-hw-vdp-split-blocks-final/`
    (PNG SHA-256
    `43d58beacbc587d46585660821fec600f9b09bd16d9f152d6257fee34c0b2934`)
    shows black/green blocks above the split, black/red below it, then the
    black 212-line border. In the active HDMI region, source row 100 maps to
    the y=342/343 transition and source row 192 maps to the y=613/614 border
    transition, matching the R#19=100 split.
  - The HD31 drops white/colour checkerboards to a solid dark frame, so the
    generated block variants deliberately use black/colour tiles. Solid
    red/green/blue/white/black and solid green-top/red-bottom controls all
    captured correctly. This is evidence for the raster/legacy path only; it
    does not close the broader command-engine, interlace, RTC, disk, or
    multi-title MSX2 gates.

### 2026-11-16

- Native V9938 display-off/colour-zero follow-up: blueMSX `Common.h`
  `RefreshLine5/6/8` fills blanked lines with the backdrop; `VDP.c`
  `updateOutputMode` substitutes R#7 for palette zero when R#8 bit 5 is clear
  except direct-colour SCREEN 8. openMSX `SDLRasterizer::precalcColorIndex0`
  agrees and handles SCREEN 6 even/odd R#7 components separately. Native
  renderers now use per-line R#1 and R#8; SCREEN 5-8 and sprite-2 synthetic
  tests exercise blank/active and TP changes. `bash host-test/run_v9938_test.sh`
  passed normally and under `V9938_TEST_CFLAGS='-fsanitize=address,undefined
  -fno-omit-frame-pointer -g'`; MSX1/MSX2 600-frame boot and Coleco profile
  regressions passed. Pi 3 `make RASPPI=3
  CIRCLEHOME=/tmp/msxbuild/circle-sprite-raster-build` passed (`msx.img`
  562,072 bytes, `_end=0x001a87a0 <= 0x208000`). Paired hardware-test images are in
  `test-images/2026-11-16-v9938-blanking-color-zero/` with complete `msx.ini`,
  checksum manifests, and Pi 3/Pi 4 clean target-isolated Circle/add-on/app
  builds; no hardware verification yet. The previous raster fixture
  inadvertently used R#1=`22` (display **off**) while asserting visible
  pixels; its display-on baseline is now R#1=`62`. Host verification and
  Circle build results for this follow-up are recorded with the change.
- After the native TEXT1 test bundle `test-images/2026-11-16-v9938-native-text1/`,
  the user copied 18 physical ALT+F10 triplets into `capture/` (Nov 16 05:48):
  17 TEXT1 frames `F000037F` through `F0000E22` are `256x192` with R#0=`00`,
  R#1=`F0`, R#2=`00`, R#4=`01`, R#9=`00`, R#23=`00`; the lone SCREEN 5 frame
  `F00005E8` is `256x212` and retains the raster R#8=`0A` HUD / `08`
  playfield split at line 42. All 18 PPMs are byte-identical to their VDS/CMD
  replays. An independent reference-style 40-column/6-dot TEXT1 pixel decode
  from the captured VRAM/registers/palette matches **all 49,152 pixels** in
  each of the 17 text PPMs; all 3,072 border pixels per frame (8 columns on
  each side) match R#7's background, and the last glyph column contains
  foreground pixels. Sixteen text frames with distinct foreground/background
  have the same glyph mask while R#7's foreground changes; the one R#7=`11`
  frame intentionally has indistinguishable foreground/background colours.
  These prove captured TEXT1 geometry and RGB packing on the tested board,
  **not** the physical HDMI presentation, unreported board model, TEXT1 in
  212-line mode, TEXT2, or full MSX2 conformance. No boot.log was included.
- V9938-native TEXT1: `host-test/v9938_conformance_test.c` covers the first
  and last of 40 columns, 8-dot borders, R#2 name-table page masks, R#23 text
  scrolling, 192/212-row last-line and buffer guards, no sprites, and no
  TEXT2 blink bleed-through. `bash host-test/run_v9938_test.sh` passes both
  normally and with ASan/UBSan; MSX1/MSX2 boot, Coleco, Circle FAT and blit
  tests pass. Clean Pi 3 app build with the isolated Circle checkout passes
  (`msx.img` 560,856 bytes, `_end=0x001a82e0 <= 0x208000`). Hardware TEXT1
  display and Pi 4 build have **not** been verified.
- The 512-dot source buffer is always 512 pixels per row, including 256-dot
  SCREEN 5 and legacy modes. The first kernel-memory-fixed hardware image
  boots, but the user reported large gaps between scanlines; physical
  `capture/F00002A1.PPM` (256x212) had **all 106 even rows** identical to
  rows 0-105 of a replay of its `.VDS`/`.CMD`, while odd rows read the unused
  right half of the 512-dot buffer. This proves a presentation/capture stride
  error, not missing VRAM data. The blit, ALT+F10 and periodic PPM now use the
  512-pixel source stride independently of visible width, with a 256-in-512
  host regression. The user subsequently confirmed the corrected image boots,
  has the expected resolution, and shows the HUD on hardware; graphic assets
  still appear in the HUD. Pi 3/Pi 4 validation was not reported separately.
- Per-line sprite register state regression: `bash host-test/run_v9938_test.sh`
  and ASan/UBSan variant PASS; the MSX1/MSX2 boot, Coleco and Circle FAT
  suites PASS. `make -C src/app RASPPI=3` PASS (560,152-byte `msx.img`,
  `_end=0x001a8020`, below `0x208000`); at this point Pi 4 and the new
  sprite-register scanout were not hardware verified. Old-format `F000104B`
  capture replays byte-for-byte with fallback final sprite values; a synthetic
  extended-format `.CMD` replay matches it too, but the old capture cannot
  reveal past R#5/R#6.
- Sprite-raster-latch test bundle `test-images/2026-11-16-v9938-sprite-raster-latch/`
  was clean-built for both Pi 3 and Pi 4 (MD5/SHA-256 manifests verified).
  The user reports no visible unexpected Aleste HUD artefacts on the new image;
  the exact board(s) tested were not specified. The three new physical capture
  triples `capture/F00002D8`, `F0000342`, `F0000AD4` are SCREEN 5 at 256x212.
  Their `.CMD` files show R#8=`0A` (sprites disabled) on the HUD, changing to
  `08` (sprites enabled) at raster 42 (active row 10), along with the R#2/R#23
  page/scroll split. Replaying each `.VDS`/`.CMD` reproduces its PPM exactly.
  Replaying with the old final-sprite-register-only behavior adds 38 pixels in
  HUD rows 0-9 of `F0000342`, none in the other two sampled frames; this
  demonstrates a real visible difference, not that all prior artefacts were
  caused solely by R#8. Final VRAM snapshots cannot recover overwritten
  mid-frame data. This is a positive hardware observation for this gameplay
  case, **not** blanket V9938 or dual-board certification.
- User hardware report: the top-crop workaround restores the Aleste HUD, but
  still crops the bottom and renders the numbered weapon objects incorrectly.
  It is not the native-height/sprite-conformance implementation described here.
- Expanded V9938 suite, raster tests and framebuffer scaling test: PASS.
- Display/sprite conformance executable built and run with
  `-fsanitize=address,undefined -fno-omit-frame-pointer`: PASS.
- MSX1/MSX2 600-frame boot, Coleco and FAT16/FAT32 path suites: PASS.
- `make -C src/app RASPPI=3`: PASS (556376-byte app image); existing
  `ARM_ALLOW_MULTI_CORE` redefinition warnings remain. No new Pi4 build or
  hardware verification claimed for this tranche.
- 2026-11-16 TEXT2 tranche: expanded V9938 suite (TEXT2 columns/borders,
  blink phase, R#23 scroll, no sprites), ASan/UBSan, MSX1/MSX2 boot, Coleco,
  VDP probe and framebuffer scaling: PASS. `make -C src/app RASPPI=3`: PASS
  (558552-byte app image). Not hardware-verified.
- `tools/vdp_capture_report.py` now reads all 128 KiB and accepts the actual
  numbered command-history records. It reports 1024 retained commands for
  `F00007FC`, rather than silently omitting them.
- `tools/mcp_openmsx.py vram` now exports a single atomic snapshot in bounded
  chunks, checks MCP truncation and validates 131072 bytes. Its old single
  large request returned only 49152 bytes. The earlier "44 differences over
  the full HUD page" statement was invalid: only 16384 HUD bytes were compared.
- `host-test/vdp_capture_replay.c` replays `.VDS` plus recorded `.CMD` raster
  states without executing game code. Replaying physical `F00007FC` generated
  a 256x212 PPM with all bottom rows and revised layered pickup sprites. This
  is scanout replay evidence, not proof of temporal alignment with openMSX or
  a hardware pass. The helper is game-independent:

```sh
gcc -O1 -Wall -Wextra -Iinclude -Isrc/chips/vdp -Isrc/app \
    host-test/vdp_capture_replay.c src/chips/vdp/v9938.c \
    src/chips/vdp/tms9918.c host-test/trace_stub.c \
    -o host-test/vdp_capture_replay
./host-test/vdp_capture_replay CAPTURE.VDS CAPTURE.CMD OUTPUT.PPM
```

- C-BIOS 0.37 upgrade and initial WD2793/media tranche (2026-12-28):
  payload built from C-BIOS `dce609c` with pasmo `caa08a4`; split
  `cbios_sub_msx2.rom` / `cbios_sub_msx2+.rom` loading, clean-room BASIC and
  `cbios_disk.rom` in MSX2 slot 3-1. `src/core/msx_disk.c` implements the
  National memory-mapped register window, Type-I restore/seek/step, Type-II
  polled 512-byte sector reads/writes, read-address IDs, write-protect,
  not-ready and RNF. Drive A uses `disk.drivea`; `disk.write=off` protects the
  image; dirty writeback is serialized through a core-0 handoff. Empty drives
  report not-ready and return to Disk BASIC. Writable images use 8.3 leaf
  names; long names mount read-only because Circle's FAT writer would rename
  them. Host checks:
  `run_cbios_basic_boot_test.sh` (MSX1/MSX2/MSX2+ ROM-set BASIC prompts),
  `run_disk_fdc_test.sh`, `run_cbios_disk_boot_test.sh` (generated boot disk
  and no-media fallback) and the full documented suite pass; the disk tests
  also pass under ASan/UBSan. An external local `MSX-DOS.dsk` reaches the
  `MSX-DOS version 1.05` / `A>` prompt in the host integration probe.
  Images in `test-images/2026-12-28-cbios-0.37/`: Pi 3 611,368 B
  (`_end=0x001b4870`), Pi 4 xHCI 659,624 B (`_end=0x001c0578`), CM4S DWC2
  641,568 B (`_end=0x001bbef8`). CM4S hardware verification on 2026-12-28:
  no-media BASIC reached `C-BIOS BASIC version 2.0` / `Disk BASIC version
  1.0` / `Ok`; `ROM SPMANBOW.ROM` ran cartridge code at `pc=47F7`;
  `DISK.DSK` booted at `C029` with `DISK-BOOT-OK` at C200; `WRTEST.DSK`
  reached `C065`/`C210=57`, and readback showed the exact `00..FF` x2
  pattern at offset 512 with the 8.3 name preserved. A 9-character leaf
  (`LONGDISK1.DSK`) logged the read-only warning and did not write the
  marker. The MSX2 overlay also gained **DISK FROM FILE**: F11 -> disk row
  opens a DSK-only browser (`LOAD DSK FROM SD`), and selecting
  `DISKS/WRTEST.DSK` booted it (`cart=DISK FROM FILE`, `pc=C065`,
  `C210=57`). MSX1 also loads `cbios_disk.rom` in slot 3-1 with expanded
  slot 3; the MSX1 profile booted `DISKS/WRTEST.DSK` at `pc=C065` with
  `C210=57` and opened the DSK browser from the overlay. A subsequent
  `DISK DISKS/DISK.DSK` booted the new image while
  readback proved the old WRTEST image was written to its own active path,
  not over the new selection. Evidence:
  `test-images/2026-12-28-cbios-0.37/hardware/`. Track
  formatting, exact rotational timing, two-drive media handling and the
  MSX2+ music/disk split remain open.

- Non-resetting disk insertion (2026-12-28): selecting a `.dsk` from
  **DISK FROM FILE**, or issuing UART `DISK <path>`, now flushes the old image
  and attaches the new one through a core-0 handoff while core 1 pauses. It no
  longer calls `RequestReset()`, so a running multi-disk game keeps its CPU,
  VDP and RAM state. `CartDiskFile` is still selected for the next explicit
  **ALT+F12**, which boots the inserted disk without a cartridge. The UART
  reply is `+OK disk inserted`. The full host suite passes
  (`/tmp/msx-diskswap-host-suite-20261228T064908Z.log`, `rc=0`). CM4S hardware
  on the final images proved frames continue across MSX1/MSX2 UART and overlay
  insertion; ALT+F12 then booted WRTEST at `C065`/`C210=57`. A swap from WRTEST
  to `DISK.DSK` kept running (`pc=C065`, frames 362 -> 1239), ALT+F12 booted
  the new disk at `C029`/`C200=44`, and SD readback verified the old WRTEST
  pattern stayed in its own file while DISK sector 2 stayed zeroed. Evidence:
  `test-images/2026-12-28-cbios-0.37/hardware/disk-swap-no-reboot.txt`.
