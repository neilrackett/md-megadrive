/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: fb.c
 * Description: The cartridge framebuffer hand-off and the ROM3 dispatch.
 *              See fb.h.
 */

#include "fb.h"

#include <string.h>

#include "cart_shared.h"
#include "commemul.h"
#include "constants.h"
#include "debug.h"
#include "ikbd.h"
#include "md_fm.h"
#include "pico/time.h"
#include "xpadin.h"

/* Every ROM3 window is a 256-byte page: the high byte says which, the low
 * byte carries the payload. */
#define FB_WINDOW_HIMASK 0xFF00u

/* The machine report: the m68k reads $FB8600 + caps every VBL (SNDCAP in
 * userfw.s). Its arrival is also the VBL tick. */
#define FB_CAPS_HIBYTE 0x8600u
#define FB_CAPS_MODE_SHIFT 3
#define FB_CAPS_MODE_MASK 0x38u

/* How long a published frame may go unacknowledged before the RP takes
 * the framebuffer back anyway. The ST acknowledges within two VBLs of a
 * publish (it may have just missed one, then copies for ~18 ms), or for
 * a 6-plane frame within a few of the last row; this is only for an ST
 * that is not running the loop at all -- booting, reset, or back at the
 * desktop. */
#define FB_ACK_TIMEOUT_US 100000u

/* How long a streamed row may wait for its slot before the frame is given
 * up. The m68k copies the frame's rows as they come, so this too is only
 * for an m68k that has stopped. */
#define FB_ROW_TIMEOUT_US 100000u

static volatile uint32_t *s_counter; /* cart: FB_FRAME_COUNTER */
static volatile uint16_t *s_palette; /* cart: PALETTE */
static volatile uint16_t *s_format;  /* cart: FRAME_FORMAT */
static volatile uint16_t *s_ready;   /* cart: ROWS_READY */
static uint32_t s_published;         /* last counter value written */
static bool s_pending;               /* published, not yet acknowledged */
static uint32_t s_publish_us;
static volatile uint32_t s_acked;
static volatile uint32_t s_vbls;
static volatile uint8_t s_caps;

/* The frame being streamed. */
static volatile uint8_t s_rows_taken; /* rows the m68k has copied */
static int s_stream_rows;
static int s_ring_rows;  /* rows the framebuffer holds in this format */
static int s_row_bytes;
static bool s_stream_ok; /* rows are still wanted */
static uint8_t s_stream_mode;
static uint32_t s_stream_wait_us; /* waiting for slots, since boot */

static inline uint8_t *cart(void) { return (uint8_t *)&__rom_in_ram_start__; }

void fb_init(void) {
  s_counter = (volatile uint32_t *)(cart() + CART_FB_FRAME_COUNTER_OFFSET);
  s_palette = (volatile uint16_t *)(cart() + CART_PALETTE_OFFSET);
  s_format = (volatile uint16_t *)(cart() + CART_FRAME_FORMAT_OFFSET);
  s_ready = (volatile uint16_t *)(cart() + CART_ROWS_READY_OFFSET);
  s_published = 0;
  *s_counter = 0;
  s_pending = false;
}

static void fb_rom3_dispatch(uint16_t sample) {
  ikbd_consume_rom3_sample(sample);
  xpadin_consume_rom3_sample(sample);
  const uint16_t window = sample & FB_WINDOW_HIMASK;
  if (window == CART_FRAME_ACK_WINDOW) {
    if (s_pending && (sample & 0xFFu) == (s_published & 0xFFu)) {
      s_pending = false;
      s_acked++;
    }
  } else if (window == CART_ROWS_ACK_WINDOW) {
    s_rows_taken = (uint8_t)(sample & 0xFFu);
  } else if (window == CART_AUDIO_ACK_WINDOW) {
    md_fm_consumed((uint8_t)(sample & 0xFFu));
  } else if (window == FB_CAPS_HIBYTE) {
    s_caps = (uint8_t)(sample & 0xFFu);
    s_vbls++;
  }
}

void fb_pump_rom3(void) { commemul_poll(fb_rom3_dispatch); }

bool fb_frame_acquire(void) {
  if (!s_pending) return true;
  fb_pump_rom3();
  if (!s_pending) return true;
  if (time_us_32() - s_publish_us > FB_ACK_TIMEOUT_US) {
    s_pending = false;
    return true;
  }
  return false;
}

/* The counter is the last thing written: the m68k acts on the frame when
 * it changes. It acknowledges with the counter's low byte, so the value
 * must reach it exactly: the cart bus swaps the halves of a long. */
static void bump_counter(void) {
  s_published++;
  __sync_synchronize();
  *s_counter = cart_asM68kLong(s_published);
  s_pending = true;
  s_publish_us = time_us_32();
}

void fb_frame_publish(const uint16_t palette[16]) {
  for (int i = 0; i < 16; i++) s_palette[i] = palette[i];
  *s_format = CART_FORMAT_16;
  bump_counter();
}

/* --- A frame through the ring, a row at a time ------------------------
 * See "256 colours" and "Overscan" in cart_shared.h. */

void fb_stream_begin(int rows, unsigned format) {
  s_stream_rows = rows;
  s_stream_ok = true;
  s_stream_mode = fb_display_mode();
  s_rows_taken = 0;
  if (format == CART_FORMAT_ROWS4) {
    s_ring_rows = CART_RING4_ROWS;
    s_row_bytes = CART_ROWS4_ROW_BYTES;
  } else {
    s_ring_rows = CART_RING_ROWS;
    s_row_bytes = CART_PLANES6_ROW_BYTES;
  }
  *s_format = (uint16_t)format;
  *s_ready = 0;
  bump_counter();
}

uint8_t *fb_stream_row(int row) {
  if (!s_stream_ok) return NULL;
  /* Keep the ring drained, and the count of rows taken fresh. */
  if ((row & 31) == 0) fb_pump_rom3();
  const uint32_t t0 = time_us_32();
  while (s_pending && row - (int)s_rows_taken >= s_ring_rows &&
         time_us_32() - t0 < FB_ROW_TIMEOUT_US)
    fb_pump_rom3();
  s_stream_wait_us += time_us_32() - t0;
  /* Acknowledged already: the m68k turned the frame away (it is in
   * another mode) and the framebuffer is ours again. */
  if (!s_pending || row - (int)s_rows_taken >= s_ring_rows) {
    s_stream_ok = false;
    return NULL;
  }
  return cart() + CART_FRAMEBUFFER_OFFSET + (uint32_t)(row % s_ring_rows) * (uint32_t)s_row_bytes;
}

void fb_stream_row_done(int row) {
  /* The last row waits for the colours (fb_stream_end). */
  if (!s_stream_ok || row + 1 >= s_stream_rows) return;
  __sync_synchronize();
  *s_ready = (uint16_t)(row + 1);
}

/* 3-bit level to the TT's four bits and the Falcon's six. */
static inline uint32_t lev4(uint32_t v) { return (v << 1) | (v >> 2); }
static inline uint32_t lev6(uint32_t v) { return (v << 3) | v; }

void fb_stream_end(const uint16_t rgb[CART_PAL8_ENTRIES]) {
  if (!s_stream_ok) return;
  uint8_t *pal = cart() + CART_PAL8_OFFSET;
  for (int i = 0; i < CART_PAL8_ENTRIES; i++) {
    const uint32_t r = (rgb[i] >> 6) & 7u, g = (rgb[i] >> 3) & 7u, b = rgb[i] & 7u;
    if (s_stream_mode == FB_MODE_TT) {
      ((volatile uint16_t *)pal)[i] = (uint16_t)((lev4(r) << 8) | (lev4(g) << 4) | lev4(b));
    } else {
      ((volatile uint32_t *)pal)[i] =
          cart_asM68kLong((lev6(r) << 26) | (lev6(g) << 18) | (lev6(b) << 2));
    }
  }
  __sync_synchronize();
  *s_ready = (uint16_t)s_stream_rows;
  s_stream_ok = false;
  /* The m68k has the rest to copy yet; time it from here. */
  s_publish_us = time_us_32();
}

void fb_stream_end16(const uint16_t palette[16]) {
  if (!s_stream_ok) return;
  for (int i = 0; i < 16; i++) s_palette[i] = palette[i];
  __sync_synchronize();
  *s_ready = (uint16_t)s_stream_rows;
  s_stream_ok = false;
  s_publish_us = time_us_32();
}

uint32_t fb_stream_wait_us(void) { return s_stream_wait_us; }
uint32_t fb_frames_acked(void) { return s_acked; }
uint32_t fb_vbl_count(void) { return s_vbls; }
uint8_t fb_machine_caps(void) { return s_caps; }

uint8_t fb_display_mode(void) {
  return (uint8_t)((s_caps & FB_CAPS_MODE_MASK) >> FB_CAPS_MODE_SHIFT);
}
