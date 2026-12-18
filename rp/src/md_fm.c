/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_fm.c
 * Description: The YM2612's FM sound on Core 1. See md_fm.h.
 */

#include "md_fm.h"

#if MD_FM

#include <string.h>

#include "cart_shared.h"
#include "constants.h"
#include "debug.h"
#include "gwenesis/sound/ym2612_fm.h"
#include "hardware/sync.h"
#include "pico/multicore.h"

/* Core 0 -> Core 1. A write: bit 31 clear, its time in the frame (master
 * clocks >> Q_TIME_SHIFT) in bits 30-17, the register in 16-8, the value
 * in 7-0. A marker: bit 31 set, its kind in 30-28, an argument below. */
#define Q_SIZE 512u /* a power of two */
#define Q_MARK 0x80000000u
#define Q_KIND_SHIFT 28
#define Q_ARG_MASK 0x0FFFFFFFu
#define Q_TIME_SHIFT 7
#define Q_FRAME_END 0u /* argument: the frame's master clocks >> Q_TIME_SHIFT */
#define Q_RESET 1u     /* argument: none; the clocks are in s_reset_* */
#define Q_MUTE 2u      /* argument: 1 muted, 0 not */

/* Keep this many samples in the FIFO for the m68k: two VBLs' worth, as
 * it takes ~500 once a VBL, Core 1 makes them as the frame is emulated,
 * and what the m68k has taken reaches Core 1 up to a frame late. */
#define MD_FM_FILL_TARGET 1024u

/* Output level: the six channels' sum (+-49152) to 8 bits. */
#define MD_FM_SHIFT 7

#define FIFO_MASK (CART_AUDIO_FIFO_SIZE - 1u)

static uint32_t s_queue[Q_SIZE];
static volatile uint32_t s_q_head; /* Core 0 writes */
static volatile uint32_t s_q_tail; /* Core 1 writes */
static volatile uint32_t s_reset_mclock, s_reset_frame_mclk;
static volatile uint16_t s_cons; /* the m68k's read index */
static bool s_running;

/* Core 1's own. */
static volatile uint8_t *s_fifo;      /* the FIFO, as the RP sees it */
static volatile uint16_t *s_prod_reg; /* where the m68k reads s_prod */
static uint16_t s_prod;               /* the next sample to write */
static bool s_muted;

static inline void push(uint32_t e) {
  const uint32_t head = s_q_head;
  if (head - s_q_tail >= Q_SIZE) return; /* full: Core 1 is far behind */
  s_queue[head & (Q_SIZE - 1u)] = e;
  __dmb();
  s_q_head = head + 1u;
  __sev(); /* Core 1 waits for events when the queue is empty */
}

void md_fm_write(unsigned int addr, unsigned int v, int mclk) {
  if (!s_running) return;
  if (mclk < 0) mclk = 0;
  uint32_t t = (uint32_t)mclk >> Q_TIME_SHIFT;
  if (t > 0x3FFFu) t = 0x3FFFu;
  push((t << 17) | ((addr & 0x1FFu) << 8) | (v & 0xFFu));
}

void md_fm_frame_end(int frame_mclk) {
  if (!s_running) return;
  push(Q_MARK | (Q_FRAME_END << Q_KIND_SHIFT) |
       (((uint32_t)frame_mclk >> Q_TIME_SHIFT) & Q_ARG_MASK));
}

void md_fm_reset(uint32_t mclock, uint32_t frame_mclk) {
  s_reset_mclock = mclock;
  s_reset_frame_mclk = frame_mclk;
  if (!s_running) return;
  __dmb();
  push(Q_MARK | (Q_RESET << Q_KIND_SHIFT));
}

void md_fm_set_mute(bool mute) {
  static int8_t last = -1;
  if (!s_running || last == (int8_t)mute) return;
  last = (int8_t)mute;
  push(Q_MARK | (Q_MUTE << Q_KIND_SHIFT) | (mute ? 1u : 0u));
}

void md_fm_consumed(uint8_t index8) { s_cons = (uint16_t)(index8 << 3); }

/* ------------------------------- Core 1 ---------------------------------- */

static inline uint32_t fifo_fill(void) {
  return (uint32_t)(s_prod - s_cons) & FIFO_MASK;
}

/* Samples go in as the m68k reads them: byte k on its side is byte k ^ 1
 * here, as the cart bus carries the region as big-endian words. */
static void __not_in_flash_func(emit)(const int32_t *buf, int n) {
  uint32_t room = (CART_AUDIO_FIFO_SIZE - 8u) - fifo_fill();
  if ((uint32_t)n > room) n = (int)room; /* the m68k is not taking them */
  uint16_t p = s_prod;
  for (int i = 0; i < n; i++) {
    int32_t s = s_muted ? 0 : (buf[i] >> MD_FM_SHIFT);
    if (s > 127) s = 127;
    else if (s < -128) s = -128;
    s_fifo[(p & FIFO_MASK) ^ 1u] = (uint8_t)s;
    p++;
  }
  s_prod = p;
  __dmb();
  *s_prod_reg = (uint16_t)(p & FIFO_MASK);
}

static void __not_in_flash_func(render)(int n) {
  int32_t buf[64];
  while (n > 0) {
    const int k = n > 64 ? 64 : n;
    ym2612_fm_update(buf, k);
    emit(buf, k);
    n -= k;
  }
}

static void __not_in_flash_func(core1_main)(void) {
  uint32_t frame_t = 0;  /* the frame's length, in queue time units */
  uint32_t nominal = 0;  /* samples in a frame at the console's rate */
  uint32_t samples = 0;  /* samples this frame is given */
  uint32_t cursor = 0;   /* samples rendered of it so far */
  int32_t avg16 = (int32_t)(MD_FM_FILL_TARGET << 4); /* the fill, averaged, x16 */
  bool ready = false;

  for (;;) {
    const uint32_t tail = s_q_tail;
    if (tail == s_q_head) {
      __wfe();
      continue;
    }
    __dmb();
    const uint32_t e = s_queue[tail & (Q_SIZE - 1u)];
    s_q_tail = tail + 1u;

    if (!(e & Q_MARK)) {
      if (!ready) continue;
      uint32_t pos = (((e >> 17) & 0x3FFFu) * samples) / frame_t;
      if (pos > samples) pos = samples;
      if (pos > cursor) {
        render((int)(pos - cursor));
        cursor = pos;
      }
      ym2612_fm_write((e >> 8) & 0x1FFu, e & 0xFFu);
      continue;
    }

    switch ((e >> Q_KIND_SHIFT) & 7u) {
      case Q_RESET: {
        const uint32_t mclock = s_reset_mclock;
        ym2612_fm_init(mclock / 7u, MD_FM_RATE);
        frame_t = s_reset_frame_mclk >> Q_TIME_SHIFT;
        nominal = (uint32_t)(((uint64_t)s_reset_frame_mclk * MD_FM_RATE) /
                             mclock);
        samples = nominal;
        cursor = 0;
        ready = frame_t != 0 && nominal != 0;
        break;
      }
      case Q_MUTE:
        s_muted = (e & 1u) != 0;
        break;
      case Q_FRAME_END:
        if (!ready) break;
        if (samples > cursor) render((int)(samples - cursor));
        cursor = 0;
        if ((e & Q_ARG_MASK) != 0) frame_t = e & Q_ARG_MASK;
        {
          /* Steer the next frame's length towards the target fill; after
           * a pause (the menu) the FIFO is empty, so prime it with
           * silence rather than slow the music down to fill it. */
          const uint32_t fill = fifo_fill();
          if (fill < nominal / 4u) {
            int32_t zero[64];
            memset(zero, 0, sizeof(zero));
            int n = (int)(MD_FM_FILL_TARGET - nominal / 2u - fill);
            while (n > 0) {
              const int k = n > 64 ? 64 : n;
              emit(zero, k);
              n -= k;
            }
            avg16 = (int32_t)(fifo_fill() << 4);
          }
          /* From the fill averaged over ~16 frames: what the m68k has
           * taken reaches us up to a frame late, so one reading can be a
           * VBL's worth (~500) out, and steering by it wobbles the tempo. */
          avg16 += ((int32_t)(fifo_fill() << 4) - avg16) >> 4;
          const int32_t err = (int32_t)MD_FM_FILL_TARGET - (avg16 >> 4);
          int32_t next = (int32_t)nominal + err / 8;
          if (next < (int32_t)(nominal * 7u / 8u)) next = (int32_t)(nominal * 7u / 8u);
          if (next > (int32_t)(nominal * 2u)) next = (int32_t)(nominal * 2u);
          samples = (uint32_t)next;
        }
        break;
      default:
        break;
    }
  }
}

static void start_core1(void) {
  s_q_head = s_q_tail = 0;
  s_running = true;
  multicore_launch_core1(core1_main);
  /* The chip as it was told last (a cartridge loaded meanwhile). */
  if (s_reset_mclock) md_fm_reset(s_reset_mclock, s_reset_frame_mclk);
}

void md_fm_init(void) {
  uint8_t *cart = (uint8_t *)&__rom_in_ram_start__;
  s_fifo = cart + CART_AUDIO_FIFO_OFFSET;
  s_prod_reg = (volatile uint16_t *)(cart + CART_AUDIO_PROD_OFFSET);
  /* The FIFO is silence already: emul_start() erased the region. */
  s_prod = 0;
  *s_prod_reg = 0;
  s_cons = 0;
  start_core1();
  DPRINTF("FM: Core 1 started, %u Hz\n", MD_FM_RATE);
}

void md_fm_stop(void) {
  if (!s_running) return;
  s_running = false;
  multicore_reset_core1();
}

void md_fm_start(void) {
  if (s_running || !s_fifo) return;
  start_core1();
}

#endif /* MD_FM */
