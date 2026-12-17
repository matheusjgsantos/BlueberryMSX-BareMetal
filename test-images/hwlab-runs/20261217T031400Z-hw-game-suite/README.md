MSX game-ROM hardware smoke suite
=================================
Date: 2026-12-17
Board: Waveshare CM3+ / Pi 3 lab, work image SHA-256
862836cfd12018c3b5e524530836130138c8574da7a917f59a4c15ef696b6228
Config: machine=msx2, msxbus=off, 640x480 framebuffer/HDMI, overscan off.

ROMs were copied from the repository onto the work SD because the work card
initially contained only BIOS and VDP test ROMs. Each was loaded through the
UART `ROM <file>` command, allowed to run, then queried with STATUS and VIDEO
and captured through HD31.

Results (all PASS: +OK loading ROM, frames advancing, cart=ROM FROM FILE,
non-black VDP framebuffer):

- ALESTE.ROM (256 KiB): frames=490 pc=6A32, VDP different=431
  capture: 20261217T031045Z-hw-game-aleste/
- GRADIUS.ROM (128 KiB): frames=551 pc=40E8, VDP different=6776
  capture: 20261217T031115Z-hw-game-GRADIUS/
- NEMESIS3.ROM (256 KiB): frames=529 pc=4107, VDP different=3423
  still: 20261217T031138Z-hw-game-NEMESIS3/
  10 s: 20261217T031318Z-hw-game-nemesis3-10s/
  The longer capture shows active full-frame transitions and later
  game/fade frames; the first still landed on a dark frame.
- PACMAN.ROM (128 KiB): frames=518 pc=41B5, VDP different=4270
  capture: 20261217T031206Z-hw-game-PACMAN/
- GOONIES.ROM (128 KiB): frames=508 pc=40B5, VDP different=5288
  capture: 20261217T031226Z-hw-game-GOONIES/
- F1SPIRIT.ROM (512 KiB, Konami-SCC mapper): frames=502 pc=4DBA,
  VDP different=13676
  capture: 20261217T031246Z-hw-game-F1SPIRIT/

This is a smoke test of cartridge loading/execution and non-black display
output, not a claim of full gameplay correctness for each title.