# MD/MegaDrive

<img src="desc/hero.webp" width="640" height="400" alt="MD/MegaDrive with menu open" />

Microfirmware for the [SidecarTridge Multi-device](https://sidecartridge.com) by [Neil Rackett](https://neilrackett.com/atarist)

## Introduction

MD/MegaDrive turns your Atari ST into a Sega Mega Drive, powered by your SidecarTridge Multi-device!

The whole console runs on the SidecarT: its 68000, its Z80, the VDP that draws the picture and the PSG that makes the sound. Your ST shows the result and does the listening, from the keyboard, a joystick or the mouse.

The Mega Drive and the ST choose their colours from the same 512, so every colour a game uses is one your ST can show exactly; the catch is that the Mega Drive puts up to 61 on screen at once and the ST only 16. So MD/MegaDrive picks the best 16 for every frame from what's actually being shown, and shows every other colour as the nearest of them. The characters get first call on them: Sonic is small next to Green Hill, and would otherwise lose his blue and his red shoes to the scenery. The choice is made over the last few frames and held steady, so the picture doesn't flicker as the game scrolls or as things on screen animate.

A TT or a Falcon has no such problem: its 256-colour screen has room for every colour the Mega Drive can show at once, so there the picture is exactly what the console would draw, with no dithering at all.

The ST's screen is 320x200 and most Mega Drive games draw 320x224, so 12 lines are cropped from the top and the bottom; a game that's 256 pixels wide sits in the middle with a border either side. In 256 colours a TT, or a Falcon on a VGA monitor, shows all 224 lines, and so can an ST or STE with 1 MB or more, by opening the top border (see **Overscan** below).

Sound is the Mega Drive's PSG (an SN76489, a simple three-voice sound chip much like the ST's own), played on the ST's YM2149. The FM chip (the YM2612) isn't played, which is where most Mega Drive music lives, so you'll hear the PSG's parts: some of the tunes, the percussion and a good many of the sound effects.

Any cartridge image in `.bin`, `.md`, `.gen` or `.smd` format can be played, just drop them into the `/megadrive` folder of your SD card and they'll appear on the menu. They need to be 640 KB (5 Mbit) or smaller, which covers the original Sonic the Hedgehog and plenty of the early titles, but not 1 MB games like Sonic 2; larger files are left off the menu. No BIOS ROM is needed. You'll need to dump commercial titles from your own cartridges.

Ported from bzhxx's [Gwenesis](https://github.com/bzhxx/gwenesis), via xrip's [pico-megadrive](https://github.com/xrip/pico-megadrive), so a massive thank you to both of them for their fantastic work!

## Controls

The Mega Drive pad is four directions plus **A**, **B**, **C** and **Start**. The cursor keys and a joystick in port 1 both drive the d-pad, the three buttons sit on Z, X and C in the same order as on the pad, and the keys around the cursors do the same jobs for anyone who'd rather keep one hand there.

| Context | Key                                | Joystick                  | Action                        |
| ------- | ---------------------------------- | ------------------------- | ----------------------------- |
| Play    | ↑ ↓ ← →                            | Stick                     | D-pad                         |
|         | Z / Control / Insert               |                           | Button A                      |
|         | X / Space / Alternate              | Fire / Right mouse button | Button B                      |
|         | C / Shift / Clr Home               | Left mouse button         | Button C                      |
|         | Return / Enter / P                 |                           | Start                         |
|         | Esc                                |                           | Open the menu                 |
| Menu    | ↑ ↓                                | Stick up / down           | Choose a cartridge or setting |
|         | ← →                                | Stick left / right        | Change the selected setting   |
|         | Return / Enter / Space / Insert    | Fire                      | Select                        |
|         | Esc                                |                           | Close the menu                |

A joystick in port 1 is the d-pad, and its fire button is B, the one most games use most. The mouse's buttons add the others: the right one is wired to the joystick's fire, so it's B as well, and the left one is C. That leaves A and Start on the keyboard.

The menu is a box in the middle of the screen, laid out like a MiSTer's on-screen display with the title running up a bar down its left-hand side. With a cartridge running it sits over the game, which pauses until you close it. In 16 colours they all belong to the game, so the menu borrows the game's own darkest and lightest rather than bringing its own, and the picture around it stays as it was. (The paused picture is drawn again from the console as it stands, so an effect a game makes part-way down the screen, like Sonic's water, isn't in it.)

The settings sit above the cartridge list:

- **Sound** turns the PSG on or off.
- **Dither** is off by default; turn it on to mix two of the frame's 16 colours in a fine pattern where neither is close, rather than taking the nearest. It can get closer to a colour from a distance, but small things, Sonic included, come out speckled. It's only there in 16 colours.
- **Timings** puts the emulator's figures in the top-left corner: how long a frame takes to emulate, how many frames a second it runs, and how many of them your ST shows.
- **Reset game** presses the console's reset button.
- **About** shows the version, the credits and whether the cartridge is running as a PAL or an NTSC console.
- **Exit to GEM** quits back to the desktop.

On a TT or a Falcon, **Colours** chooses between 256, the default, and the ST's 16, which you might want for speed; the screen changes as soon as you pick.

On an ST, STE, MegaST or MegaSTE with 1 MB or more, **Overscan** set to **Top** opens the top border, so the picture starts 29 lines higher and the screen has room for all 224 of a game's lines. It's off by default, as it's still being tried out on real hardware: if your monitor can't show that far up, or the picture ever jumps for a frame, turn it off again. The screen goes back to how TOS had it when you exit.

On a TT, a **TT speaker** setting turns the TT's internal speaker on or off (off by default); it goes back to how TOS had it when you exit.

Each cartridge runs as the console it asks for. One that will run on a European console gets a PAL Mega Drive at 50 Hz, the same rate as your ST's screen; an NTSC-only one runs at 60 Hz, at the speed it was written for.

Loading a cartridge writes it into the SidecarT's flash, so it takes a few seconds; the screen holds on `LOADING` until it's done.

## Speed

It takes your ST most of a VBL to copy a whole screen, and the SidecarT can't draw the next one until it has, so on an ST or STE you'll see a new frame every other VBL: 25 frames a second. The game itself keeps running at full speed, as far as the SidecarT can manage, with the frames in between played but not shown, so sound and game speed stay right. Where the SidecarT can't keep up the game slows down rather than skipping, and **Timings** will tell you.

A 256-colour frame has more to copy, six bitplanes rather than four and up to 224 lines, but a TT or a Falcon copies each line as soon as the SidecarT has drawn it rather than waiting for the whole frame, so how many frames a second it shows is for the hardware to tell us.

An overscan frame is 224 lines too, which takes an ST a little longer than a VBL to copy, so it shows 25 frames a second at best. It's copied a line at a time as well, while the SidecarT draws the rest, so on real hardware it should be no slower than a 200-line one.

This is a first release, and how fast each game runs on real hardware is what it's here to find out.

## Installation

1. Download the latest `.uf2` and `.json` from the [releases page](https://github.com/neilrackett/md-megadrive/releases).
2. Copy both files to the `/apps` folder of your SidecarT's microSD card.
3. Copy your Mega Drive cartridge images into a `/megadrive` folder on the same microSD card (MD/MegaDrive makes the folder the first time it runs, if it isn't there).
4. On the Booster screen, press ESC for the app list and select MD/MegaDrive.
5. To return to Booster, power on your ST while holding the SELECT button on your SidecarT.

## Hardware requirements

- [SidecarTridge Multi-device](https://sidecartridge.com) (RP2040-based ROM cartridge emulator)
- Atari ST, STE, MegaST, MegaSTE, TT or Falcon, with a colour monitor (low or medium resolution; high res falls back to GEM)
- A microSD card for your cartridge images
- Raspberry Pi Debug Probe or Picoprobe for flashing/debugging (optional, for development)

## How it works

The RP2040 runs the whole Mega Drive on Core 0, at 400 MHz, a line at a time, as the real console does. As the VDP finishes each of the 200 lines the ST shows, MD/MegaDrive maps its colours onto the frame's 16 and converts the line to the ST's four bitplanes straight into the cartridge framebuffer. The m68k copies that to the ST screen, flips to it and tells the SidecarT it's done, and only then is the next frame drawn, so the ST never shows half of one. Cartridge images are far too big for RAM, so the one you pick is programmed into the RP2040's flash and read in place. Input, sound and the palette ride the cartridge bus in both directions.

In 256 colours each colour the console uses gets a pen of its own, 64 at most, which takes six bitplanes rather than the screen's eight, so that's all that crosses the cartridge bus. A 224-line frame of those is bigger than the framebuffer, so the framebuffer becomes a ring of lines: the SidecarT writes each line as the VDP draws it, the TT or Falcon copies lines out as soon as they arrive, and tells the SidecarT which it's taken so their places can be used again. An overscan frame, 224 lines of 16 colours, goes the same way.

Overscan opens the top border the way demos do: the ST's video chip decides where the picture starts by checking the screen's refresh rate early in the frame, and a 60 Hz screen starts 29 lines sooner than a 50 Hz one. So each frame a timer, started at the VBL, switches the screen to 60 Hz just before that check and back to 50 Hz as soon as the first line has gone, giving 228 lines in a 50 Hz frame. Nothing is timed by counting CPU cycles, so it works the same at any CPU speed, and a frame the timer is too late for is simply shown with its top border.

```
IKBD keys + joystick       ──$FB82xx──►  demux → Mega Drive pad
Frame copied, page flipped ──$FB84xx──►  the next frame may be drawn
Machine report, VBL        ──$FB86xx──►  TT? Falcon? which screen?
Lines copied (in a ring)   ──$FB8Cxx──►  their places in the ring are free
Screen: copy + page flip   ◄──$FA8300──  VDP lines → 16 colours + c2p
                                         (or 64 pens in six planes)
Palette: 16 shifter words  ◄──$FA4040──  chosen for each frame
         or 64 TT/Falcon   ◄──$FA4300──  one for each colour used
Menu settings              ◄──$FA4010──  speaker, colours, overscan
Sound: YM2149 registers    ◄──$FA4100──  PSG, rescaled for the YM
```

MD/MegaDrive runs almost entirely on the SidecarT, with the ST providing the screen, keyboard and sound.

## Building

Clone with `--recursive`, or run `git submodule update --init --recursive` before the first build.

```bash
# Production build (pico_w), UUID from uuid.txt
make build

# Debug build (bumps the patch version)
make debug

# Open a UART console on the debug probe
make uart
```

Flash and RAM are both nearly full; `AGENTS.md` has the budgets and the architecture notes.

### Running it on your computer

You can also run MD/MegaDrive on your Mac or Linux PC, no SidecarT required, using [EmuMD](https://github.com/neilrackett/emumd) in the `emu/emumd` submodule. It builds the firmware for your computer and runs it in a version of [Hatari](https://www.hatari-emu.org) with a Multi-device on its cartridge port, with a folder standing in for the microSD card. You'll need the tools in [EmuMD's README](https://github.com/neilrackett/emumd#getting-started), and your cartridge images in `emu/sd/megadrive`, then:

```bash
emu/emumd/tools/mdfw hatari            # once: builds EmuMD's Hatari, downloads EmuTOS
make emu                               # builds and runs MD/MegaDrive in Hatari
make emu RECORD=megadrive.avi          # records picture and sound until you quit
make emu-tt                            # the same on a TT
```

EmuMD boots EmuTOS unless you give it another TOS image with `TOS=/path/to/tos.img`. A TT needs EmuTOS's 512k image, which `make emu-tt` downloads the first time; `RECORD=` and `TOS=` work with it too. The same image runs a Falcon: `emu/emumd/tools/mdfw run --machine falcon --tos ~/.cache/emumd/emutos-512k-1.4/etos512uk.img`, with `-- --monitor rgb` on the end for an RGB monitor rather than VGA.

Add `-V` to `emu/emumd/tools/mdfw run` to see the firmware's debug output. It's great for testing the menu, the cartridge loader and the code that talks to the ST, but the emulated Multi-device has all the speed and memory it wants, so frame rate, timing and running out of memory still need real hardware.

For more on coding for the SidecarT, [the docs are here](https://docs.sidecartridge.com/sidecartridge-multidevice/programming/).

## License

Source code is licensed under the GNU General Public License v3.0. See [LICENSE](LICENSE) for the full text. The emulator core in `rp/src/gwenesis/` comes from Gwenesis and pico-megadrive, also GPL-3.0, with the files altered for this port marked as such. Its 68000 core is Karl Stenerud's [Musashi](https://github.com/kstenerud/Musashi) (version 3.3) and its Z80 core is Marat Fayzullin's, and both of those are free for non-commercial use only. [Xpad](https://github.com/neilrackett/atarist-xpad), included as the `lib/xpad` submodule, is BSD-2-Clause.

No cartridge images are included or distributed with this project. Sega, Mega Drive and Genesis are trademarks of Sega Corporation.
