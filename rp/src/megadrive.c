/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: megadrive.c
 * Description: Mega Drive emulator front-end for the SidecarTridge
 *              Multi-device. See megadrive.h.
 *
 * The emulation core under gwenesis/ is Gwenesis (bzhxx, GPLv3), with
 * the Musashi 68000 (Karl Stenerud) and Marat Fayzullin's Z80, vendored
 * via xrip's pico-megadrive. This file replaces pico-megadrive's
 * VGA/HDMI output, USB/NES/PS2 input, I2S audio and menu with the ST's
 * low-resolution screen, its keyboard, joystick and Xpad, its YM2149,
 * and an SD-card cartridge folder.
 *
 * Display: the VDP draws one line at a time and md_video converts each
 * one straight into the cartridge framebuffer -- 16 colours chosen per
 * frame, the rest dithered, or on a TT or a Falcon 256-colour screen
 * every colour exact -- so there is no frame buffer in RP RAM at all. A
 * frame is only drawn when the ST has finished copying the last one
 * (fb.h); the frames in between are emulated without drawing, which
 * keeps the game at full speed whatever the display manages. The menu is
 * drawn onto the rows as they go, over the paused game drawn again.
 *
 * Cartridges are far too big for RAM, so the selected image is
 * programmed into the ROM_TEMP flash window, byte-swapped into the
 * layout the core reads, and run from there.
 */

#include "megadrive.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <strings.h> /* strcasecmp */

#include "aconfig.h"
#include "cart_shared.h"
#include "constants.h"
#include "debug.h"
#include "fb.h"
#include "fb_font.h"
#include "ff.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "ikbd.h"
#include "md_draw.h"
#include "md_fm.h"
#include "md_sound.h"
#include "md_video.h"
#include "pico/stdlib.h"
#include "settings/settings.h"
#include "xpad.h"
#include "xpadin.h"

#include "gwenesis/bus/gwenesis_bus.h"
#include "gwenesis/cpus/M68K/m68k.h"
#include "gwenesis/io/gwenesis_io.h"
#include "gwenesis/sound/gwenesis_sn76489.h"
#include "gwenesis/sound/ym2612.h"
#include "gwenesis/sound/z80inst.h"
#include "gwenesis/vdp/gwenesis_vdp.h"

/* ====================== What the core expects of us ====================== */

int system_clock;
int scan_line;
int frame_counter;
int audio_enabled = 1;
bool sn76489_enabled = true;

extern unsigned char gwenesis_vdp_regs[];
extern unsigned short gwenesis_vdp_status;
extern int hint_pending;
extern int mode_pal;
extern int screen_width, screen_height;
extern int zclk;
extern unsigned short button_state[3];
extern unsigned char io_reg[16];
extern unsigned char M68K_RAM[];
void gwenesis_vdp_render_config(void);
void gwenesis_vdp_render_line(int line);

/* ============================ Configuration ============================== */

#define TEXT_COLS (MD_FB_W / MD_CELL_W)

/* Menu pens. Pen 0 is also the ST border, so black takes it. */
#define PEN_BG 0
#define PEN_TEXT 1
#define PEN_TITLE 2
#define PEN_DIM 4
#define PEN_PANEL 6

/* ST colour from 3-bit channels, with the STE's extra bit set to match
 * (7 -> 15) so white is white on both. */
#define ST3(c) ((c) | (((c) >> 2) << 3))
#define ST_RGB(r, g, b) ((uint16_t)((ST3(r) << 8) | (ST3(g) << 4) | ST3(b)))

static const uint16_t MenuPalette[16] = {
    ST_RGB(0, 0, 0), /*  0 black: background and border */
    ST_RGB(7, 7, 7), /*  1 white: text                  */
    ST_RGB(2, 7, 7), /*  2 cyan: titles                 */
    ST_RGB(0, 0, 0),
    ST_RGB(4, 4, 5), /*  4 grey: dim text               */
    ST_RGB(0, 0, 0),
    ST_RGB(0, 0, 2), /*  6 navy: panel fill             */
    ST_RGB(0, 0, 0), ST_RGB(0, 0, 0), ST_RGB(0, 0, 0), ST_RGB(0, 0, 0),
    ST_RGB(0, 0, 0), ST_RGB(0, 0, 0), ST_RGB(0, 0, 0), ST_RGB(0, 0, 0),
    ST_RGB(0, 0, 0),
};

/* Staging for the SD -> flash copy: the 68000's RAM, which is idle while
 * a cartridge loads and cleared by load_cartridge() afterwards. The
 * second half holds the raw chunk, the first the byte-swapped one. */
#define FLASH_CHUNK (32u * 1024u)
#define SMD_HEADER 512u
#define SMD_BLOCK (16u * 1024u)

#define MAX_GAMES 128

/* ST scancodes */
#define SC_ESC 0x01
#define SC_P 0x19
#define SC_RETURN 0x1C
#define SC_CTRL 0x1D
#define SC_LSHIFT 0x2A
#define SC_Z 0x2C
#define SC_X 0x2D
#define SC_C 0x2E
#define SC_RSHIFT 0x36
#define SC_ALT 0x38
#define SC_SPACE 0x39
#define SC_CLRHOME 0x47
#define SC_UP 0x48
#define SC_LEFT 0x4B
#define SC_RIGHT 0x4D
#define SC_DOWN 0x50
#define SC_INSERT 0x52
#define SC_ENTER 0x72 /* keypad */

/* Mega Drive pad, one bit a button, set when pressed. The bit numbers are
 * the ones the core's button_state uses (gwenesis_io.c reads them back as
 * the pad's TH-high and TH-low nibbles). */
#define MD_UP 0x01u
#define MD_DOWN 0x02u
#define MD_LEFT 0x04u
#define MD_RIGHT 0x08u
#define MD_B 0x10u
#define MD_C 0x20u
#define MD_A 0x40u
#define MD_START 0x80u

/* The pad is ignored this long after the menu closes, so the press that
 * picked a cartridge doesn't also act in the game. */
#define PAD_HOLDOFF_US 200000u

/* ================================ State =================================== */

struct game_entry {
  char name[64];
  uint32_t size;
};
static struct game_entry s_games[MAX_GAMES] __cart_app_free("games");
static int s_game_count;
static char s_folder[64] = "/megadrive";

static bool s_loaded;        /* a cartridge is in flash and running */
static bool s_pal;           /* the console the cartridge asked for */
static uint32_t s_frame_us;  /* one emulated frame, in real time */
static uint32_t s_due;       /* when the next frame is due */

static bool s_menu_active = true;
/* The pages an item opens in the menu's box, closed by any key. */
#define PAGE_NONE 0
#define PAGE_ABOUT 1
#define PAGE_HELP 2
static int s_page;           /* the page over the menu, if any */
static int s_selected;       /* >= 0 game, < 0 settings item */
static uint32_t s_menu_left_us;
static const char *s_loading_name; /* the cartridge draw_loading() shows */

static uint32_t s_sound = 1;
static uint32_t s_fm = 1;  /* the YM2612, where there is DMA sound to play it */
static uint32_t s_dither = 0;
static uint32_t s_show_perf;
static uint32_t s_tt_speaker;
static uint32_t s_overscan;  /* an ST's top border open, where it can be */

static uint8_t s_key_pad;   /* MD_* held on the keyboard */
static uint8_t s_key_latch; /* pressed since the last frame, even if let go */
static uint8_t s_pad;       /* what the game sees this frame */

/* Performance, sampled over one-second windows. */
static uint32_t s_perf_emu_us, s_perf_run_x10, s_perf_show_x10;

/* =========================== Small helpers =============================== */

/* Decimal, written into the END of `buf`; returns the first character.
 * The template keeps printf out of the image. */
static const char *fmt_uint(uint32_t n, char *buf, size_t buf_sz) {
  char *p = buf + buf_sz;
  *--p = '\0';
  if (n == 0) {
    *--p = '0';
  } else {
    while (n > 0) {
      *--p = (char)('0' + (n % 10));
      n /= 10;
    }
  }
  return p;
}

static void str_append(char *dst, size_t cap, const char *src) {
  size_t n = strlen(dst);
  while (n + 1 < cap && *src) dst[n++] = *src++;
  dst[n] = '\0';
}

static void append_x10(char *buf, size_t cap, uint32_t x10) {
  char d[12];
  str_append(buf, cap, fmt_uint(x10 / 10u, d, sizeof(d)));
  str_append(buf, cap, ".");
  str_append(buf, cap, fmt_uint(x10 % 10u, d, sizeof(d)));
}

static void text(int x, int y, uint8_t pen, const char *s) {
  md_draw_text(x, y, pen, s, FONT_ALIGN_LEFT);
}

static void text_centred_row(int row, uint8_t pen, const char *s) {
  md_draw_text(MD_FB_W / 2, row * MD_CELL_H, pen, s, FONT_ALIGN_CENTER);
}

/* The menu's settings the m68k acts on: the TT speaker, at its next VBL
 * (userfw.s acts only on a TT, and only when the value changes), and the
 * overscan, between frames. */
static void publish_settings(void) {
  uint8_t *cart = (uint8_t *)&__rom_in_ram_start__;
  *(volatile uint16_t *)(cart + CART_SPEAKER_OFFSET) = (uint16_t)(s_tt_speaker != 0);
  *(volatile uint16_t *)(cart + CART_OVERSCAN_OFFSET) = (uint16_t)(s_overscan != 0);
}

static bool is_tt(void) { return (fb_machine_caps() & FB_CAPS_TT) != 0; }
static bool is_falcon(void) { return (fb_machine_caps() & FB_CAPS_FALCON) != 0; }
static bool can_256(void) { return (fb_machine_caps() & FB_CAPS_256) != 0; }
static bool can_overscan(void) {
  return (fb_machine_caps() & FB_CAPS_OVERSCAN) != 0;
}
static bool can_fm(void) {
  return MD_FM && (fb_machine_caps() & FB_CAPS_DMA) != 0;
}

/* Wait for the framebuffer, pumping the ST's reports meanwhile. Gives up
 * after fb.c's own timeout, so this cannot hang. */
static void acquire_blocking(void) {
  while (!fb_frame_acquire()) tight_loop_contents();
}

/* ============================== Games list =============================== */

static bool is_cartridge(const char *name) {
  const char *dot = strrchr(name, '.');
  if (!dot) return false;
  return strcasecmp(dot, ".bin") == 0 || strcasecmp(dot, ".md") == 0 ||
         strcasecmp(dot, ".gen") == 0 || strcasecmp(dot, ".smd") == 0;
}

static bool is_smd_name(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot && strcasecmp(dot, ".smd") == 0;
}

/* Bytes of cartridge in a file of `size` bytes: an .smd dump carries a
 * 512-byte header. */
static uint32_t rom_bytes(const char *name, uint32_t size) {
  return (is_smd_name(name) && size > SMD_HEADER) ? size - SMD_HEADER : size;
}

static void scan_games(void) {
  SettingsConfigEntry *fe =
      settings_find_entry(aconfig_getContext(), ACONFIG_PARAM_FOLDER);
  if (fe && fe->value[0]) {
    strncpy(s_folder, fe->value, sizeof(s_folder) - 1);
    s_folder[sizeof(s_folder) - 1] = '\0';
  }

  s_game_count = 0;
  /* Make the folder if the card has none, so there is somewhere obvious
   * to put cartridges. Harmless when it exists. */
  f_mkdir(s_folder);

  DIR dir;
  if (f_opendir(&dir, s_folder) != FR_OK) {
    DPRINTF("No cartridge folder '%s'\n", s_folder);
    return;
  }
  FILINFO fno;
  while (s_game_count < MAX_GAMES && f_readdir(&dir, &fno) == FR_OK &&
         fno.fname[0]) {
    if (fno.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
    if (fno.fname[0] == '.') continue; /* dot files, AppleDouble ._* */
    if (!is_cartridge(fno.fname)) continue;
    const uint32_t bytes = rom_bytes(fno.fname, (uint32_t)fno.fsize);
    if (bytes < 0x200 || bytes > rom_temp_size()) continue;
    if (strlen(fno.fname) >= sizeof(s_games[0].name)) continue;

    /* Insert in name order. */
    int at = s_game_count;
    while (at > 0 && strcasecmp(s_games[at - 1].name, fno.fname) > 0) {
      s_games[at] = s_games[at - 1];
      at--;
    }
    strcpy(s_games[at].name, fno.fname);
    s_games[at].size = (uint32_t)fno.fsize;
    s_game_count++;
  }
  f_closedir(&dir);
  DPRINTF("Found %d cartridge(s) in %s\n", s_game_count, s_folder);
}

/* Without its extension, cut to `cols` characters. */
static void display_name(const struct game_entry *g, char *out, size_t cap,
                         int cols) {
  if (cols > 0 && cap > (size_t)cols + 1u) cap = (size_t)cols + 1u;
  strncpy(out, g->name, cap - 1);
  out[cap - 1] = '\0';
  char *dot = strrchr(out, '.');
  if (dot) *dot = '\0';
}

/* ================================ Loading ================================ */

/* Program the cartridge in `f` into the ROM_TEMP window. The core reads
 * the ROM as little-endian 16-bit words (FETCH16ROM), so every pair of
 * bytes is swapped on the way in; an .smd dump is also de-interleaved
 * (each 16 KB block holds the odd bytes, then the even ones). */
static bool flash_cartridge(FIL *f, uint32_t file_size, bool smd) {
  const uint32_t base = (uint32_t)(uintptr_t)&_rom_temp_start - XIP_BASE;
  const uint32_t size = smd ? file_size - SMD_HEADER : file_size;
  const uint32_t erase_len =
      (size + FLASH_SECTOR_SIZE - 1u) & ~(uint32_t)(FLASH_SECTOR_SIZE - 1u);

  /* One erase for the whole image: the SDK promotes 64 KB-aligned runs to
   * block erases, several times faster than sector by sector. Nothing
   * runs on Core 1 (load_game() stops the FM there), so only interrupts
   * need to be held off. */
  uint32_t ints = save_and_disable_interrupts();
  flash_range_erase(base, erase_len);
  restore_interrupts(ints);

  if (smd && f_lseek(f, SMD_HEADER) != FR_OK) return false;

  uint8_t *out = M68K_RAM;
  uint8_t *raw = M68K_RAM + FLASH_CHUNK;
  uint32_t done = 0;
  while (done < size) {
    uint32_t want = size - done;
    if (want > FLASH_CHUNK) want = FLASH_CHUNK;
    UINT br = 0;
    if (f_read(f, raw, want, &br) != FR_OK || br == 0) return false;
    if (br & 1u) raw[br++] = 0xFF; /* odd length: pad the last word */

    if (smd) {
      /* A short final block is de-interleaved as far as it goes. */
      for (uint32_t blk = 0; blk < br; blk += SMD_BLOCK) {
        const uint32_t n = (br - blk < SMD_BLOCK) ? br - blk : SMD_BLOCK;
        const uint32_t half = n / 2u;
        const uint8_t *odd = raw + blk, *even = raw + blk + half;
        uint8_t *o = out + blk;
        for (uint32_t i = 0; i < half; i++) {
          o[2 * i] = odd[i];      /* swapped: odd byte first */
          o[2 * i + 1] = even[i];
        }
      }
    } else {
      for (uint32_t i = 0; i < br; i += 2) {
        out[i] = raw[i + 1];
        out[i + 1] = raw[i];
      }
    }

    uint32_t prog = (br + FLASH_PAGE_SIZE - 1u) & ~(uint32_t)(FLASH_PAGE_SIZE - 1u);
    if (prog > br) memset(out + br, 0xFF, prog - br);

    ints = save_and_disable_interrupts();
    flash_range_program(base + done, out, prog);
    restore_interrupts(ints);

    done += br;
    if (br < want) break; /* end of file */
  }
  return done >= size;
}

/* A frame with no picture, the overlay's alone, in the menu's colours. */
static void show_blank(void) {
  md_video_blank_begin(MenuPalette);
  const int rows = md_video_rows();
  for (int r = 0; r < rows; r++) md_video_line(r);
  md_video_frame_end();
}

static void loading_overlay(void) {
  text_centred_row(11, PEN_TITLE, "LOADING");
  text_centred_row(13, PEN_TEXT, s_loading_name);
  text_centred_row(15, PEN_DIM, "WRITING CARTRIDGE TO FLASH...");
}

static void draw_loading(const char *name) {
  acquire_blocking();
  s_loading_name = name;
  md_video_set_overlay(loading_overlay, 0, MD_FB_H, false);
  show_blank();
  /* Let the ST show it before the flash work starts. */
  acquire_blocking();
}

/* The FM chip's power-on state, for this console. */
static void reset_fm(void) {
  if (s_pal) md_fm_reset(MCLOCK_PAL, MCYCLES_PER_FRAME_PAL);
  else md_fm_reset(MCLOCK_NTSC, MCYCLES_PER_FRAME_NTSC);
}

/* Start the core on the cartridge now in flash. */
static void start_cartridge(void) {
  load_cartridge((uintptr_t)&_rom_temp_start);
  power_on();
  reset_emulation();

  /* The region load_cartridge() chose (io_reg[0] bit 6 = PAL console). */
  s_pal = (io_reg[0] & 0x40u) != 0;
  s_frame_us = s_pal
      ? (uint32_t)(((uint64_t)MCYCLES_PER_FRAME_PAL * 1000000u) / MCLOCK_PAL)
      : (uint32_t)(((uint64_t)MCYCLES_PER_FRAME_NTSC * 1000000u) / MCLOCK_NTSC);
  md_sound_set_pal(s_pal);
  reset_fm();
  md_video_reset();
  frame_counter = 0;
  s_due = time_us_32();
}

static void load_game(int index) {
  if (index < 0 || index >= s_game_count) return;
  const struct game_entry *g = &s_games[index];

  char shown[TEXT_COLS + 1];
  display_name(g, shown, sizeof(shown), TEXT_COLS - 4);
  md_sound_frame(false);
  draw_loading(shown);

  char path[128];
  path[0] = '\0';
  str_append(path, sizeof(path), s_folder);
  str_append(path, sizeof(path), "/");
  str_append(path, sizeof(path), g->name);

  /* The window is about to be erased under the core. */
  s_loaded = false;

  FIL f;
  if (f_open(&f, path, FA_READ) != FR_OK) {
    DPRINTF("Cannot open %s\n", path);
    return;
  }
  bool smd = is_smd_name(g->name);
  if (!smd && g->size % SMD_BLOCK == SMD_HEADER) {
    /* An interleaved dump under another extension: its header has
     * 0xAA 0xBB at offset 8. */
    uint8_t hdr[10];
    UINT br = 0;
    if (f_read(&f, hdr, sizeof(hdr), &br) == FR_OK && br == sizeof(hdr) &&
        hdr[8] == 0xAA && hdr[9] == 0xBB)
      smd = true;
    f_lseek(&f, 0);
  }
  /* Core 1 runs the FM, partly from flash: stopped while it is written. */
  md_fm_stop();
  const bool ok = flash_cartridge(&f, g->size, smd);
  md_fm_start();
  f_close(&f);
  if (!ok) {
    DPRINTF("Flashing %s failed\n", path);
    return;
  }

  start_cartridge();
  s_loaded = true;
  s_menu_active = false;
  s_page = PAGE_NONE;
  s_menu_left_us = time_us_32();
  s_key_pad = 0;
  s_key_latch = 0;
  DPRINTF("Loaded %s (%u bytes, %s)\n", g->name, (unsigned)g->size,
          s_pal ? "PAL" : "NTSC");
}

/* ================================= Menu ================================== */

#define UI_ITEM_TT_SPEAKER 0
#define UI_ITEM_OVERSCAN 1
#define UI_ITEM_FM 2
#define UI_ITEM_SOUND 3
#define UI_ITEM_DITHER 4
#define UI_ITEM_PERF 5
#define UI_ITEM_RESET 6
#define UI_ITEM_ABOUT 7
#define UI_ITEM_HELP 8
#define UI_ITEM_EXIT 9
#define UI_ITEM_COUNT 10

/* Not every item is there on every machine: TT SPEAKER only once the m68k
 * has reported a TT, OVERSCAN only on an ST or an STE that can open its
 * top border, FM SOUND only with DMA sound to play it, and DITHER only in
 * 16 colours: a TT or a Falcon is always
 * in 256, with nothing to dither. A selection < 0 (-1 being the row next
 * to the cartridges) is the (-sel)th item shown, counting up from
 * UI_ITEM_TT_SPEAKER. */
static bool ui_shown(int item) {
  switch (item) {
    case UI_ITEM_TT_SPEAKER: return is_tt();
    case UI_ITEM_OVERSCAN: return can_overscan();
    case UI_ITEM_FM: return can_fm();
    case UI_ITEM_DITHER: return !can_256();
    default: return true;
  }
}

static int ui_item_count(void) {
  int n = 0;
  for (int i = 0; i < UI_ITEM_COUNT; i++) n += ui_shown(i);
  return n;
}

static int sel_to_item(int sel) {
  int k = -sel - 1;
  for (int i = 0; i < UI_ITEM_COUNT; i++)
    if (ui_shown(i) && k-- == 0) return i;
  return UI_ITEM_EXIT;
}

static const char *const OnOff[2] = {"OFF", "ON"};

static const char *settings_label(int item) {
  switch (item) {
    case UI_ITEM_TT_SPEAKER: return "TT SPEAKER";
    case UI_ITEM_OVERSCAN: return "OVERSCAN";
    case UI_ITEM_FM: return "FM SOUND";
    case UI_ITEM_SOUND: return "SOUND";
    case UI_ITEM_DITHER: return "DITHER";
    case UI_ITEM_PERF: return "TIMINGS";
    case UI_ITEM_RESET: return "RESET GAME";
    case UI_ITEM_ABOUT: return "ABOUT";
    case UI_ITEM_HELP: return "HELP";
    case UI_ITEM_EXIT: return "EXIT TO GEM";
    default: return "";
  }
}

static const char *settings_value(int item) {
  switch (item) {
    case UI_ITEM_TT_SPEAKER: return OnOff[s_tt_speaker ? 1 : 0];
    case UI_ITEM_OVERSCAN: return OnOff[s_overscan ? 1 : 0];
    case UI_ITEM_FM: return OnOff[s_fm ? 1 : 0];
    case UI_ITEM_SOUND: return OnOff[s_sound ? 1 : 0];
    case UI_ITEM_DITHER: return OnOff[s_dither ? 1 : 0];
    case UI_ITEM_PERF: return OnOff[s_show_perf ? 1 : 0];
    case UI_ITEM_ABOUT: return RELEASE_VERSION;
    default: return "";
  }
}

/* One flat list, settings on top and cartridges below, as in MD/Lynx:
 * the settings take rows 0..ui_item_count()-1 in reverse order (EXIT
 * heads the list), then a blank row when there are cartridges, then the
 * cartridges. */
static int menu_gap(void) { return s_game_count > 0 ? 1 : 0; }
static int menu_rows_total(void) {
  return ui_item_count() + menu_gap() + s_game_count;
}
static bool row_is_gap(int row) { return menu_gap() && row == ui_item_count(); }
static int sel_to_row(int sel) {
  return (sel >= 0) ? sel + ui_item_count() + menu_gap() : sel + ui_item_count();
}
static int row_to_sel(int row) {
  return (row > ui_item_count()) ? row - ui_item_count() - menu_gap()
                                 : row - ui_item_count();
}

static void ui_move(int dir) {
  const int total = menu_rows_total();
  int row = sel_to_row(s_selected) + dir;
  for (int guard = 0; guard <= total; guard++) {
    if (row < 0) row = total - 1;
    else if (row >= total) row = 0;
    if (!row_is_gap(row)) break;
    row += dir;
  }
  s_selected = row_to_sel(row);
}

static void ui_adjust(int dir) {
  if (s_selected >= 0) return;
  const uint32_t on = dir > 0;
  switch (sel_to_item(s_selected)) {
    case UI_ITEM_TT_SPEAKER: s_tt_speaker = on; break;
    case UI_ITEM_OVERSCAN: s_overscan = on; break;
    case UI_ITEM_FM: s_fm = on; break;
    case UI_ITEM_SOUND: s_sound = on; break;
    case UI_ITEM_DITHER:
      s_dither = on;
      md_video_set_dither(on);
      break;
    case UI_ITEM_PERF: s_show_perf = on; break;
    default: break;
  }
}

static void close_menu(void) {
  s_menu_active = false;
  s_page = PAGE_NONE;
  s_menu_left_us = time_us_32();
  s_key_pad = 0;
  s_key_latch = 0;
  s_due = time_us_32(); /* the pause is not time to catch up on */
}

static void ui_select(void) {
  if (s_selected >= 0) {
    load_game(s_selected);
    return;
  }
  switch (sel_to_item(s_selected)) {
    case UI_ITEM_RESET:
      if (s_loaded) {
        reset_emulation();
        reset_fm();
        close_menu();
      }
      break;
    case UI_ITEM_ABOUT: s_page = PAGE_ABOUT; break;
    case UI_ITEM_HELP: s_page = PAGE_HELP; break;
    case UI_ITEM_EXIT: {
      /* The main loop re-arms the command slot every pass (emul.c), and
       * a pass here is far shorter than a frame, so hold the request
       * until the m68k has been round its loop: two VBL reports. */
      ikbd_request_boot_gem();
      const uint32_t vbl = fb_vbl_count(), t0 = time_us_32();
      while (fb_vbl_count() - vbl < 2u && time_us_32() - t0 < 200000u)
        fb_pump_rom3();
      break;
    }
    default: break;
  }
}

/* A MiSTer-style OSD: a box 30 cells wide centred on the screen, a strip
 * down its left edge with the title in inverse reading upwards, and the
 * list beside it. The same box whether or not a game is loaded. */
#define MENU_ROWS 16
#define MENU_PAD 4
#define MENU_W (30 * MD_CELL_W)
#define MENU_H (MENU_ROWS * MD_CELL_H + 2 * MENU_PAD)
#define MENU_X ((MD_FB_W - MENU_W) / 2)
#define MENU_Y ((MD_FB_H - MENU_H) / 2)
#define MENU_STRIP_W (2 * MD_CELL_W)
#define MENU_LIST_X (MENU_X + MENU_STRIP_W)
#define MENU_LIST_W (MENU_W - MENU_STRIP_W)
#define MENU_TEXT_X (MENU_LIST_X + MD_CELL_W)
#define MENU_TEXT_R (MENU_X + MENU_W - MD_CELL_W)
#define MENU_TEXT_COLS ((MENU_TEXT_R - MENU_TEXT_X) / MD_CELL_W)
#define MENU_ROW_Y(i) (MENU_Y + MENU_PAD + (i) * MD_CELL_H)

struct menu_style {
  uint8_t bg;  /* box fill; ink on the strip and the selection bar */
  uint8_t ink; /* text, the strip and the selection bar */
};

/* Over a game, the two pens md_video lends the overlay; on a clear
 * screen, the menu's own. */
static struct menu_style menu_style_now(void) {
  struct menu_style st;
  if (s_loaded) {
    md_video_overlay_pens(&st.bg, &st.ink);
  } else {
    st.bg = PEN_PANEL;
    st.ink = PEN_TEXT;
  }
  return st;
}

static void menu_centred(int row, uint8_t pen, const char *s) {
  md_draw_text(MENU_LIST_X + MENU_LIST_W / 2, MENU_ROW_Y(row), pen, s,
               FONT_ALIGN_CENTER);
}

static void draw_arrow(int cx, int y, bool down, uint8_t pen) {
  for (int i = 0; i < 4; i++) {
    const int half = down ? 3 - i : i;
    md_draw_fill_rect(cx - half, y + i, 2 * half + 1, 1, pen);
  }
}

static void draw_box(const struct menu_style *st, bool more_above,
                     bool more_below) {
  static const char title[] = "MD/MEGADRIVE";
  const int len = (int)(sizeof(title) - 1) * MD_CELL_W;

  md_draw_fill_rect(MENU_X, MENU_Y, MENU_STRIP_W, MENU_H, st->ink);
  md_draw_fill_rect(MENU_LIST_X, MENU_Y, MENU_LIST_W, MENU_H, st->bg);
  md_draw_text_up(MENU_X + (MENU_STRIP_W - MD_CELL_H) / 2,
                  MENU_Y + (MENU_H + len) / 2 - 1, st->bg, title);

  const int cx = MENU_X + MENU_STRIP_W / 2;
  if (more_above) draw_arrow(cx, MENU_Y + MENU_PAD, false, st->bg);
  if (more_below) draw_arrow(cx, MENU_Y + MENU_H - MENU_PAD - 4, true, st->bg);
}

static void draw_menu(const struct menu_style *st) {
  /* An item may have gone (DITHER, once the m68k reports 256 colours). */
  if (s_selected < -ui_item_count()) s_selected = -ui_item_count();
  const int total = menu_rows_total();
  int first = sel_to_row(s_selected) - MENU_ROWS / 2;
  if (first > total - MENU_ROWS) first = total - MENU_ROWS;
  if (first < 0) first = 0;

  draw_box(st, first > 0, first + MENU_ROWS < total);

  char line[TEXT_COLS + 1];
  for (int i = 0; i < MENU_ROWS; i++) {
    const int row = first + i;
    if (row >= total) break;
    if (row_is_gap(row)) continue;
    const int y = MENU_ROW_Y(i);
    const int item = row_to_sel(row);

    uint8_t pen = st->ink;
    if (item == s_selected) {
      md_draw_fill_rect(MENU_LIST_X, y, MENU_LIST_W, MD_CELL_H, st->ink);
      pen = st->bg;
    }
    if (item >= 0) {
      display_name(&s_games[item], line, sizeof(line), MENU_TEXT_COLS);
      text(MENU_TEXT_X, y, pen, line);
    } else {
      const int it = sel_to_item(item);
      text(MENU_TEXT_X, y, pen, settings_label(it));
      md_draw_text(MENU_TEXT_R, y, pen, settings_value(it), FONT_ALIGN_RIGHT);
    }
  }

  if (s_game_count == 0) {
    menu_centred(ui_item_count() + 1, st->ink, "NO CARTRIDGES IN");
    menu_centred(ui_item_count() + 2, st->ink, s_folder);
  }
}

static void draw_about(const struct menu_style *st) {
  draw_box(st, false, false);

  char buf[TEXT_COLS + 1];
  buf[0] = '\0';
  str_append(buf, sizeof(buf), "MD/MEGADRIVE ");
  str_append(buf, sizeof(buf), RELEASE_VERSION);

  int y = 0;
  menu_centred(y++, st->ink, buf);
  menu_centred(y++, st->ink, "MEGA DRIVE EMULATOR");
  menu_centred(y++, st->ink, "neilrackett.com");
  y++;
  menu_centred(y++, st->ink, "CORE: GWENESIS (BZHXX)");
  menu_centred(y++, st->ink, "VIA XRIP/PICO-MEGADRIVE");
  menu_centred(y++, st->ink, "68000: MUSASHI");
  menu_centred(y++, st->ink, "(C) KARL STENERUD");
  menu_centred(y++, st->ink, "Z80: (C) M. FAYZULLIN");
  y++;

  buf[0] = '\0';
  str_append(buf, sizeof(buf), s_loaded ? (s_pal ? "PAL 50HZ" : "NTSC 60HZ")
                                        : "NO CARTRIDGE");
  str_append(buf, sizeof(buf), is_tt() ? " ON A TT" : is_falcon() ? " ON A FALCON" : "");
  menu_centred(y++, st->ink, buf);
  const unsigned mode = fb_display_mode();
  menu_centred(y++, st->ink, mode == FB_MODE_16         ? "16 COLOURS"
                             : mode == FB_MODE_OVERSCAN ? "16 COLOURS, OVERSCAN"
                                                        : "256 COLOURS");

  buf[0] = '\0';
  str_append(buf, sizeof(buf), "EMU ");
  append_x10(buf, sizeof(buf), s_perf_emu_us / 100u);
  str_append(buf, sizeof(buf), "MS SHOWN ");
  append_x10(buf, sizeof(buf), s_perf_show_x10);
  menu_centred(y++, st->ink, buf);

  menu_centred(MENU_ROWS - 1, st->ink, "PRESS ANY KEY");
}

/* The Help page: what each Mega Drive button is on the ST, the keys in
 * a column of their own. A row with no label carries on the one above;
 * each button is a blank row down from the last. */
#define HELP_KEYS_X (MENU_TEXT_X + 7 * MD_CELL_W)

static const char *const Help[][2] = {
    {"D-PAD", "CURSOR KEYS"},
    {"", "JOYSTICK"},
    {"A", "Z / CTRL / INS"},
    {"B", "X / SPACE / ALT"},
    {"", "FIRE / RIGHT MOUSE"},
    {"C", "C / SHIFT / CLR"},
    {"", "LEFT MOUSE"},
    {"START", "RETURN / ENTER / P"},
    {"MENU", "ESC"},
};

static void draw_help(const struct menu_style *st) {
  draw_box(st, false, false);
  int row = 0;
  for (int i = 0; i < (int)(sizeof(Help) / sizeof(Help[0])); i++) {
    if (i > 0 && Help[i][0][0]) row++;
    text(MENU_TEXT_X, MENU_ROW_Y(row), st->ink, Help[i][0]);
    text(HELP_KEYS_X, MENU_ROW_Y(row), st->ink, Help[i][1]);
    row++;
  }
  menu_centred(MENU_ROWS - 1, st->ink, "PRESS ANY KEY");
}

/* The menu or a page, drawn onto each row of the box. Over a game it
 * borrows two of the picture's pens (md_video_overlay_pens()): the
 * darkest for the box, the lightest for the text. */
static void draw_overlay(void) {
  const struct menu_style st = menu_style_now();
  switch (s_page) {
    case PAGE_ABOUT: draw_about(&st); break;
    case PAGE_HELP: draw_help(&st); break;
    default: draw_menu(&st); break;
  }
}

static void open_menu(void) {
  s_menu_active = true;
  s_page = PAGE_NONE;
}

static void toggle_menu(void) {
  if (!s_loaded) return; /* nothing to go back to */
  if (s_menu_active) close_menu();
  else open_menu();
}

/* ================================ Input ================================== */

/* Mega Drive A, B and C sit on Z, X and C under the left hand, with the
 * cursor keys under the right; the rest are alternatives within reach of
 * either. */
static uint8_t key_to_button(uint8_t sc) {
  switch (sc) {
    case SC_UP: return MD_UP;
    case SC_DOWN: return MD_DOWN;
    case SC_LEFT: return MD_LEFT;
    case SC_RIGHT: return MD_RIGHT;
    case SC_Z:
    case SC_CTRL:
    case SC_INSERT: return MD_A;
    case SC_X:
    case SC_SPACE:
    case SC_ALT: return MD_B;
    case SC_C:
    case SC_LSHIFT:
    case SC_RSHIFT:
    case SC_CLRHOME: return MD_C;
    case SC_RETURN:
    case SC_ENTER:
    case SC_P: return MD_START;
    default: return 0;
  }
}

/* An Xpad's face buttons in the Mega Drive pad's order, left to right:
 * West, South, East are A, B, C, with the shoulders as spare A and C.
 * Select and Guide toggle the menu (poll_xpad_menu_toggle). */
static uint8_t xpad_to_md(uint16_t b) {
  uint8_t out = 0;
  if (b & XPAD_UP) out |= MD_UP;
  if (b & XPAD_DOWN) out |= MD_DOWN;
  if (b & XPAD_LEFT) out |= MD_LEFT;
  if (b & XPAD_RIGHT) out |= MD_RIGHT;
  if (b & (XPAD_WEST | XPAD_TL)) out |= MD_A;
  if (b & (XPAD_SOUTH | XPAD_NORTH)) out |= MD_B;
  if (b & (XPAD_EAST | XPAD_TR)) out |= MD_C;
  if (b & XPAD_START) out |= MD_START;
  return out;
}

/* The ST joystick, mouse buttons and any Xpad as one Mega Drive pad. The
 * stick's fire (and the right mouse button, wired to it) is B, the most
 * used button; the left mouse button is C. */
static uint8_t pad_state(void) {
  const uint8_t joy = ikbd_get_joystick();
  uint8_t b = 0;
  if (joy & 0x01) b |= MD_UP;
  if (joy & 0x02) b |= MD_DOWN;
  if (joy & 0x04) b |= MD_LEFT;
  if (joy & 0x08) b |= MD_RIGHT;
  if (joy & 0x80) b |= MD_B;
  if (ikbd_get_left_mouse_button()) b |= MD_C;
  uint16_t xb;
  if (xpadin_get(&xb)) {
    static uint16_t logged;
    if (xb != logged) {
      DPRINTF("Xpad pad 0: %04x\n", xb);
      logged = xb;
    }
    b |= xpad_to_md(xb);
  }
  return b;
}

void megadrive_handle_key(const ikbd_key_event_t *k) {
  const uint8_t sc = k->scancode;
  const bool press = k->is_press;

  if (s_page) {
    if (press) s_page = PAGE_NONE;
    return;
  }
  if (sc == SC_ESC) {
    if (press) toggle_menu();
    return;
  }
  if (s_menu_active) {
    if (!press) return;
    switch (sc) {
      case SC_UP: ui_move(-1); break;
      case SC_DOWN: ui_move(1); break;
      case SC_LEFT: ui_adjust(-1); break;
      case SC_RIGHT: ui_adjust(1); break;
      case SC_RETURN:
      case SC_ENTER:
      case SC_SPACE:
      case SC_INSERT: ui_select(); break;
      default: break;
    }
    return;
  }
  const uint8_t bit = key_to_button(sc);
  if (!bit) return;
  if (press) {
    s_key_pad |= bit;
    s_key_latch |= bit; /* a tap between two frames still counts */
  } else {
    s_key_pad &= (uint8_t)~bit;
  }
}

#define MENU_NAV (MD_UP | MD_DOWN | MD_LEFT | MD_RIGHT | MD_A | MD_B | MD_START)

static void drive_menu_from_pad(void) {
  static uint8_t prev;
  const uint8_t nav = (uint8_t)(pad_state() & MENU_NAV);
  const uint8_t edge = (uint8_t)(nav & ~prev);
  prev = nav;
  if (s_page) {
    if (edge) s_page = PAGE_NONE;
    return;
  }
  if (edge & MD_UP) ui_move(-1);
  if (edge & MD_DOWN) ui_move(1);
  if (edge & MD_LEFT) ui_adjust(-1);
  if (edge & MD_RIGHT) ui_adjust(1);
  if (edge & (MD_A | MD_B | MD_START)) ui_select();
}

static void poll_xpad_menu_toggle(void) {
  static bool prev;
  uint16_t xb = 0;
  const bool now = xpadin_get(&xb) && (xb & (XPAD_SELECT | XPAD_MODE)) != 0u;
  if (now && !prev && !s_page) toggle_menu();
  prev = now;
}

/* The core asks for the pad when the game reads it. button_state holds
 * the buttons active-low, in MD_* bit order; pad 2 is never pressed. */
void gwenesis_io_get_buttons(void) {
  button_state[0] = (unsigned short)(~s_pad & 0xFFu);
  button_state[1] = 0xFF;
  button_state[2] = 0xFF;
}

/* ============================== Emulation ================================ */

/* One frame of the console, Gwenesis's loop line by line: the 68000 and
 * the Z80 for a line each, then the line's interrupts. With `draw`, the
 * lines the ST shows are rendered and converted as they come, and the
 * frame is published the moment the last is done. */
static void __not_in_flash_func(run_frame)(bool draw) {
  int hint_counter = gwenesis_vdp_regs[10];
  screen_width = REG12_MODE_H40 ? 320 : 256;
  screen_height = REG1_PAL ? 240 : 224; /* the V30 bit: 240 lines */
  const int lines = s_pal ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;

  gwenesis_vdp_render_config();
  mode_pal = s_pal; /* the console, not the V30 bit, sets the PAL flag */

  int top = 0, bottom = 0;
  if (draw) {
    top = md_video_frame_begin(screen_height, screen_width);
    bottom = top + md_video_rows();
  }

  zclk = 0;
  system_clock = 0;
  scan_line = 0;
  while (scan_line < lines) {
    m68k_run((unsigned)(system_clock + VDP_CYCLES_PER_LINE));
    z80_run(system_clock + VDP_CYCLES_PER_LINE);

    if (scan_line >= top && scan_line < bottom) {
      gwenesis_vdp_render_line(scan_line);
      md_video_line(scan_line - top);
      if (scan_line == bottom - 1) md_video_frame_end();
    }

    /* The line counter reloads on these lines. */
    if (scan_line == 0 || scan_line > screen_height)
      hint_counter = REG10_LINE_COUNTER;
    if (--hint_counter < 0) {
      if (REG0_LINE_INTERRUPT != 0 && scan_line <= screen_height) {
        hint_pending = 1;
        if ((gwenesis_vdp_status & STATUS_VIRQPENDING) == 0)
          m68k_update_irq(4);
      }
      hint_counter = REG10_LINE_COUNTER;
    }

    scan_line++;

    /* VBlank starts at the end of the last active line. */
    if (scan_line == screen_height) {
      if (REG1_VBLANK_INTERRUPT != 0) {
        gwenesis_vdp_status |= STATUS_VIRQPENDING;
        m68k_set_irq(6);
      }
      z80_irq_line(1);
    }
    if (scan_line == screen_height + 1) z80_irq_line(0);

    system_clock += VDP_CYCLES_PER_LINE;
  }

  ym2612_frame_end(system_clock);
  md_fm_frame_end(system_clock);
  m68k_end_frame(system_clock);
  frame_counter++;
}

static void account(uint32_t emu_us, bool drawn) {
  static uint32_t win_start, acc_us, frames, acked_at_start;
  static bool started;
  (void)drawn;
  const uint32_t now = time_us_32();
  if (!started) {
    started = true;
    win_start = now;
    acked_at_start = fb_frames_acked();
  }
  acc_us += emu_us;
  frames++;
  const uint32_t span = now - win_start;
  if (span >= 1000000u) {
    const uint32_t acked = fb_frames_acked();
    s_perf_emu_us = acc_us / frames;
    s_perf_run_x10 = (uint32_t)(((uint64_t)frames * 10000000u) / span);
    s_perf_show_x10 =
        (uint32_t)(((uint64_t)(acked - acked_at_start) * 10000000u) / span);
    win_start = now;
    acc_us = frames = 0;
    acked_at_start = acked;
  }
}

/* The TIMINGS readout, drawn onto the top rows of the frame. */
#define PERF_H (MD_CELL_H + 1)

static void draw_perf(void) {
  char buf[TEXT_COLS + 1];
  buf[0] = '\0';
  str_append(buf, sizeof(buf), "EMU ");
  append_x10(buf, sizeof(buf), s_perf_emu_us / 100u);
  str_append(buf, sizeof(buf), "MS RUN ");
  append_x10(buf, sizeof(buf), s_perf_run_x10);
  str_append(buf, sizeof(buf), " SHOW ");
  append_x10(buf, sizeof(buf), s_perf_show_x10);
  uint8_t dark, light;
  md_video_overlay_pens(&dark, &light);
  md_draw_fill_rect(0, 0, md_draw_text_width(buf) + 2, PERF_H, dark);
  text(1, 1, light, buf);
}

/* Play: emulate the frame that is due. It is drawn when the ST has taken
 * the last one; otherwise it is emulated blind, so the game keeps its
 * speed and the display shows what it can (about every other frame).
 * When the framebuffer comes free early the next frame is run up to one
 * frame ahead of time, so a drawn frame is ready as soon as possible. */
static void play(void) {
  const uint32_t now = time_us_32();
  const bool free = fb_frame_acquire();
  const int32_t early = (int32_t)(s_due - now);
  if (early > 0 && (!free || early > (int32_t)s_frame_us)) return;

  if (now - s_menu_left_us < PAD_HOLDOFF_US) s_pad = 0;
  else s_pad = (uint8_t)(s_key_pad | s_key_latch | pad_state());
  s_key_latch = 0;

  md_video_set_overlay(s_show_perf ? draw_perf : NULL, 0, PERF_H, false);
  /* Emulation time only: not a 256-colour frame's waits for the ST to
   * take its rows. */
  const uint32_t t0 = time_us_32(), w0 = fb_stream_wait_us();
  run_frame(free);
  account(time_us_32() - t0 - (fb_stream_wait_us() - w0), free);
  md_sound_frame(s_sound != 0);
  md_fm_set_mute(!s_sound || !s_fm);

  s_due += s_frame_us;
  /* Far behind (a slow stretch, or the menu): drop the debt rather than
   * race through it. */
  if ((int32_t)(time_us_32() - s_due) > (int32_t)(4u * s_frame_us))
    s_due = time_us_32();
}

/* The paused game's picture, drawn again from the VDP as it stands: the
 * framebuffer has room for a 16-colour frame but not a 256-colour one, so
 * the menu is always drawn onto a fresh copy. What the game changes in
 * the middle of a frame (a palette or a scroll split) is not there. */
static void render_paused(void) {
  gwenesis_vdp_render_config();
  const int top = md_video_frame_begin(screen_height, screen_width);
  const int rows = md_video_rows();
  for (int r = 0; r < rows; r++) {
    gwenesis_vdp_render_line(top + r);
    md_video_line(r);
  }
  md_video_frame_end();
}

/* The menu or a page: over the paused game, or on a clear screen. */
static void show_menu(void) {
  md_sound_frame(false);
  if (!fb_frame_acquire()) return;
  md_video_set_overlay(draw_overlay, MENU_Y, MENU_Y + MENU_H, true);
  if (s_loaded) render_paused();
  else show_blank();
}

void megadrive_poll(void) {
  publish_settings();
  poll_xpad_menu_toggle();
  if (s_menu_active || s_page || !s_loaded) {
    drive_menu_from_pad();
    /* drive_menu_from_pad() may just have loaded a game. */
    if (s_menu_active || s_page || !s_loaded) {
      show_menu();
      return;
    }
  }
  play();
}

void megadrive_init(void) {
  /* ESC is ours: it toggles the menu. EXIT TO GEM is a menu item. */
  ikbd_set_esc_auto_exit(false);
  md_video_init();
  md_sound_init();
  md_fm_init();
  md_video_set_dither(s_dither != 0);
  scan_games();
  s_selected = (s_game_count > 0) ? 0 : -1;
  s_menu_active = true;
}
