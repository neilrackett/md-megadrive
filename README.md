# MD/MegaDrive

<img src="desc/hero.webp" width="640" height="448" alt="MD/MegaDrive with menu open" />

Microfirmware for the [SidecarTridge Multi-device](https://sidecartridge.com) by [Neil Rackett](https://neilrackett.com/atarist)

## Introduction

MD/MegaDrive turns your Atari ST into a Sega Mega Drive (Genesis), powered by your SidecarTridge Multi-device!

The whole console runs on the SidecarT, while your ST shows the picture, plays the sound and reads the keyboard, joystick and mouse. It works on an ST, STE, MegaST, MegaSTE, TT or Falcon.

An ST shows 16 colours at once where the Mega Drive shows up to 61, so MD/MegaDrive picks the best 16 for every frame, giving the characters first call so Sonic keeps his blue. A TT or a Falcon has colours to spare, so there games look exactly as they would on the real console. Most games are a little taller than the ST's screen, so a few lines are trimmed from the top and bottom, unless you have a TT, a Falcon on a VGA monitor, or an ST or STE with 1 MB and the **Overscan** setting turned on.

Sound effects and some of the music play on your ST's own sound chip. The Mega Drive's FM chip, which plays most of its music, is emulated on the SidecarT too, and played through the DMA sound of an STE, MegaSTE, TT or Falcon. A plain ST or MegaST has no DMA sound, so there the FM music is missing.

Any cartridge image in `.bin`, `.md`, `.gen` or `.smd` format can be played, just drop them into the `/megadrive` folder of your SD card and they'll appear on the menu. They need to be 640 KB (5 Mbit) or smaller, which covers the original Sonic the Hedgehog and plenty of the early titles, but not 1 MB games like Sonic 2. No BIOS ROM is needed. You'll need to dump commercial titles from your own cartridges.

Ported from bzhxx's [Gwenesis](https://github.com/bzhxx/gwenesis), via xrip's [pico-megadrive](https://github.com/xrip/pico-megadrive), so a massive thank you to both of them for their fantastic work!

## Controls

The Mega Drive pad is four directions plus **A**, **B**, **C** and **Start**. The cursor keys or a joystick in port 1 are the d-pad, and A, B and C sit on Z, X and C, in the same order as on the pad.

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

The menu opens over the game, which pauses until you close it. The settings sit above the cartridge list:

- **Sound** turns the sound on or off.
- **FM sound** (STE, MegaSTE, TT and Falcon, on by default) turns the FM chip's music on or off, leaving the rest.
- **Dither** (ST and STE only, off by default) mixes two colours in a fine pattern where neither is a close match. It can look closer from a distance, but small sprites come out speckled.
- **Timings** shows how fast the emulator is running in the top-left corner.
- **Reset game** presses the console's reset button.
- **About** shows the version, the credits and whether the game is running as a PAL or an NTSC console.
- **Help** lists the controls.
- **Exit to GEM** quits back to the desktop.

On an ST, STE, MegaST or MegaSTE with 1 MB or more, **Overscan** (off by default) opens the top border, so the whole of the game's picture fits on screen. If your monitor can't show that far up, just turn it off again.

On a TT, **TT speaker** turns the TT's internal speaker on or off (off by default).

A game that runs on a European Mega Drive plays at 50 Hz, the same rate as your ST's screen; one made only for American or Japanese consoles plays at 60 Hz, at the speed it was written for.

Loading a cartridge writes it into the SidecarT's flash, so it takes a few seconds; the screen holds on `LOADING` until it's done.

### Starting it from the desktop

MD/MegaDrive starts by itself when your ST boots. Hold either **Shift** key while your ST powers on to boot to the desktop instead; MD/MegaDrive says so on the boot screen.

From the desktop you can start it by opening the cartridge icon (the lower-case `c` drive) and running **MEGADRIV.TOS**. Started that way it runs after your AUTO folder, so an [Xpad](https://github.com/neilrackett/atarist-xpad) gamepad driver such as COMpad is there for it, and the gamepad plays the game: West or the left shoulder is A, South or North is B, East or the right shoulder is C, Start is Start, and Select is the menu. **Exit to GEM** brings you back to the desktop. It needs 512 KB, and the memory from `$6E000` to `$80000` free, which it is unless something resident (a RAM disk, say) has taken it.

## Speed

Your ST shows up to 25 frames a second, as copying each frame to the screen takes it most of a screen refresh. The game itself keeps running at full speed, so it plays and sounds right, and if the SidecarT can't keep up, the game slows down rather than skipping. **Timings** shows how it's doing.

This is an early release, and how fast each game runs on real hardware is still being found out.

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

The FM chip is synthesised on the RP2040's second core. The emulator logs each write to the chip with the moment in the frame it happened, so the second core can play every change, sampled drums included, when the game made it. The samples go into a buffer on the cartridge, and every screen refresh the ST tops up a ring that its DMA sound plays round and round, keeping just ahead of it. No timer or interrupt is involved, so it doesn't get in the way of overscan.

Overscan opens the top border the way demos do: the ST's video chip decides where the picture starts by checking the screen's refresh rate early in the frame, and a 60 Hz screen starts 29 lines sooner than a 50 Hz one. So each frame a timer, started at the VBL, switches the screen to 60 Hz just before that check and back to 50 Hz as soon as the first line has gone, giving 228 lines in a 50 Hz frame. Nothing is timed by counting CPU cycles, so it works the same at any CPU speed, and a frame the timer is too late for is simply shown with its top border.

```
IKBD keys + joystick       ──$FB82xx──►  demux → Mega Drive pad
Frame copied, page flipped ──$FB84xx──►  the next frame may be drawn
Machine report, VBL        ──$FB86xx──►  TT? Falcon? DMA sound? which screen?
Xpad gamepad, VBL          ──$FB88xx──►  Mega Drive pad
Lines copied (in a ring)   ──$FB8Cxx──►  their places in the ring are free
FM samples taken, VBL      ──$FB8Exx──►  room for more
Screen: copy + page flip   ◄──$FA8300──  VDP lines → 16 colours + c2p
                                         (or 64 pens in six planes)
Palette: 16 shifter words  ◄──$FA4040──  chosen for each frame
         or 64 TT/Falcon   ◄──$FA4300──  one for each colour used
Menu settings              ◄──$FA4010──  speaker, colours, overscan
Sound: YM2149 registers    ◄──$FA4100──  PSG, rescaled for the YM
       DMA sound, 25 kHz   ◄──$FA7B00──  FM, synthesised on Core 1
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
