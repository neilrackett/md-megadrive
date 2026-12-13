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
#include "pico/time.h"
#include "xpadin.h"

/* Every ROM3 window is a 256-byte page: the high byte says which, the low
 * byte carries the payload. */
#define FB_WINDOW_HIMASK 0xFF00u

/* The machine report: the m68k reads $FB8600 + caps every VBL (SNDCAP in
 * userfw.s). Its arrival is also the VBL tick. */
#define FB_CAPS_HIBYTE 0x8600u

/* How long a published frame may go unacknowledged before the RP takes
 * the framebuffer back anyway. The ST acknowledges within two VBLs of a
 * publish (it may have just missed one, then copies for ~18 ms); this is
 * only for an ST that is not running the loop at all -- booting, reset,
 * or back at the desktop. */
#define FB_ACK_TIMEOUT_US 100000u

static volatile uint32_t *s_counter; /* cart: FB_FRAME_COUNTER */
static volatile uint16_t *s_palette; /* cart: PALETTE */
static uint32_t s_published;         /* last counter value written */
static bool s_pending;               /* published, not yet acknowledged */
static uint32_t s_publish_us;
static volatile uint32_t s_acked;
static volatile uint32_t s_vbls;
static volatile uint8_t s_caps;

void fb_init(void) {
  uint8_t *base = (uint8_t *)&__rom_in_ram_start__;
  s_counter = (volatile uint32_t *)(base + CART_FB_FRAME_COUNTER_OFFSET);
  s_palette = (volatile uint16_t *)(base + CART_PALETTE_OFFSET);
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

void fb_frame_publish(const uint16_t palette[16]) {
  for (int i = 0; i < 16; i++) s_palette[i] = palette[i];
  s_published++;
  /* The counter is the last thing written: the m68k reads it at VBL and
   * copies whatever is in the framebuffer and the palette when it
   * changes. It acknowledges with the counter's low byte, so the value
   * must reach it exactly: the cart bus swaps the halves of a long. */
  __sync_synchronize();
  *s_counter = cart_asM68kLong(s_published);
  s_pending = true;
  s_publish_us = time_us_32();
}

uint32_t fb_frames_acked(void) { return s_acked; }
uint32_t fb_vbl_count(void) { return s_vbls; }
uint8_t fb_machine_caps(void) { return s_caps; }
