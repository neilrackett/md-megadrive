# Changelog

## v0.9.0-beta.3 (2026-12-19)

The FM chip, and Xpad gamepads.

- The Mega Drive's FM chip is emulated: the RP2040's second core
  synthesises it, sampled drums and voices included, and an STE, MegaSTE,
  TT or Falcon plays it through its DMA sound, alongside the PSG on the
  YM. The new **FM sound** setting turns it off. A plain ST, with no DMA
  sound, keeps the PSG alone. No timer is used, so it works with overscan.
- MD/MegaDrive can be started from the desktop: **MEGADRIV.TOS** on the
  cartridge drive (`c`). Hold Shift at power-on to get to the desktop.
  Started that way it runs after the AUTO folder, so an Xpad gamepad
  driver such as COMpad is loaded, and its gamepad plays the game. The
  driver keeps the ST's serial port and 200 Hz timer while the game runs.
  **Exit to GEM** returns to the desktop.
- **Exit to GEM** from 256 colours no longer leaves TOS's disk buffer
  pointer broken, which could crash a TT or Falcon at its next disk read.

## v0.9.0-beta.2 (2026-12-18)

Fixes from the first tries on real hardware.

- Cartridges now run on real hardware: the console's RAM, video RAM and
  sprite cache could be placed at odd addresses, which the RP2040 can't
  read a word from, so the SidecarT stopped as soon as a game started and
  the ST stayed on `LOADING`. EmuMD never showed it, as a computer's
  processor doesn't mind.
- **OVERSCAN** works on a real MegaSTE: switching it on left the screen
  black. The top border is now opened as STDL does it: a VBL that comes
  late starts the timer sooner, the timers are set with interrupts off,
  and closing the border resets the Shifter's plane phase.
- A friendlier README, and a new hero image.

## v0.9.0-beta.1 (2026-12-14)

256 colours on a TT or a Falcon, the Falcon supported, and overscan on an
ST or an STE.

- On a TT or a Falcon the game is always shown in 256 colours: TT Low,
  or the Falcon's 8-plane mode. Every colour the console has on screen gets
  a pen of its own, so the picture is exact, with no dithering, and all 224
  lines are shown on a TT or a Falcon on VGA (200 on a Falcon's RGB or TV
  screen).
- Only six bitplanes cross the cartridge bus, as a game has at most 64
  colours at once. A frame is bigger than the framebuffer, so it is
  streamed through it as a ring of lines, which the TT or Falcon copies as
  soon as each is drawn.
- **DITHER** is only listed in 16 colours, and is now off by default:
  each colour is shown as the nearest of the frame's 16, which keeps small
  sprites clean where a dither speckled them.
- In 16 colours the sprites count four times over when the frame's
  colours are chosen, so the characters keep theirs (Sonic his blue and
  red shoes) at some cost to the scenery.
- In 16 colours the frame's colours are chosen from what the last eight
  or so frames showed, not the last one alone, so an animation no longer
  swaps colours in and out: Sonic's turning rings made the light brown of
  Green Hill's checkered ground flicker.
- In 256 colours each colour keeps its pen from frame to frame, so a game
  cycling its colours leaves the palette alone. In EmuMD, whose Hatari
  shows a TT's new frame for a VBL with the last one's colours, Sonic's
  title-screen clouds flickered.
- A new **OVERSCAN** setting, on an ST, STE, MegaST or MegaSTE with 1 MB
  or more: turned on, it opens the top border, for 228 lines, so all 224
  of a game's are shown in 16 colours. Timer A switches the screen to
  60 Hz and back each frame, timed by the hardware rather than by counting
  cycles; a frame it is too late for keeps its top border. It's off by
  default until it's been tried on real hardware, and 25 frames a second
  is its best.
- The Falcon: its screen mode is set through TOS and put back on exit, and
  the About page says when it is one.
- The menu, the loading screen and the timings overlay are drawn onto each
  line as it is converted, the same in either mode. The menu over a paused
  game is drawn from the console as it stands, so a raster effect part-way
  down the screen isn't shown while paused.
- A new **HELP** item lists the controls: the keys, joystick and mouse
  buttons for each Mega Drive button, and the key for the menu.
- A new frame's colours go up only once the screen shows it: the ST
  takes the screen address a few lines before the VBL, so a frame flipped
  to just too late for it showed a VBL after its palette, and the next
  frame could be copied into the page still on screen.
- The timings' EMU figure leaves out time spent waiting for the TT or
  Falcon to take lines.
- The VBL handler, rather than the loop, writes the YM and sends the
  machine report, so both carry on whichever loop is running.

## v0.1.0 (2026-12-13)

First release of MD/MegaDrive, a Sega Mega Drive emulator for the Atari ST,
STE, MegaST(E) and TT, for testing on real hardware. Built on MD/Lynx's
framebuffer platform.

- The Gwenesis core, via xrip's pico-megadrive, under `rp/src/gwenesis/`:
  Musashi for the 68000, Marat Fayzullin's Z80, the VDP and the SN76489
  PSG. The YM2612 keeps its registers and timers, which games wait on, but
  makes no sound.
- A compact 68000 opcode table, generated by `tools/gen_m68k_optable.py`,
  in place of Musashi's 64K-entry one.
- Cartridges up to 640 KB, in `.bin`, `.md`, `.gen` or `.smd` (de-interleaved
  on the way in), programmed into flash from the SD card's `/megadrive`
  folder and run in place.
- Each frame is drawn a line at a time straight into the cartridge
  framebuffer: the Mega Drive's colours mapped onto 16 chosen for that
  frame from what is on screen, held steady with hysteresis, then dithered
  and converted to the ST's bitplanes. 224 lines are cropped to 200; a
  256-pixel-wide screen is centred.
- The ST copies a frame, flips to it and acknowledges it before the next is
  drawn, so it never shows half of one. The game keeps its own speed, PAL
  at 50 Hz or NTSC at 60 Hz as the cartridge asks, with the frames the ST
  cannot take emulated but not drawn.
- The PSG played on the YM2149, its registers written by the ST each VBL.
- Keyboard, joystick and mouse buttons as a three-button pad.
- A menu laid out like MiSTer's: the cartridge list, sound, dither, a
  timings overlay, reset, an about page, exit to GEM and, on a TT, the
  internal speaker.
- `make emu-tt` runs it in Hatari as a TT.
