# AGENTS.md — md-megadrive

This file is the playbook for coding agents working in this repository. It is
the single source of truth; `CLAUDE.md` is a one-line `@AGENTS.md` import, so
Claude Code loads this file too. Edit this file, not `CLAUDE.md`.

MD/MegaDrive is built on the **md-framebuffer-template**, by way of MD/Lynx:
the cartridge bus, the shared region, the IKBD path and the m68k's
framebuffer copy are that platform's; the frame hand-off,
the per-line drawing, the YM2149 sound and the emulator itself are this app's,
and are described under "Mega Drive emulator" below.

See also: `README.md` (the user-facing guide: controls, installation, how it works), `CHANGELOG.md` (release history), `programming.md` (the **upstream** `md-microfirmware-template` reference — useful for background, but its shared-region table describes the upstream layout, *not* this one: the table below and `cart_shared.h` are authoritative here), and the private `docs/epics/` folder (internal planning notes — one Markdown file per epic, each split into stories — **not committed to the repo**; never link or cite its content, see the rule below).

## ⛔ Never reference the epic docs in shipped material

The epic planning docs live in the private `docs/epics/` folder —
**internal planning notes that are not committed to the repo** (one
Markdown file per epic, each split into stories). Do NOT reference them —
no links to `docs/epics/*.md`, and no "Epic N" / "Story X.Y" citations —
anywhere, including **this file** and **anything that ships or is
user-facing**: `README.md`, `SKILL.md` / any skill, the public docs, and
code/header comments. Describe the behaviour or the code directly instead
(e.g. "the frame hand-off in `fb.c`", not "the hand-off from Story N.M").
When you touch a comment that cites an epic/story, rephrase it.
Cross-references *between* the epic docs themselves are fine — they're not
committed. This is a hard rule.

## What this repo is

**MD/MegaDrive — a Sega Mega Drive emulator for the Atari ST / STE /
MegaST(E) / TT / Falcon**, for sub-20-millisecond audiovisual SidecarTridge
Multi-device microfirmware apps. It is a UF2 image that runs on a Raspberry
Pi Pico (RP2040) plugged into the Multi-device cartridge slot: the Pico
emulates a ROM cartridge for the Atari, runs the Mega Drive, and hands the ST
a finished 320×200 16-colour frame whenever the ST has taken the last one,
while also handling SD card I/O, keyboard/joystick input and sound.

- **Emulation core**: Gwenesis (bzhxx, GPLv3), vendored from
  [xrip/pico-megadrive](https://github.com/xrip/pico-megadrive) under
  `rp/src/gwenesis/`, with Karl Stenerud's Musashi 3.3 for the 68000 and
  Marat Fayzullin's Z80. Every file altered for this port carries an
  `MD/MegaDrive: altered` note at the top and its changes are tagged
  `MD/MegaDrive:`. `Z80.c` is unmodified (its licence asks to be told of
  changes).
- **Display**: each Mega Drive scanline the ST shows is mapped onto 16
  colours chosen for that frame (dithered if DITHER is on; it is off by
  default), converted to ST bitplanes and
  written straight into the cartridge framebuffer as the VDP draws it. 224
  lines are cropped to the middle 200; an H32 (256-pixel) screen is centred.
  A TT or a Falcon is always in **256 colours** instead: TT Low or the
  Falcon's 8-plane mode, every console colour a pen of its own (64 at most,
  so six planes cross the bus), undithered, and 224 lines where the screen
  has them (a TT, a Falcon on VGA).
  On an ST or an STE with 1 MB, the menu's **OVERSCAN** (off by default)
  opens the top border instead, for 228 lines in 16 colours: all 224.
- **Frame rate**: the m68k needs ~18 ms of a 20 ms VBL to copy a frame, and
  the RP draws the next only once the copy is acknowledged, which leaves it
  too little time: a 68000 ST shows a new frame every other VBL (25 fps). The
  console itself runs at its own rate (50 Hz PAL, 60 Hz NTSC), the frames the
  ST can't take emulated undrawn. (EmuMD, where the RP takes no time, shows
  50.) In 256 colours the TT or Falcon copies each line as it is drawn, so
  copy and draw overlap; what that gives on real hardware is not yet known.
- **Sound**: the SN76489 PSG, rescaled into YM2149 registers that the m68k
  writes every VBL. The YM2612 is synthesised on the RP's Core 1 and played
  by DMA sound, where the machine has it (an STE, a Mega STE, a TT, a
  Falcon); a plain ST has the PSG alone.
- **Input**: Atari ST keyboard, the port-1 joystick and the mouse buttons,
  decoded on the RP, as a three-button pad; or an Xpad gamepad, when it is
  started from the desktop after an Xpad provider (COMpad) has loaded.
- **Storage**: cartridge images (`.bin` / `.md` / `.gen` / `.smd`, up to
  640 KB) live in the `megadrive` folder on the microSD card, and the one
  picked is programmed into flash and run in place.

Network plumbing (WiFi / lwIP / mbedTLS / httpc) was deliberately stripped — apps that need it bring it back from `md-microfirmware-template` upstream.

## Build

Top-level build is driven by `build.sh` in the repo root:

```bash
# <board_type> = pico | pico_w | sidecartos_16mb
# <build_type> = debug | release   (note: always compiled as MinSizeRel — see below)
# <app_uuid_key> = UUID4 identifying this app, must match desc/app.json
./build.sh pico_w release 123e4567-e89b-12d3-a456-426614174000
```

`make build` (release, UUID from `uuid.txt`, no version bump) and `make debug`
wrap it. Never print `uuid.txt`'s UUID: it names `dist/`'s files, so filter
build output that might show it.

Required host environment:
- ARM GNU Toolchain 14.2 or newer — export `PICO_TOOLCHAIN_PATH` to its `arm-none-eabi/bin` dir.
- `atarist-toolkit-docker` (`stcmd`) — needed for the m68k target. `stcmd` requires a PTY (`pty=true`).
- SDK paths (auto-set from the repo if unset): `PICO_SDK_PATH`, `PICO_EXTRAS_PATH`, `FATFS_SDK_PATH`.
- Git + GNU Make. VS Code users: the C/C++ Extension Pack, CMake Tools and Cortex-Debug.

For on-hardware debugging:
- A Raspberry Pi Debug Probe / Picoprobe wired to the Multi-device header — TX, RX **and both GND pins** must be connected.
- Optional helpers: `ARM_GDB_PATH` (the `arm-none-eabi/bin` dir) and `PICO_OPENOCD_PATH` (OpenOCD's `tcl` dir).

Build flow (orchestrated by `build.sh`):
1. Runs `tools/bump_version.sh`, which increments the patch in `version.txt` and syncs it to `rp/version.txt` and `target/version.txt`. Set `SKIP_VERSION_BUMP=1` to release `version.txt` as-is (this is what `make build` does).
2. Builds the Atari ST target (`target/atarist/build.sh`) via `stcmd make`. Enforces a **16 KB hard limit** on `BOOT.BIN` (the cartridge code budget — `CART_CARTRIDGE_CODE_SIZE` in `rp/src/include/cart_shared.h`, mirrored as `CARTRIDGE_CODE_SIZE` in `target/atarist/src/main.s`); a build that exceeds it aborts with `ERROR: cartridge code is N bytes; limit is 16384`. A separate copy (`FIRMWARE.IMG`) is then padded to 64 KB to fill the entire shared region, and `firmware.py` converts it into `rp/src/include/target_firmware.h` (a C byte array embedded in the RP firmware).
3. Builds the RP firmware (`rp/build.sh`): pins submodule versions (pico-sdk 2.2.0, pico-extras sdk-2.2.0, fatfs-sdk at a specific commit), runs CMake, produces `rp/dist/rp-<board>.uf2`. The FatFs configuration lives at `rp/src/ff/ffconf.h` and shadows the submodule's default via `target_include_directories(... BEFORE PRIVATE)` in `rp/src/CMakeLists.txt`, so the `fatfs-sdk` submodule stays pristine.
4. Computes MD5, renames to `dist/<APP_UUID>-<VERSION>.uf2`, and substitutes UUID/MD5/version into `dist/<APP_UUID>.json` from the `desc/app.json` template.

### Build gotchas
- **CMake always builds with `-DCMAKE_BUILD_TYPE=MinSizeRel`** regardless of the `<build_type>` argument. A full `Release` previously caused breakage (memory/over-optimization). The legacy line is left commented in `rp/build.sh`. `<build_type>` only controls the `DEBUG_MODE` macro and the dist filename.
- **Optimisation is per file, and flash decides it.** The global `-Os` covers the 68000 core (`m68kcpu.c`, its upstream `Ofast` pragma removed): its opcode handlers are 190 KB at `-Os`, 255 KB at `-O2` and 327 KB at `-O3`, and there is no room for the difference next to a 640 KB cartridge window. The VDP, the bus and the Z80 keep upstream's `#pragma GCC optimize("Ofast")`. `md_video.c` is built at `-O2` (`COMPILE_OPTIONS` in `rp/src/CMakeLists.txt`): its line conversion runs 200 times a drawn frame.
- **The 68000 opcode table is generated.** Musashi's own is a 64K-entry handler table plus a 64K cycle table (320 KB); `tools/gen_m68k_optable.py` rebuilds it from `m68kops.h` as a two-level index of ~1,700 (handler, cycles) pairs, ~28 KB. Its output, `m68ki_optable.h` / `m68ki_optable.inc` in `rp/src/gwenesis/cpus/M68K/`, is committed; rerun the script after any change to `m68kops.h`'s handler list: `python3 tools/gen_m68k_optable.py rp/src/gwenesis/cpus/M68K/m68kops.h rp/src/gwenesis/cpus/M68K/m68ki_optable`.
- Harmless VASM warnings during the m68k build (`target data type overflow`, `trailing garbage after option -D`) can be ignored, as can GCC's `-Wstringop-overread` / `-Wstringop-overflow` on `emul.c`'s `cart_check` and `memfunc.h`'s region erase (both address the shared region through a 4-byte linker symbol).
- VASM/`stcmd` errors like `the input device is not a TTY` mean `stcmd` was invoked without a PTY. `target/atarist/build.sh` already exports `STCMD_NO_TTY=1` for every `stcmd` call it makes; you only need to export it yourself if invoking `stcmd` directly from a non-TTY context (CI, sub-shells, build wrappers). Without it the m68k build can fail silently and the previous `BOOT.BIN` survives — leading to a working RP firmware that displays garbage on the ST because `target_firmware.h` is stale.

### Troubleshooting

| Symptom | Fix |
| --- | --- |
| `the input device is not a TTY` when using `stcmd` | `target/atarist/build.sh` already sets `STCMD_NO_TTY=1` for every stcmd call. If you invoke `stcmd` directly from a non-TTY context, export `STCMD_NO_TTY=1` first. |
| `arm-none-eabi-gcc not found` | Ensure `PICO_TOOLCHAIN_PATH` points to the Arm GNU toolchain bin dir. |
| `ERROR: cartridge code is N bytes; limit is 16384` | The m68k cartridge grew past 16 KB. Trim `target/atarist/src/` (`main.s` / `userfw.s` and their includes), or move data into `APP_FREE` / `SHARED_VARIABLES` rather than embedding it in the cartridge image. |
| Final steps fail copying the UF2 | An upstream compile failed — scroll back for the first error before the copy step. |
| `region FLASH overflowed` at link | Code outgrew the 512 KB `FLASH` region in front of the cartridge window. See "Memory layout" for what it costs to grow it. |
| `region RAM overflowed` at link, or the app bails to Booster at boot | RAM ran out. Check the `__bss_end__` .. `__StackLimit` window in `rp/build-*/rp.elf.map`. See "Memory layout". |
| A cartridge is missing from the menu | It needs a `.bin` / `.md` / `.gen` / `.smd` extension, at most 640 KB of ROM (`rom_temp_size()`), a name shorter than 64 characters, and to be one of the first 128 in the folder (`MAX_GAMES`). Anything else is skipped silently. An empty menu says `NO CARTRIDGES IN` and the folder; if the folder is missing too, the SD card could not be mounted (the folder is created at boot). |
| The Atari ST display shows garbage | Almost always a stale `target_firmware.h`. Confirm `target/atarist/dist/BOOT.BIN` was regenerated by the current build (compare its timestamp to the rest of `dist/`); if `stcmd make` failed silently the previous `BOOT.BIN` survives and the m68k boots with the wrong shared-region addresses. |

### CI / release
- **Every push to `main` is a release** (`.github/workflows/release.yml`): `make` with the `APP_UUID_KEY` secret, a tag named from `version.txt` (left alone if it already exists), the `latest` tag moved to the commit, and the UF2 + JSON replaced on the `latest` GitHub Release. It can also be run by hand, from `main` only. `desc/app.json`'s `binary` points at `downloads.neilrackett.com/md-megadrive/<APP_UUID>.uf2`, which redirects to that release's asset.
- `.github/workflows/pr.yml` builds pull requests to `main` and publishes nothing.
- Both skip a change that touches nothing but documentation (`**.md`) or the EmuMD build (`emu/**`, which includes the submodule, and `mdfw.ini`); the two `paths-ignore` lists must match. Run the release by hand to publish one of those anyway. The `Makefile` is not on the list, as the release builds with it, which is why `make emu` lives in `emu/emu.mk`.
- `make tag` tags HEAD with the contents of `version.txt` and pushes the tag.

### Tests
There is no test suite. "Verification" is: build succeeds, UF2 boots on hardware, and a cartridge from the SD folder runs — plus manual interaction over the serial debug console. The menu's **TIMINGS** setting overlays three figures in the top-left corner: `EMU` (ms to emulate a frame, averaged over a second), `RUN` (frames emulated a second: 50 or 60 when the RP keeps up) and `SHOW` (frames the ST took a second: 25 at best). **ABOUT** shows `EMU` and `SHOW` too, with the console region. They are the quickest way to tell whether a change helped or hurt. Before any of that, the EmuMD build (next section) runs MD/MegaDrive in Hatari on the host.

### EmuMD: MD/MegaDrive in Hatari, on the host
[EmuMD](https://github.com/neilrackett/emumd) (the `emu/emumd` submodule; its skill is `emu/emumd/skills/emumd/SKILL.md`) builds the firmware's C, the Gwenesis core included, for the host as `build/md-megadrive.mdfw` and runs it in a patched Hatari, with the real m68k cartridge (`target_firmware.h`, so whatever the last hardware build made) on the cartridge port and `emu/sd` as the microSD card (cartridges in `emu/sd/megadrive`, gitignored). `make emu TOS=...` runs it in a window, `make emu-tt` as a TT (it fetches EmuTOS's 512k image once: the 256k one cannot run a TT, and Hatari then quietly runs an STE). The same image runs a Falcon: `--machine falcon --tos ~/.cache/emumd/emutos-512k-1.4/etos512uk.img`, with `-- --monitor rgb` (or `vga`) at the end. Hatari's TT and Falcon run the copy loops far faster than the hardware would, so their SHOW figure says nothing about a real one. For a check without one:

```bash
emu/emumd/tools/mdfw build
emu/emumd/tools/mdfw run --headless --frames 3200 --no-user-config \
    --screenshot build/run.png --log build/run.log -V --timeout 300
```

`-V` shows `DPRINTF`. Hatari's `-- --cmd-fifo FILE` drives it from a script: Hatari makes the fifo itself (don't `mkfifo` it), so wait for it to appear, then write `hatari-event keypress 28` to it (Return), `keydown 0x4D` / `keyup 0x4D` to hold a key, and ESC as `0x01` (a single character is typed as that character, not read as a scancode). Hatari reads the fifo about once a VBL. **Time the keys by emulated frames, not by the wall clock**: headless Hatari runs at 100–250 VBLs a second depending on what the firmware is doing, so a key sent "7 seconds in" can land after a short run has ended and look as if it was lost. Leave plenty of frames after the last key, and check the log for it arriving. From a cold start, Return about 3 s after the fifo appears loads the first cartridge; Sonic's title screen takes Start ~6 s after that.

How it is put together (`mdfw.ini`, `emu/`):
- `template = sidecartridge`: MD/MegaDrive's own `main()` runs, and EmuMD stands in for `romemul.c`, `commemul.c`, `select.c`, `hw_config.c`, `sdcard.c` and the Booster's first run (this app as `BOOT_FEATURE`, a lookup entry for sector 0), since the emulated flash starts empty. The version comes from `version.txt`; the UUID is `rp/src/CMakeLists.txt`'s default.
- `md_c2p_asm.S` is Thumb assembly, so `emu/md_c2p.c` is its C version.
- `emu/shim/` wraps `constants.h` (ROM_TEMP where `memmap_rp.ld` puts it, at 0x80000 for 640 KB, rather than EmuMD's 0x100000, and `rom_temp_size()` without its absolute linker symbol), `debug.h` (adds `DPRINT_HEAP`) and `cart_shared.h` (`__cart_app_free` buffers become ordinary variables). **The headers in `rp/src/include` include their neighbours in quotes, which finds the neighbour in the same folder before any stand-in**, so `emu/shim/mdmegadrive_emu.h` is force-included first (`cflags`) to set the stand-ins' include guards (and to define away `__always_inline`, which the 68000 core uses as a keyword); a new stand-in for a header in that folder has to go in there too.
- Firmware changes for it, all no-ops on the RP2040: the `.cart_app_free` linker check in `emul.c` sits behind `#if !EMUMD`.
- What it cannot tell you: anything about time (the host is far faster, and the TIMINGS and ABOUT figures are in emulated time), memory (the RP2040's RAM ceiling is not modelled), flash (the cartridge window is ordinary host memory, with no XIP cache to miss), or races between the cores. EmuMD keeps the firmware's variables across a reboot (an ST reset) where the RP2040 starts afresh, so a bug that only shows after a reboot may not reproduce.
- Its Hatari makes every jump into the cartridge from a 68030's `RTS` (a TT, a Falcon) a slow lookup through the firmware, so an m68k loop that spins on the shared region must spin on branches alone: `.loop8` once called `spk_update` and `check_mode` on every pass between frames, and a TT in 256 colours ran at 2-3 VBLs a second, in real time or not. Those calls now come once a VBL. A slow TT or Falcon in EmuMD is worth profiling (`sample <pid>`) before blaming the firmware's C.
- Give Hatari `--confirm-quit false` (after `--`) for scripted runs, and let them end on `--frames` rather than killing them: on macOS a killed Hatari asks whether to quit, on the user's screen.

## Architecture

The firmware is a **two-target build**: m68k assembly that runs on the Atari ST is compiled into a ROM image, embedded as a C array inside the RP2040 firmware, and served back to the Atari over the cartridge bus that the RP2040 emulates via PIO + DMA.

### Frame pipeline (the headline feature)

There is one framebuffer in the shared region ($FA8300, 32,000 bytes) and the
ST double-buffers on its own side. A frame passes through it like this:

1. **The RP acquires the framebuffer** (`fb_frame_acquire()` in `fb.c`): it
   is the RP's once the m68k has acknowledged the last frame published, or
   after `FB_ACK_TIMEOUT_US` (100 ms) without an acknowledgement (the ST is
   not running the loop, as during boot). Until then the RP must not write
   it: the ST may be in the middle of copying it.
2. **The RP draws it a line at a time, as the console runs.** `run_frame()`
   in `megadrive.c` is Gwenesis's per-line loop (the 68000 and the Z80 for a
   line each, then the line's interrupts). On a frame being drawn, each line
   the ST shows is rendered by the VDP into `md_video`'s line buffer and
   converted at once by `md_video_line()`: VDP colour indices to ST pens
   through the frame's lookup tables (with the 2×2 ordered dither when
   DITHER is on), the
   `md_c2p` Thumb worker (`md_c2p_asm.S`, the multiply-based bit transpose:
   for each 4-pixel uint32 group, plane K's nibble =
   `((q >> K) & 0x01010101) * 0x80402010 >> 28`) to four bitplanes, then
   `md_draw_put_row()` (`md_draw.c`) into the cart framebuffer in the
   m68k's chunk order (step 4). No frame-sized buffer exists on the RP side.
3. **The RP publishes** (`fb_frame_publish(palette)`): the 16 palette words
   go to `CART_PALETTE_OFFSET`, then the frame counter at
   `FB_FRAME_COUNTER_ADDR` is bumped, last, with `cart_asM68kLong`.
4. **The m68k copies it** in `userfw.s`'s VBL loop when the counter has
   changed, with the `FBDRV_INLINE` macro: a fully unrolled `movem.l (a6)+,
   d0-d7/a1-a4` load + `movem.l d0-d7/a1-a4, -(a5)` predec store (**12
   longwords / 48 bytes per iter, 666 iterations**, plus a `d16(a5)` MOVEM
   tail copying the last 32 bytes), ~18 ms on a 68000. A0 and A7 are
   omitted from the MOVEM list: A0 is free for the caller, A7 keeps the
   supervisor SP valid so IRQs can fire during the copy. Predec mode is 4
   cycles an iteration faster than `d16(a5)`, at the cost of writing each
   chunk in reverse memory order, which the RP compensates for by storing the
   chunks pre-reversed (see "Framebuffer chunk layout for the m68k MOVEM
   blit" in `cart_shared.h`). A5 starts at `UFW_SCREEN_PAGE + 31968` and
   walks back to the page start. Pure 68000, no blitter, the same code on
   every machine.
5. **The m68k flips and acknowledges.** It copies the palette into RAM
   (`UFW_PEND_PAL`), then, at IPL 7, writes the new page's base, sets
   `UFW_PAL_PENDING` and makes the other page `UFW_SCREEN_PAGE`; the VBL
   handler applies the palette at the VBL that shows the new page, so
   picture and colours change together. The shifter takes the base into
   the video counter at line 310 (50 Hz), a few lines before the VBL, so a
   flip between the two goes up a frame later: the handler holds the
   palette while the counter (`$FFFF8205/07`) is still in the other page,
   told apart by the upper page's start, as the pages are adjacent. It
   holds it once only, so a machine whose counter says otherwise costs a
   VBL rather than stalling the loop, which takes no new frame while
   `UFW_PAL_PENDING` is set: the page it would write could still be on
   screen. It then reads
   `FRAMEACK_WINDOW_BASE + (counter & $FF)` ($FB84xx), which is the RP's
   acknowledgement (`CART_FRAME_ACK_WINDOW`), and the framebuffer is the
   RP's again. Pages are `$70000` and `$78000`. Before copying, the m68k
   checks `CART_FRAME_FORMAT_OFFSET` is 16 colours: a frame in the other
   format (from just before a switch) is acknowledged uncopied.

`FB_COPY_LINES` (200) parameterises the copy; `FBDRV_TOTAL_BYTES =
FB_COPY_LINES * FB_ROW_BYTES` divided by 48 gives `FBDRV_MAIN_ITERS`, and the
trailing bytes (at most 47) go through the tail block, whose MOVEM register
list must hold exactly `FBDRV_TAIL_BYTES / 4` longwords (32 B, `d0-d7`, at
200 lines). `CART_FB_BLIT_LINES` in `cart_shared.h` must match it.

The menu, the About and Help pages, the loading screen and the timings
overlay are drawn by `md_draw.c` (8×8 text, rectangles, text turned to read upwards)
onto each row's pens as the row is converted (`md_draw_target()`, set up by
`md_video_set_overlay()`), in 320×200 coordinates centred on the rows shown,
so they work the same in both modes. With no cartridge running
`md_video_blank_begin()` stands in for the VDP.

#### 256 colours (TT and Falcon)

Where the m68k reports a 256-colour screen it can use (`FB_CAPS_256`: a TT
or a Falcon, which are always in 256 colours; there is no 16-colour mode
for them), the frame is six planes of 64 pens, 240 bytes a
row in plane-word order (20 groups of six words, leftmost pixel in bit 15),
224 rows on a TT or a Falcon on VGA and 200 on a Falcon RGB/TV screen. That
is more than the framebuffer, so the framebuffer is a ring of
`CART_RING_ROWS` (133) rows, row `r` in slot `r % 133`, in natural order:

1. `fb_stream_begin(rows)` writes `CART_FORMAT_PLANES6` to
   `CART_FRAME_FORMAT_OFFSET` (`$FA4018`), zero to `CART_ROWS_READY_OFFSET`
   (`$FA401A`) and bumps the counter, all once the framebuffer is acquired
   as above.
2. Each row: `fb_stream_row(row)` returns its slot once the m68k's
   rows-taken count (a read at `CART_ROWS_ACK_WINDOW` + taken, `$FB8Cxx`)
   has freed it, `md_video_line()` writes the pens there through
   `c2p6()`, and `fb_stream_row_done()` sets `ROWS_READY` (the last row's
   is held back). A wait over `FB_ROW_TIMEOUT_US`, or an acknowledgement
   for the frame meanwhile (the m68k found the wrong format), abandons the
   frame; the time spent waiting is `fb_stream_wait_us()`, which `play()`
   leaves out of the EMU figure.
3. `fb_stream_end(rgb)` writes the 64 colours to `CART_PAL8_OFFSET`
   (`$FA4300`): TT words `0000RRRRGGGGBBBB`, or Falcon longs
   `RRRRRR00 GGGGGG00 00000000 BBBBBB00` through `cart_asM68kLong`; then
   `ROWS_READY = rows`.
4. The m68k (`.loop8`) waits for no VBL: it spins on the counter and
   `ROWS_READY`, copies the rows ready (`copy8_tt` writes each row twice,
   as TT Low is 480 lines; `copy8_falcon` once, as the VGA mode doubles
   them itself), and acknowledges the count. With every row in, it
   latches the 256-byte palette into RAM (`UFW_PEND_PAL8`), flips as for
   16 colours (the base's HIGH byte changes too), and acknowledges the
   frame. It starts the next frame only when `UFW_PAL_PENDING` has cleared,
   at the VBL that showed the last.

The pens (`pens8_begin()` in `md_video.c`): pen 0 is the backdrop, then
every CRAM colour gets a pen, duplicates sharing one; a mid-frame CRAM write
gets an existing pen, a free one while there are any left, or the nearest.
A colour keeps its pen from frame to frame while it is in CRAM (the colours
that had pens get them back before a new colour is given a free one), so a
game cycling colours through its palette moves no pen and the frame's
palette changes only where a colour is new. That matters in Hatari, whose
TT draws each frame from the base latched for the next one, so every new
page is shown for a VBL with the last page's palette: with pens assigned
afresh each frame, Sonic's palette-cycling title screen flickered there.
An overlay keeps pens 62 and 63 for its own two colours when the frame
leaves them free (they are the last a colour gets while it is drawn), and
otherwise borrows the frame's darkest and lightest.

The screen (`check_mode` in `userfw.s`, between frames in either loop): the
pages are `UFW8_PAGE_A` (`$78000`) and the one after it, 153,600 bytes each
on a TT and 76,800 / 64,000 on a Falcon VGA / RGB, and the boot only offers
256 colours where both fit below the copied boot code (`UFW_BOOT_AREA`
under `_v_bas_ad`), which is why page A is not higher: Hatari's 1 MB Falcon
has its screen at `$A5F00`. The switch, once at boot, clears both pages
(planes 6 and 7 are never written again) and blacks the palette. A TT
switches with `TT_SHIFT` (`$FFFF8262`, `$0700` for TT Low); a Falcon with
XBIOS `VsetMode` (`falcon_vsetmode`, which briefly gives TOS its VBL vector
back so the call can wait for its own VBLs), `BPS8|VGA|VERTFLAG` on VGA and
`BPS8` with TOS's PAL bit on RGB/TV. The exit to GEM puts back the
16-colour mode main.s left (`UFW_MODE16`: the saved `TT_SHIFT`, or the
Falcon's `VsetMode`) first.

#### Overscan (an ST's top border)

Where the m68k reports it can open the top border (`FB_CAPS_OVERSCAN`: an
ST or an STE, `_VDO` below 2, with 1 MB) and the menu's **OVERSCAN** is ON
(`CART_OVERSCAN_OFFSET`, `$FA4016`, zero being off), the screen
(`FB_MODE_OVERSCAN`) is ST Low with 228 lines, and a frame is 224 rows of
16 colours, 160 bytes each in the ST's own order, streamed as a 256-colour
frame is: the same steps, with `CART_FORMAT_ROWS4`, a ring of
`CART_RING4_ROWS` (200) rows, `md_c2p` writing each row straight into its
slot, and the 16 palette words at `CART_PALETTE_OFFSET` from
`fb_stream_end16()`. The 16-colour choice and mapping are as below. The
m68k copies the rows with `copy4` in `.loop8` (`UFW8_RING_END` and
`UFW8_FORMAT` say which ring and format the machine's streamed mode has)
and latches 16 words into `UFW_PEND_PAL`. The copy is ~21.5 ms on a 68000,
more than a VBL, so 25 fps at best; on the RP the draw overlaps it.

The border is opened as STDL (`atarist-reminiscence`) does it in its top
mode, with nothing cycle-counted. `userfw_vbl` first forces 50 Hz
(`$FFFF820A` = 2) and starts Timer A in delay mode (/50, 100 ticks of
20.35 µs: line ~32). `ovsc_timer_a` stops it and, unless it is more than 4
ticks late or the video counter (`$FFFF8205/07/09`) has left the page's
start, writes 60 Hz, so the GLUE's test in lines 25-33 starts the picture
at line 34; then it waits (bounded) for Timer B, counting Display Enable
ends with its interrupt off, to see line 34 end, and writes 50 Hz again.
Whatever happened, it leaves Timer B running as a stopwatch (delay mode,
/64), which reads 84 at the next VBL if that VBL is on time.
`userfw_vbl`, at IPL 7 while it arms the timers, starts Timer A a tick
and a quarter sooner for each tick the VBL is late (up to 12), and the
ISR's 4 ticks are counted from that (`UFW_OVSC_TACNT`). Every close of
the border (OVERSCAN off, the exit) ends with `shifter_reseed`, a moment
of high resolution after a VBL, which resets the Shifter's plane phase
in case a sync change left it rotated.
229 rows are fetched, lines 34-262; row 0 shows the border colour, so the
picture is rows 3-226 of the 228 shown. A late frame is an ordinary one,
row 0 at line 63. Pages: `UFW8_PAGE_A` (`$78000`) and `UFW4_PAGE_B`
(`$81000`), `$9000` each, both counted as a page start by the ISR. Boot
saves `$FFFF820A` (`UFW_SYNC_SAVE`); switching back to 16 colours and the
exit put it back, and the former turns Timer A off. The base's LOW byte is
only written where `_VDO` says there is one (`clear_base_low`). It works
on a real Mega STE, switched on mid-game. Before the stopwatch, IPL 7 and
the reseed went in, the same switch left that machine's screen black, while
Hatari showed nothing wrong. How it fares on a real ST and STE is still to
be seen.

### IKBD pipeline (keyboard + joystick input)

`userfw.s` owns the Atari ST IKBD ACIA at `$FFFFFC00`/`02` end-to-end,
replacing TOS's handlers so the m68k VBL loop runs interrupt-free apart from
the two IRQs the app actually needs:

1. **m68k boot stubs 5 IRQ vectors** — HBL (`$68`), Timer-A (`$134`),
   Timer-B (`$120`), Timer-C (`$114`) and Timer-D (`$110`) all point at a
   1-instruction `userfw_dummy_irq` (just `rte`). Timers A and B are
   stopped and every MFP source is disabled+masked at IERA/IERB; HBL is masked by
   SR=$2300 (IPL=3 blocks IPL≤3). Overscan is the exception: Timer A gets
   `ovsc_timer_a`, enabled at IERA/IMRA bit 5, and Timer B counts lines for
   it with its interrupt left off. So is an Xpad provider (see "Xpad"):
   TOS's Timer C and serial interrupts stay on for it.
2. **The ACIA vector (`$118`) gets a real handler**, `userfw_acia_irq`,
   enabled at IERB/IMRB bit 6. It reads each IKBD byte the instant it
   arrives and forwards it to the RP with a cart-bus read at
   `IKBD_WINDOW_BASE + byte` (`$FB8200..$FB82FF`, md-devops single-byte ABI).
   Interrupt-driven rather than polled inside the copy: the MC6850 has a
   one-byte receive buffer, and polling drops bytes, which desynchronises the
   multi-byte joystick packets. The MIDI ACIA shares the same MFP interrupt,
   so the handler drains it too (and discards it) or its level-asserted IRQ
   line would re-trigger forever. MFP is in auto-EOI mode (VR S=0), so the
   handler needs no in-service acknowledge; it saves only D0/A1, which makes
   it safe to fire in the middle of `FBDRV_INLINE`.
3. **m68k boot configures the IKBD** — `$12` (disable mouse reporting) →
   `$14` (joystick event reporting). The byte stream is then keyboard
   scancodes plus `$FE`/`$FF`/`$FD` joystick packets.
4. **RP captures via commemul** — the 1 KB ROM3 DMA ring (`commemul.{c,pio}`)
   records every read in `$FB0000`–`$FBFFFF`. The main loop drains it with
   `fb_pump_rom3()`, whose callback routes each sample to the IKBD demux,
   the Xpad receiver, the frame acknowledgement and the machine report.
5. **RP demux** (`ikbd_pump()`) classifies each raw byte: `$00..$7F` = key
   press, `$80..$F1` = key release (scancode = `byte & $7F`), `$FD/$FE/$FF` =
   joystick packet headers whose following state byte(s) are framed into
   `s_joy_state[]`. Only port 1 is reported by `ikbd_get_joystick()` (bit0 up,
   1 down, 2 left, 3 right, 7 fire) — with joystick reporting on, a mouse in
   port 0 reports as joystick 0 and its stationary quadrature pattern would
   otherwise latch a phantom direction forever. Port 0's fire bit is safe,
   though: with the mouse off it is the left mouse button, which
   `ikbd_get_left_mouse_button()` reports (the right button is port 1's fire,
   wired together with the joystick's). Apps drain key events via
   `ikbd_pop_key()`; scancode `$00` is suppressed.
6. **ESC** — `ikbd.c` can post `CART_CMD_BOOT_GEM` to the sentinel slot on an
   ESC press+release within 200 ms, but MD/MegaDrive turns that off
   (`ikbd_set_esc_auto_exit(false)`) because ESC toggles the emulator menu.
   Leaving to GEM is the menu's own **EXIT TO GEM** item, which calls
   `ikbd_request_boot_gem()`; the m68k VBL loop polls the sentinel each frame
   and exits cleanly. `ikbd_clear_command()` at the top of the main loop
   re-arms the slot to `CMD_NOP` every pass, so the exit item holds its
   request until the m68k has reported two more VBLs (at most 200 ms) —
   otherwise the next pass would clear it before the m68k looked.

### Sound pipeline (the PSG on the YM2149, the FM on DMA sound)

The Mega Drive's SN76489 and the ST's YM2149 are both three square-wave
voices plus noise, so the PSG is played by translating its registers, not by
streaming samples. After every emulated frame `md_sound_frame()`
(`md_sound.c`) reads the core's PSG state and publishes YM registers 0..10
at `CART_YM_REGS_OFFSET` ($FA4100, the template's audio buffer) as six
big-endian words, register N at byte N on the m68k side. Every VBL the m68k
writes them to the YM (`.ym_write` in `userfw.s`). No Timer-B, no samples, no
ST RAM.

- **Pitch**: YM period = PSG period × 4 MHz / PSG clock, in 16.16 fixed point
  (`SCALE_PAL` / `SCALE_NTSC`; the PSG clock is the master clock / 15).
- **Volume**: PSG attenuation (2 dB a step) to YM volume (~3 dB a step):
  `15 - (2a + 1) / 3`, 15 = off.
- **Noise**: the PSG's noise channel has no YM channel of its own, so it
  takes over the quietest of the three when it is louder than that
  channel's tone (sticking to the channel it had on a tie, to stop it
  hopping). White noise uses the YM's noise generator; periodic noise is
  played as a tone at 1/16th of the shift rate. A period of 0 or 1 on a
  tone channel (how games play samples, by volume writes far faster than
  once a frame) is left silent.
- **Mixer**: register 7 always has both port-direction bits set (`| $C0`),
  as TOS leaves them. The menu's **SOUND** setting, a paused game and the
  menu itself publish silence.
- The FM chip's registers, busy flag and timers A and B (`ym2612.c`, a
  replacement for upstream's) are what the bus talks to: games poll the
  timers to time their music drivers. Its sound is the next section's.

**FM (the YM2612).** Built in with `MD_FM` (`md_fm.h`, default 1) and
`FM_ENABLE` (`userfw.s`, default 1); either at 0 takes its half out, to
isolate it on hardware.

1. **The writes.** Every data write the bus gives `ym2612.c` also goes to
   `md_fm_write()` with its time in the frame (master clocks, from the
   68000's or the Z80's cycle count), and the frame's end to
   `md_fm_frame_end()`: one word each on a 512-entry lock-free queue to
   Core 1 (a full queue drops the write). The Z80's writes for a line come
   after the 68000's, so time can step back a little; such a write is
   applied at once.
2. **The synthesis**, on Core 1 (`md_fm.c`'s `core1_main`, launched by
   `md_fm_init()`): upstream's Genesis Plus GX core (`ym2612_fm.c`, altered:
   see its header), rendering at 25,033 Hz itself (MAME's freqbase, in
   fixed point), up to each write's time (time × the frame's samples /
   the frame's length), then the write. The DAC (`$2A`/`$2B`) replaces
   channel 6, so Sonic's drums and SEGA voice land where they were
   written. Its tables cost ~3.5 KB of RAM where upstream's were ~62 KB:
   the power table is its first row's shifts, the LFO pitch table is
   summed when used, the F-number table is a multiply, and the log-sine
   and power rows come from `tools/gen_ym2612_tables.py`
   (`ym2612_fm_tables.h`, committed; rerun it only if they change). The
   render loop (`ym2612_fm_update`, ~5.6 KB) runs from RAM, its channels
   in loops so each forced-inline helper is inlined once (unrolled, as
   upstream had it, it was 17 KB). The file is built at the global `-Os`.
3. **The FIFO.** Each sample, the six channels' sum >> `MD_FM_SHIFT` (7)
   clipped to signed 8 bits, goes into a 2 KB FIFO at
   `CART_AUDIO_FIFO_OFFSET` (`$FA7B00`, under the framebuffer), byte k at
   RP byte k ^ 1; the index of the next is at `CART_AUDIO_PROD_OFFSET`
   (`$FA401C`). The m68k reports the index of its next, / 8, at
   `CART_AUDIO_ACK_WINDOW` (`$FB8E00` + it), every VBL (`md_fm_consumed()`).
   A sample with no room is dropped, which is what happens on a machine
   with no DMA sound.
4. **The rate.** A frame is given its console's worth of samples (~502
   PAL, ~417 NTSC), steered to keep the FIFO at `MD_FM_FILL_TARGET` (1024,
   two VBLs): the fill averaged over ~16 frames (the m68k's index reaches
   Core 1 up to a frame late, so one reading can be ~500 out, and steering
   by it wobbled the tempo by ±14%), gain 1/8, between 7/8 and twice the
   console's worth. Stretching a frame slows the tempo, never the pitch,
   so a slow emulation keeps its music in step with the game. After a
   pause (the menu) the FIFO is empty, and is primed with silence rather
   than filled by slowing the music. In Hatari it holds at 499–502 a
   frame, the FIFO never empty.
5. **The m68k** (`userfw.s`): boot reads `_SND` (bit 1, 8-bit DMA) in its
   jar walk and reports it as bit 0 of the machine report; it then clears
   `SND_RING` (4 KB at `$6E000`, under main.s's desktop stack), sets the
   DMA's start and end to it once, 8-bit mono at 25 kHz, and starts it
   looping, its FIFO index taken from the RP's so nothing stale plays.
   Every VBL `snd_refill` (from `userfw_vbl`, so in every loop) reads where
   the DMA is (the counter's middle and low bytes, until the middle holds
   still), tops the ring up to `SND_LEAD` (768) bytes ahead of it from the
   FIFO, in runs that end where either wraps, two longs at a time
   (~0.4 ms on a 68000), with silence for what the FIFO is short of, and
   reports its index. If the DMA has overtaken it, it starts again from
   where the DMA is. No interrupt and no timer, so overscan keeps Timer A,
   and the DMA registers are never rewritten while it plays (the race
   MD/DOOM met re-pointing them). The exit stops the DMA.
6. **The menu.** **FM SOUND** (ON by default) is listed where the m68k
   reports DMA sound; off, or SOUND off, Core 1 keeps the chip running and
   writes silence (`md_fm_set_mute()`), so the music picks up where it is.
   `load_game()` stops Core 1 (`multicore_reset_core1()`) while it programs
   flash, as it runs partly from flash, and starts it again after; the
   chip is reset (`md_fm_reset()`, the console's clocks) at a cartridge's
   start and at RESET GAME.

What it costs: ~15 KB of flash (a debug build has under 1 KB left), ~14.5
KB of RAM (the heap window is ~18.8 KB now), and Core 1's time, which is
not yet measured on hardware (about a tenth of it, by count). The PSG
stays on the YM2149, mixed with the DMA by the machine; their balance is
untested on hardware.

**TT speaker.** On a TT only, the menu has a **TT SPEAKER** setting (OFF, the
default, or ON) for the TT's internal speaker, as MD/Lynx and MD/Speccy have.
**Setting bit 6 of the YM's port A switches it off**; TOS leaves the bit
clear, with the speaker on. That is the SidecarTridge Booster's polarity
(`rp2-booster-bootloader`, `term/atarist/src/main.s`), confirmed on a real
TT by MD/Lynx. Hatari doesn't emulate the speaker, so only hardware can tell.

- `userfw.s` finds a TT from `_MCH` (high word 2) in its boot jar walk and
  reports it as bit 1 of the machine report, sent every VBL by the VBL
  handler at `SNDCAP_WINDOW_BASE + caps` (`$FB8600..FF`) — which is also
  the RP's VBL tick (`fb_vbl_count()`). The other bits: 0, DMA sound (the
  FM is played); 2, a Falcon (`_VDO` 3); 3–5, the screen now (`fb_display_mode()`: `FB_MODE_16`, `_TT`,
  `_FALCON_VGA`, `_FALCON_RGB`, `_OVERSCAN`); 6, 256 colours possible; 7,
  overscan possible.
- `ui_shown()` decides which items are listed: TT SPEAKER on a TT,
  OVERSCAN where overscan is possible, DITHER where 256 colours are not.
  `ui_item_count()` / `sel_to_item()` map selections to the items shown.
- The RP writes the setting every pass of the main loop
  (`publish_settings()`) to `CART_SPEAKER_OFFSET` (`$FA4010`,
  `SHARED_VARIABLES` slot 0); zero, as the erased region starts, is off. The
  m68k's loop (`spk_update`) read-modify-writes port A at IPL 7 on a TT when
  the value changes (the other bits are the floppy selects, printer strobe,
  RTS/DTR and LAN select). Boot saves port A; the exit to GEM puts bit 6
  back.

### Atari ST side (`target/atarist/`)
- `src/main.s` — m68k cartridge header + boot dispatcher. Lives at `$FA0000` (ROM4 cartridge region), ending at most at `$FA0800` (~100 bytes left). Two ways in. **At boot**, `pre_auto` (CA_INIT bit 27) runs in supervisor mode, says it can be skipped with Shift (held, either one, it boots GEM instead, as the template's boot does), copies `start_rom_code` below ST screen memory, jumps there, checks resolution ( copies `start_rom_code` below ST screen memory, jumps there, checks resolution (high res, and TT high, whose mono monitor cannot show low res, fall to GEM with a warning; anything else is switched to low res with `Setscreen`, including a TT's or a Falcon's own modes, which they can start in from NVRAM. `get_rez_checked` asks a Falcon `VsetMode`, since TOS 4's `Getrez` reports a native 640x480 mode as 2), then **`jmp USERFW` directly**, D7 = 0. **From the desktop**, the cartridge's program `MEGADRIV.TOS` (CA_RUN `cart_run`, on drive c when it is installed there) starts it after the AUTO folder, which is what lets an Xpad provider be found. TOS starts it as a process ((sp) a return address of 0, 4(sp) the basepage); `cart_run` goes to supervisor mode and checks that `DESK_LOW`..`DESK_TOP` (`$6E000`..`$80000`: the FM's ring, its stack, the 16-colour pages and userfw's state) is the program's own (512 KB at least; the basepage's TPA starting at the program, below `DESK_LOW`, and reaching `DESK_TOP` + 256 or TOS's screen), and refuses a mono screen, each with a message and a key to end; it then runs on its own stack at `DESK_STACK` (`$70000`; GEMDOS's is the top of the TPA), saves the resolution (a Falcon's `VsetMode` too) and the palettes (ST, and TT or Falcon), switches to low res, and calls USERFW with D7 = the TPA's end less 256, which userfw keeps (`UFW_FREE_TOP`) as the limit for 256 colours' and overscan's pages. When userfw returns (EXIT TO GEM), it puts the resolution and the palettes back, turns the mouse on again (`Ikbdws` `$08`, as userfw left joystick reporting on), and ends with `Pterm0`. The old `check_commands` / `rom_function` indirection is still defined (for apps that want CMD_START-style handoff from the RP) but unused.
- **No Atari RAM**: the cartridge code deliberately uses none of the ST's RAM (no `.bss`, no heap). Its few variables live in the unused 768-byte tail of screen page A (`$77D00..$77FFF`: the shifter shows 32,000 bytes of each 32 KB page and the copy writes no more; in 256 colours and overscan page A is elsewhere); the vector/MFP save area (`UFW_SAVE`) is among them. Don't borrow a TOS variable for scratch: the VBL flag once lived in `_dskbufp`'s high word, and an exit from the 256-colour loop left TOS's disk buffer pointing at `$FFFFxxxx`. The FM's DMA ring is the 4 KB at `$6E000`. Adding naive BSS to `userfw.s` will silently corrupt system variables. The cart code itself is **read-only** from the m68k — writes bus-error. Key live registers across the VBL loop: A5 = FB destination (predec target for `FBDRV_INLINE`), A6 = FB source, A7 = SP (kept out of MOVEM so IRQs stay safe). D0-D7 / A1-A4 are scratch and are clobbered by the MOVEM macro. The VBL handler (`userfw_vbl`) does the per-VBL work — the YM registers, the machine report, the Xpad, and the palette of a page just flipped to — so it runs whichever loop is going.
- **A 68020 or later** (a TT): boot turns the data cache off (`CACR` `$0809` on a 68020/30: instruction cache on, both cleared; both off on a 68040/60, written back first), so a cached read can never hide a new frame counter from the loop; the exit puts `CACR` back. TOS 3.06 already maps the cartridge cache-inhibited, but nothing promises that of every TOS.
- `src/userfw.s` — **the primary extension point for app-specific m68k code.** `src/userfw.ld` places `main.s` at offset `0x0000` (≤ 2 KB) and `userfw.s` at offset `0x0800` (code + the inline `FBDRV_INLINE` expansion). Total cart code ≤ 16 KB (`CARTRIDGE_CODE_SIZE`); the current build is ~11.0 KB. `main.s` exposes the userfw entry as `USERFW equ (ROM4_ADDR + $800)`. MD/MegaDrive's `userfw.s` runs the YM writes + machine report + frame copy/flip/acknowledge + interrupt-driven IKBD VBL loop (or, in 256 colours and overscan, the row-streaming `.loop8`) and exits on the RP's `CMD_BOOT_GEM`.
- Adding more m68k modules: add a new `.text_<name>` section in `userfw.ld`, mirror the offset with an `equ (ROM4_ADDR + $????)` in `main.s`, and add the `.o` target to `target/atarist/Makefile`.
- Built via `stcmd make release` (m68k assembler in Docker). A 64 KB padded copy of the BOOT.BIN is then converted to `target_firmware.h` for inclusion in the RP build.

### Shared 64 KB cartridge region
The Atari ST sees a 64 KB window at `$FA0000`–`$FAFFFF` (mirrored RP-side at `0x20030000`). This is the **single source of truth** for any cross-target data layout — both sides derive every offset symbolically from constants in `rp/src/include/cart_shared.h` (RP-side) and `target/atarist/src/main.s` / `userfw.s` (m68k side). **Apps must never hard-code an address inside this region** — always reference the named offset/symbol.

| Offset | Symbol | Size | Purpose |
| --- | --- | --- | --- |
| `$FA0000` | cartridge image | 16 KB | m68k header + main.s (≤ 2 KB) + userfw.s at `$800` (code + the inline `FBDRV_INLINE` expansion). Read-only from m68k. |
| `$FA4000` | `CMD_MAGIC_SENTINEL_ADDR` | 4 B | RP→m68k command word (`CMD_NOP`, `CMD_RESET`, `CMD_BOOT_GEM`, `CMD_START`). |
| `$FA4004` | (reserved) | 8 B | Former RANDOM_TOKEN / RANDOM_TOKEN_SEED slots from the TPROTOCOL handshake; unused since that handshake was removed. |
| `$FA400C` | `FB_FRAME_COUNTER_ADDR` | 4 B | Bumped by the RP last when it publishes a frame; the m68k copies only when it changes. |
| `$FA4010` | `SHARED_VARIABLES` | 240 B | 60 × 4 B indexed slots. **Not free: slot 0 is the TT speaker word (`CART_SPEAKER_OFFSET` / `SPEAKER_ADDR`), slot 1 the OVERSCAN word (`CART_OVERSCAN_OFFSET` / `OVERSCAN_ADDR`, `$FA4016`: 0 = off, 1 = on; `$FA4014`, before it, is unused), slot 2 the frame format and rows ready (`CART_FRAME_FORMAT_OFFSET` / `FRAME_FORMAT_ADDR` `$FA4018`, `CART_ROWS_READY_OFFSET` / `ROWS_READY_ADDR` `$FA401A`), slot 3 the FM FIFO's write index (`CART_AUDIO_PROD_OFFSET` / `AUDIO_PROD_ADDR`, `$FA401C`, a word), and slots 12–19 the palette below.** The other 48 slots are free for apps. |
| `$FA4040` | `PALETTE` (`CART_PALETTE_OFFSET` / `PALETTE_ADDR`) | 32 B | The published frame's 16 ST colour words, inside `SHARED_VARIABLES` slots 12–19. The m68k latches them with the frame and applies them at the VBL that shows it. |
| `$FA4100` | `YM_REGS_ADDR` (`CART_YM_REGS_OFFSET`) | 1024 B | YM2149 registers 0..10, written to the YM by the m68k every VBL; 12 bytes used, the rest of the template's audio buffer is spare but for the palette below. |
| `$FA4300` | `PAL8_ADDR` (`CART_PAL8_OFFSET`) | 256 B | A 256-colour frame's 64 colours: TT words or Falcon longs. |
| `$FA4500` | `APP_FREE_ADDR` | ~13.5 KB | Contiguous arena, ends at the FM FIFO. The ST never reads it, so the RP overlays it with the `CART_APP_FREE` linker region and parks buffers there (`__cart_app_free`) — see "Memory layout". |
| `$FA7B00` | `AUDIO_FIFO_ADDR` (`CART_AUDIO_FIFO_OFFSET`) | 2048 B | The FM's samples, signed 8-bit at 25,033 Hz, for the m68k to copy into its DMA ring (see "FM"). |
| `$FA8300` | `FRAMEBUFFER_ADDR` | 32000 B | 320×200×4bpp framebuffer, in the m68k's chunk order; in 256 colours, a ring of 133 six-plane rows. Top of the region so an overrun walks off the end of the 64 KB window instead of corrupting the metadata block. |

The ROM3 windows the m68k reports through (`$FB0000+`, read, never written):

| Window | Carries |
| --- | --- |
| `$FB8200` + byte | Each IKBD byte as it arrives. |
| `$FB8400` + counter low byte | Frame acknowledgement: the frame is copied and the framebuffer is the RP's again. |
| `$FB8600` + caps | The machine report, every VBL (bit 0: DMA sound; 1: a TT; 2: a Falcon; 3–5: the screen mode; 6: 256 colours possible; 7: overscan possible); also the RP's VBL tick. |
| `$FB8800` / `$FB8A00` + byte | Xpad pad 0's buttons, high byte then low (only with a provider, and `XPAD_ENABLE`). |
| `$FB8C00` + rows low byte | 256 colours and overscan: the rows of the frame copied so far, whose ring slots are the RP's again. |
| `$FB8E00` + index / 8 | With DMA sound, every VBL: the m68k's next sample in the FM FIFO. |

### RP2040 side (`rp/src/`)
- `main.c` — only sets clock/voltage, calls `gconfig_init` (global config) then `aconfig_init` (per-app config), and hands off to `emul_start()`. If config init fails it jumps to the **Booster** app via `reset_jump_to_booster()` to bootstrap. **Don't add features to `main.c`** — put them in `emul.c` or a new module.
- `emul.c` / `emul.h` — the application's entry point: erase + copy firmware to RAM, init IKBD and Xpad receivers, romemul, commemul and the framebuffer hand-off, mount SD, configure SELECT, `megadrive_init()`, then loop `{ikbd_clear_command(); fb_pump_rom3(); ikbd_pump(); drain key events → megadrive_handle_key(); megadrive_poll();}`. A `cart_check()` canary logs (debug builds) if anything writes over the start of the cartridge image.
- `megadrive.c` / `megadrive.h` — **the Mega Drive front-end and the app's primary source file.** Cartridge list and loader, the menu with its About and Help pages, input mapping, frame pacing and `run_frame()`. See "Mega Drive emulator" below.
- `md_video.c` / `md_video.h` — the frame's 16 colours and their dither, or its 64 pens; the per-line conversion (`md_video_line()`, RAM-resident) in either mode, with the overlay drawn onto the row's pens; and the frame's end (`md_video_frame_end()`), which publishes it.
- `md_c2p_asm.S` — `md_c2p(dst, src, src_end)`, the Thumb chunky-to-planar worker (from MD/Lynx's `fb_c2p_half`), in `.time_critical` RAM.
- `md_draw.c` / `md_draw.h` — `md_draw_put_row()`, a converted 16-colour line into the cart framebuffer's chunk-reversed layout, and the overlay drawing onto one row of pens at a time (`md_draw_target()`): fill, text (8×8 `font8x8.h`, instantiated here only) and upward text for the menu.
- `md_sound.c` / `md_sound.h` — the PSG → YM2149 register translation.
- `md_fm.c` / `md_fm.h` — the YM2612's FM sound on Core 1: the write queue, the synthesis driven from it, the FIFO the m68k plays from and its rate (see "FM" under the sound pipeline).
- `fb.c` / `fb.h` — the frame hand-off: `fb_frame_acquire()`, `fb_frame_publish()`, the 256-colour row stream (`fb_stream_*()`), the acknowledgement and VBL counters, and `fb_pump_rom3()`, which drains the ROM3 ring through `fb_rom3_dispatch` to the IKBD demux, the Xpad receiver, the acknowledgements and the machine report.
- `gwenesis/` — **the vendored Gwenesis core** (GPLv3), from [xrip/pico-megadrive](https://github.com/xrip/pico-megadrive). The front-end drives it through `load_cartridge()`, `power_on()`, `reset_emulation()`, `m68k_run()`, `z80_run()`, `gwenesis_vdp_render_line()` and `gwenesis_io_get_buttons()`, and owns the variables upstream's `main.c` defined (`system_clock`, `scan_line`, `frame_counter`, `audio_enabled`, `sn76489_enabled`). The VDP calls back into `md_cram_changed()` on every CRAM write.
- `romemul.c` / `romemul.pio` — PIO programs and the runtime that emulates the cartridge ROM/RAM bus to the Atari (driven by `READ_*` / `WRITE_*` GPIOs defined in `include/constants.h`).
- `commemul.c` / `commemul.pio` — **ROM3 cart-bus capture ring.** `commemul_init()` starts a PIO+DMA chain that records every ROM3 read into a 1 KB ring (512 samples) parked in the cart-region hole, with no CPU/IRQ involvement. The main loop drains it via `commemul_poll(callback)`; each captured 16-bit sample is the cart-bus address that was read (high byte the window, low byte the payload).
- `gconfig.c` / `aconfig.c` — global vs per-app configuration stored in dedicated flash sectors, on top of `settings/` (a key-value store). The global-config defaults in `gconfig.c` mirror the Booster app and include WiFi parameters even though this app does not bring up networking — **do not trim them**.
- `sdcard.c`, `hw_config.c` — FatFs over SPI/SDIO via the bundled `fatfs-sdk`.
- `select.c`, `reset.c` — SELECT-button handling, soft reset/jump-to-booster.
- `xpadin.c` / `xpadin.h` — receiver for the m68k's per-VBL Xpad controller report (see "Xpad" below).
- `ikbd.c` / `ikbd.h` — IKBD keyboard ingest + demux (see "IKBD pipeline").

### Memory layout (`rp/src/memmap_rp.ld`)
The RP2040's 2 MB flash is sliced into named regions, and code is responsible for not stomping on them:

| Region | Origin | Length | Purpose |
| --- | --- | --- | --- |
| `FLASH` | `0x10000000` | 512 K | App code (~478 K used in a release build, ~511 K in a debug one) |
| `ROM_TEMP` | `0x10080000` | 640 K | The loaded Mega Drive cartridge, byte-swapped |
| `BOOSTER_APP_FLASH` | `0x10120000` | 768 K | Reserved for the Booster app (do not write from this app) |
| `CONFIG_FLASH` | `0x101E0000` | 120 K | 30 sectors of per-app config |
| `GLOBAL_LOOKUP_FLASH` | `0x101FE000` | 4 K | UUID → config-sector lookup |
| `GLOBAL_CONFIG_FLASH` | `0x101FF000` | 4 K | Global config |
| `RAM` | `0x20000000` | 192 K | Normal RAM |
| `ROM_IN_RAM` | `0x20030000` | 64 K | The shared cartridge region the m68k reads |
| `CART_APP_FREE` | `0x20034800` | 13,056 B | Overlay on the unused hole inside `ROM_IN_RAM` |

**Flash is the binding constraint.** `FLASH` + `ROM_TEMP` must stay below
`BOOSTER_APP_FLASH` at `0x10120000` (1,152 KB in all), and every KB of code
is a KB less of cartridge. `ROM_TEMP_SIZE_BYTES` in `constants.h` mirrors the
window's length, and `emu/shim/constants.h` the window itself — keep all
three in step. A release build leaves ~34 KB of `FLASH` free, a debug
build (with its `DPRINTF` strings) under 1 KB: the FM took ~15 KB, so a
debug build has room for little more. The trade worth knowing about: a
512 KB window would make room for the 68000 core at `-O2` (+65 KB), at the
cost of every cartridge between 512 and 640 KB.

**RAM.** The emulated console's memory is all static: the 68000's 64 KB
(`M68K_RAM`), the VDP's 64 KB (`VRAM`), the Z80's 8 KB (`ZRAM`), ~5.5 KB of
68000 state. The heap window (`__bss_end__` .. `__StackLimit` in
`rp/build-*/rp.elf.map`) is ~18.8 KB (~33 KB before the FM) and is FatFs's,
newlib's and the settings code's (two 4 KB buffers at boot). There is no
RP-side framebuffer: lines go straight into the shared region.

- **`CART_APP_FREE`** overlays 13,056 bytes of the hole between
  `CART_APP_FREE_OFFSET` (`$4500`) and `CART_AUDIO_FIFO_OFFSET` (`$7B00`,
  the FM's FIFO under the framebuffer), from `$4800`,
  inside the shared region — ordinary SRAM that neither the ST nor the
  framebuffer path reads. Buffers tagged `__cart_app_free("name")`
  (`cart_shared.h`) live there: the commemul ring (1 KB), the cartridge list
  (8.5 KB) and `md_video`'s dither cache (2 KB); 11,776 bytes in all. It is
  `NOLOAD`, so only park things first touched after `emul_start()` has
  called `ERASE_FIRMWARE_IN_RAM()`. `emul_start()` re-checks the window
  against `cart_shared.h` at boot, and the linker script asserts the section
  starts on `ORIGIN`.
- While a cartridge loads, the 68000's RAM is the staging buffer for the
  SD → flash copy (it is cleared by `load_cartridge()` afterwards).

The build assumes Core 0 owns flash writes (`PICO_FLASH_ASSUME_CORE0_SAFE=1`). **Core 1 runs the FM synthesis** (`md_fm.c`, with `MD_FM`), partly from flash, so `load_game()` stops it (`md_fm_stop()`, `multicore_reset_core1()`) while a cartridge is programmed and starts it again after; with that, programming flash needs only interrupts off. The settings code writes flash only at boot, before Core 1 starts. Its stack is the SDK's, in `SCRATCH_X`.

Core 0 runs at **400 MHz at `VREG_VOLTAGE_1_30`** (`RP2040_CLOCK_FREQ_KHZ` in `constants.h`); the cart-bus PIO programs keep their proven 225 MHz cycle timing via the `SAMPLE_DIV_FREQ` clock divider, and the QSPI flash divider is raised to /4 (`PICO_FLASH_SPI_CLKDIV=4`, set on the SDK's `bs2_default` boot-stage-2 target) so flash SCK stays at 100 MHz. If a board fails to boot at 400 MHz (silicon lottery), step down: 360000 @ `VREG_VOLTAGE_1_25`, then 300000 @ `VREG_VOLTAGE_1_15`, then 225000 @ `VREG_VOLTAGE_1_10` (a /2 flash divider is only safe at 225).

### Mega Drive emulator (`rp/src/megadrive.c`, `rp/src/gwenesis/`)

**Cartridge storage.** A cartridge is up to 640 KB, far more than RAM, so the
selected image is programmed into the `ROM_TEMP` flash window and the core
reads it in place over XIP. The core wants the ROM as little-endian 16-bit
words (`FETCH16ROM`), so `flash_cartridge()` byte-swaps each 32 KB chunk on
its way from SD to flash, and de-interleaves an `.smd` dump's 16 KB blocks
(odd bytes first, then even) after skipping its 512-byte header. A file
with another extension is treated as one too if it is 512 bytes over a
multiple of 16 KB and its header has `$AA $BB` at bytes 8–9. Flash is erased and programmed with interrupts off;
the ST keeps showing `LOADING` meanwhile. The cartridge is read through the
16 KB XIP cache, which the 68000 core's own code shares — a likely limit on
speed, worth watching in the timings.

**Region.** `set_region()` reads the header's region codes, preferring
Europe, then the USA, then Japan. A cartridge that runs on a European console
gets a PAL console (`io_reg[0]` bit 6): 50 Hz, 313 lines, the PAL PSG clock.
Otherwise NTSC: 60 Hz, 262 lines. `s_frame_us` is the console's own frame
time (20,056 µs PAL, 16,688 µs NTSC).

**Frame pacing.** `play()` emulates the frame that is due by the clock
(`s_due`). It draws it only when `fb_frame_acquire()` says the framebuffer is
free, and otherwise emulates it undrawn, so the game keeps its speed while
the ST shows what it can. When the framebuffer comes free early, the next
frame is started up to one frame ahead of time so a drawn frame is ready as
soon as possible. More than four frames behind (a slow stretch, or after the
menu), the debt is dropped and the game slows down rather than racing.

**Display path.** `md_video_frame_begin()` asks `fb_display_mode()` which
screen the m68k has, chooses the frame's palette (16 colours) or pens (256,
see "256 colours" above) and returns the first VDP line shown: `(active -
rows) / 2`, where rows is `md_video_rows()`: 200 for 16 colours and a
Falcon RGB/TV screen, 224 otherwise. So 12 of 224 lines are cropped in 16
colours, none in 256 on a TT or in overscan. Lines narrower than 320 (H32)
are centred with the backdrop colour either side. The rest of this section
is the 16-colour path, overscan's too; 256 colours needs neither the choice
nor the dither.

- **Choosing 16 colours.** Every CRAM colour is weighted by how many
  pixels used it (sampled every 4th pixel per line into a 64-bin
  histogram) over the frames drawn lately, with the backdrop always in:
  each drawn frame adds its counts to a running total and takes 1/8 of it
  away (`HIST_SHIFT`), so it averages about 8 frames. From the last frame
  alone the palette followed animations: Sonic's turning rings moved the
  light brown of Green Hill's checkered ground from pen to pen, about one
  frame in ten at 25 or 50 fps; averaged, none. A sprite's
  pixel (the VDP sets `PIXATTR_SPRITE` in the line buffer) counts
  `SPRITE_WEIGHT` (4) times: measured against the exact colours, that
  cuts the error on a character such as Sonic by 10–55% (most where it is
  large), for a frame as a whole at most ~20% further off (closer, in
  Green Hill). ×8 gets Sonic
  nearly exact but costs the scenery up to 80% where a sprite is large;
  below ×4 the hysteresis mostly keeps the old palette. If 16 or fewer
  distinct colours remain they are used exactly; otherwise a weighted
  farthest-point pick spreads the 16 over them. The old palette is kept
  (hysteresis) unless the new one is clearly better (`e_old <= e_new +
  e_new/8 + 4`), slots keep their colours from frame to frame, and the
  backdrop is pen 0 (so it is the ST border too). Without that the palette
  churns as a game scrolls and the picture flickers.
- **Mapping and dither.** Each CRAM entry maps to a pair of pens and a mix
  (`dither_pens()`): the nearest four palette colours are tried in pairs at
  1/4, 2/4 and 3/4 through a 2×2 Bayer pattern, and a mix is used only if it
  beats the nearest solid colour by a margin. The result is cached per
  palette generation in `s_dither[512]` (keyed by the 9-bit colour) and
  expanded into four 64-entry lookup tables (`s_lut[row&1][x&1]`), rebuilt
  only for entries marked dirty — by a CRAM write (`md_cram_changed()`, so a
  mid-frame palette change shows from the next line) or a palette change.
  `DITHER OFF`, the default, maps every colour to its nearest pen: a
  dither of two distant pens shows as a coarse checkerboard at 320 pixels,
  worst on small sprites, where the nearest pen has about half the error.
- **Palette words** are 3-bit levels stretched to the STE's four bits (7 →
  15, the extra bit where the STE keeps it), which a plain ST reads as the
  same 3-bit level. Both machines show every Mega Drive colour exactly.

**Overlay.** `md_video_set_overlay(draw, y0, y1, recolour)` names the
function that draws it and the rows it covers. In 16 colours it borrows the
frame's darkest and lightest pens (`overlay_begin()`), so the picture
around it doesn't change; in 256 it gets pens 62 and 63 to itself when the
frame leaves them free. With `recolour` (the menu), a palette with no real
contrast (closer than `OVERLAY_MIN_CONTRAST`) has the two recoloured navy
and white. `md_video_overlay_pens()` says which pens they are. The menu
pauses the game and publishes silence: `show_menu()` re-renders the frozen
console picture every time it draws (`render_paused()`, the VDP from its
current state, so a raster effect part-way down the screen is lost while
paused) with the box drawn over it.

**Menu.** Laid out like a MiSTer OSD, as MD/Lynx's: a box 30 cells wide and
16 rows tall, centred, with a two-cell strip down its left edge carrying
MD/MEGADRIVE in inverse, turned to read upwards (`md_draw_text_up()`), and
▲/▼ on the strip when the list runs on past what is shown. One flat list,
settings on top and cartridges below: `sel_to_row()` is a plain
`+ ui_item_count()` offset, so the settings land in reverse declaration order
with EXIT TO GEM heading the list and the first item shown immediately
above the first cartridge, and it opens on that first cartridge. Items:
`UI_ITEM_TT_SPEAKER`, `OVERSCAN`, `FM SOUND` (`UI_ITEM_FM`), `SOUND`,
`DITHER`, `TIMINGS` (`UI_ITEM_PERF`), `RESET GAME`, `ABOUT`, `HELP`, `EXIT
TO GEM`, the first three and DITHER listed only where they apply
(`ui_shown()`). ABOUT and HELP
open a page in the same box (`s_page`), which any key or button closes;
HELP's is a table (`Help[]`) of each pad button, and the menu, against
its ST controls. Loading a cartridge or closing the menu
ignores the pad for `PAD_HOLDOFF_US` (200 ms), so the press that picked it
doesn't also act in the game.

**Controls.** The pad is `MD_*` bits in the core's `button_state` order (up,
down, left, right, B, C, A, Start), held active-low for the core by
`gwenesis_io_get_buttons()`.

| Atari ST | Mega Drive |
| --- | --- |
| Cursor keys, or joystick in port 1 | D-pad |
| Z, Control, Insert | A |
| X, Space, Alternate, joystick fire, right mouse button | B |
| C, either Shift, Clr/Home, left mouse button | C |
| Return, keypad Enter, P | Start |
| ESC | Toggle the menu |

Keys are latched as well as held (`s_key_latch`): a key pressed and let go
between two emulated frames still reaches the game for one frame.

An Xpad gamepad maps West or the left shoulder to A, South or North to B,
East or the right shoulder to C, Start to Start, and Select/Guide to the
menu. `pad_state()` ORs the ST joystick, the mouse buttons and the Xpad into
one pad, and `drive_menu_from_pad()` uses the same for menu navigation.

**Xpad.** [Xpad](https://github.com/neilrackett/atarist-xpad) is an open
standard for describing a modern gamepad to ST software: a provider publishes
a shared block and installs the `XPAD` cookie, and consumers poll it.
MD/MegaDrive implements the consumer half, built in with `XPAD_ENABLE` in
`userfw.s` (default 1; 0 takes the m68k half out, and the RP simply never
hears a report).

**A provider is an AUTO-folder program, so the pad only works when
MD/MegaDrive is started from the desktop** (`MEGADRIV.TOS` on the
cartridge's drive c, below): started from the cartridge at boot, before the
AUTO folder, it finds none. A provider must also keep running under it.
COMpad, the one in use (a serial adapter on Modem 1, the ST MFP's USART on
a Mega STE and a TT), reads its adapter through TOS's serial receive
interrupt, which fills the AUX buffer, and from TOS's 200 Hz Timer C, whose
handler calls `etv_timer` (`$400`), where the provider hooks in. So, with a
provider found, boot gives Timer C back to TOS through `userfw_timer_c`
and leaves on the MFP serial sources TOS had (`MFP_SERIAL_A` / `_B`: the
USART's four, RS-232 RI, CTS and DCD, and Timer C). `etv_timer` is not
called by hand: a handler there may end with TOS's own, which returns into
TOS's Timer C handler and `rte`s off its frame (MD/DOOM got 3 bombs that
way). `userfw_timer_c` drops to IPL 5 and jumps to TOS's handler: at the
MFP's 6, a couple of lines of it would hold off overscan's Timer A, which
has to land on its line; at 5 the MFP's other sources are taken inside it,
as STDL's top border does. Without a provider nothing of this runs. Checked
in Hatari with COMpad's own harness on the serial port (its `--test` and
`--cycle` patterns): reports arrive and keep changing, a game runs, in 16
colours, overscan (Timer A and Timer C together) and on a TT, and EXIT TO
GEM gets back to the desktop.

The block lives in ST RAM, so the consumer is split across both targets.
`userfw.s` walks the cookie jar at boot, validates the block the way
`xpad_valid()` does (magic, major version, and a pad area that fits inside
`hdr_size`), and precomputes the address of pad 0 in each of the two buffers
so the per-VBL path needs no multiply. Each VBL it reads pad 0 tear-free --
sample `seq` and `active`, copy, recheck both, since the provider bumps `seq`
before flipping `active` -- and forwards the button mask as two cart-bus
reads: the high byte at `XPAD_HI_WINDOW_BASE` (`$FB8800`) then the low byte at
`XPAD_LO_WINDOW_BASE` (`$FB8A00`). `xpadin.c` latches the high byte and
commits the pair only when the low byte lands, so a ring drain falling between
the two reads cannot tear the value. A slot reporting `type == 0` is skipped,
which is also what tells the RP to fall back.

**Where the ABI comes from.** `lib/xpad` is a submodule of
[atarist-xpad](https://github.com/neilrackett/atarist-xpad), pinned to a
commit, and it is the single source of truth for both halves of the port: the
RP compiles against its `src/xpad.h` (added to the include path in
`rp/src/CMakeLists.txt`) and `userfw.s` assembles against its `src/xpad.inc`,
which upstream generates from that same header with a staleness check in its
own build.

`stcmd` runs `docker run -v $ST_WORKING_FOLDER:/tmp`, mounting **only**
`target/atarist`, so `lib/xpad` at the repository root is invisible to vasm
inside the container. `target/atarist/build.sh` therefore copies `xpad.inc`
into `src/inc/` before invoking the m68k make. That copy is a build artifact,
regenerated every build and gitignored. If the submodule is missing, the
build fails with a message telling you to run `git submodule update --init
--recursive`.

`XPAD_COOKIE` (the jar tag a discovery walk matches) and `XPAD_MAGIC` (the
sentinel inside the block) hold the same value today but are deliberately
separate constants and are not promised to stay equal. Match each with its
own name; `userfw.s` does. Only bits 0..15 of the mask are carried over the
cart bus. `xpadin_get()` reports absence after 250 ms without a report. Pad 0
is the only slot read.

**SD card layout.** Cartridges live in the folder named by the per-app config
key `ACONFIG_PARAM_FOLDER`, default `/megadrive` — editable from Booster
without recompiling, and created at boot if missing. `.bin`, `.md`, `.gen` and
`.smd` are listed, sorted by name, up to `MAX_GAMES` (128); files over the
window, names of 64 characters or more, and dot files are skipped.

**Gwenesis changes.** Each altered file says so at its top; the changes:
- `m68kcpu.c` / `m68kcpu.h` / `m68kops.h`: the compact opcode table (see
  "Build gotchas"), no `Ofast` pragma, `m68k_end_frame()` to carry the
  cycle count over a frame boundary.
- `gwenesis_vdp_mem.c`: CRAM writes call `md_cram_changed()`; no console
  output in the emulation loop. `gwenesis_vdp_gfx.c`: every line renders
  into the one line buffer `md_video` hands it
  (`gwenesis_vdp_set_buffer()`).
- `ym2612.c` / `ym2612.h` and `gwenesis_sn76489.c` / `.h`: replaced, and
  this project's own: the FM chip's registers and timers, and the PSG as
  register state only, which `md_sound.c` reads. The entry points keep
  Gwenesis's names, so the bus, VDP and Z80 glue are unchanged.
- `ym2612_fm.c` / `ym2612_fm.h`: upstream's `ym2612.c` (Genesis Plus GX's
  synthesis), altered to be driven from Core 1 by `md_fm.c` alongside the
  register model: its own entry points, any output rate in fixed point,
  ~3.5 KB of tables (`ym2612_fm_tables.h` from
  `tools/gen_ym2612_tables.py`), the render loop in RAM with its channels
  looped, and no table generation, save states or CPU sync.
- `gwenesis_bus.c`, `gwenesis_io.c`, `z80inst.c`: save states and console
  output gone; `<stdbool.h>` where a display header used to bring it in.
- `M68K_RAM`, `ZRAM`, `VRAM` and `SAT_CACHE` are `aligned(4)`. The core
  reads them as 16- and 32-bit words, the Cortex-M0+ faults on an
  unaligned access, and a byte array can be linked at an odd address.
  EmuMD can't show this, since the host doesn't fault. A byte array the
  core casts to a wider type needs the same.

### App identity
`CURRENT_APP_UUID_KEY` (set from the `APP_UUID_KEY` env var at CMake time, with a placeholder default) is the app's UUID4. It must match the `uuid` field in `desc/app.json` and is used as the key into `GLOBAL_LOOKUP_FLASH` to find this app's config sector. Mismatch → app jumps to Booster.

## Editing guardrails

- **`rp/src/gwenesis/` is vendored upstream code** (GPLv3, with Musashi's and Marat Fayzullin's non-commercial terms on the CPU cores). Change it only when the port genuinely requires it, keep the `MD/MegaDrive: altered` note at the top of every file you touch, and tag each change with an `MD/MegaDrive:` comment explaining why. Leave `Z80.c` alone: its licence asks the author to be told of any change.
- **Never modify** `pico-sdk/`, `pico-extras/`, `fatfs-sdk/`, `lib/xpad/` or `emu/emumd/` — they are git submodules pinned to specific upstream revisions, and the build re-pins the first three on every run. To change FatFs configuration, edit `rp/src/ff/ffconf.h` (project-owned override); the include path is set up so this file wins over the submodule's default. For EmuMD or Xpad, change it upstream and update the submodule.
- Don't touch `main.c` for feature work — start in `emul.c`, or `megadrive.c` for anything the emulator front-end owns.
- Match the existing C style (clang-format config in `.clang-format`, clang-tidy in `.clang-tidy` — both wired up via CMake when the binaries are on `PATH`; the Gwenesis sources are exempt).

---

## Working style

These behavioral guidelines bias toward caution over speed. For trivial tasks, use judgment.

### 1. Think before coding

Before implementing:
- State your assumptions explicitly. If uncertain, ask.
- If multiple interpretations exist, present them — don't pick silently.
- If a simpler approach exists, say so. Push back when warranted.
- If something is unclear, stop. Name what's confusing. Ask.

### 2. Simplicity first

Minimum code that solves the problem. Nothing speculative.
- No features beyond what was asked.
- No abstractions for single-use code.
- No "flexibility" or "configurability" that wasn't requested.
- No error handling for impossible scenarios.
- If you write 200 lines and it could be 50, rewrite it.

Ask: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

### 3. Surgical changes

Touch only what you must. Clean up only your own mess.
- Don't "improve" adjacent code, comments, or formatting.
- Don't refactor things that aren't broken.
- Match existing style, even if you'd do it differently.
- If you notice unrelated dead code, mention it — don't delete it.
- When your changes orphan an import/variable/function, remove it. Don't remove pre-existing dead code unless asked.

The test: every changed line should trace directly to the user's request.

### 4. Goal-driven execution

Define success criteria. Loop until verified.
- "Add validation" → "Write tests for invalid inputs, then make them pass"
- "Fix the bug" → "Write a test that reproduces it, then make it pass"
- "Refactor X" → "Ensure tests pass before and after"

For multi-step tasks, state a brief plan with a verification check per step.

### 5. No AI attribution

Never add AI-tool attribution to commits, PR descriptions, code comments,
docs, or any other artifact. This means **no**:
- "Generated with Claude Code", "Co-authored by Claude", "Made with ChatGPT",
  or any similar phrasing.
- `Co-Authored-By: Claude …`, `Co-Authored-By: ChatGPT …`, or any other
  AI co-author trailer.
- "AI-assisted", "written with the help of an LLM", etc., as comments or
  changelog entries.

Write the message as the human author. Do not mention AI tools used to
produce the work.

### 6. Copyright headers

Always include the appropriate copyright notice at the top of every source file
that is created or modified in the following format, where `[AUTHOR_NAME]` is 
the name of the human author:

```c
/*
 * Copyright (C) 2026 [AUTHOR_NAME]
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

```
