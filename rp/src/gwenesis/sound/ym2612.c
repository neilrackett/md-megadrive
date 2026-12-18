/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * MD/MegaDrive: YM2612 registers and timers. See ym2612.h.
 */
#include "ym2612.h"

#include <string.h>

#include "md_fm.h"

/* The timers count FM samples: 144 YM2612 clocks, the YM2612 running at
 * the master clock / 7. Timer A overflows after (1024 - NA) samples,
 * timer B after (256 - NB) * 16. */
#define YM_SAMPLE_MCLK (144 * 7)

ym2612_state_t gwenesis_ym2612;

static int timer_a_period(void) {
  const ym2612_state_t *y = &gwenesis_ym2612;
  const int na = (y->regs[0][0x24] << 2) | (y->regs[0][0x25] & 3);
  return (1024 - na) * YM_SAMPLE_MCLK;
}

static int timer_b_period(void) {
  return (256 - gwenesis_ym2612.regs[0][0x26]) * 16 * YM_SAMPLE_MCLK;
}

void YM2612Init(void) {
  memset(&gwenesis_ym2612, 0, sizeof(gwenesis_ym2612));
}

void YM2612Config(unsigned char dac_bits) { (void)dac_bits; }

void YM2612ResetChip(void) {
  const int clock = gwenesis_ym2612.clock;
  memset(&gwenesis_ym2612, 0, sizeof(gwenesis_ym2612));
  gwenesis_ym2612.clock = clock;
}

/* One timer: count down by `elapsed`; on overflow set its status flag
 * (if the mode register lets it) and reload, however many periods
 * passed. */
static void run_timer(int *left, int period, int elapsed, int flag_enable,
                      uint8_t flag) {
  *left -= elapsed;
  if (*left <= 0) {
    if (flag_enable) gwenesis_ym2612.status |= flag;
    *left += ((-*left) / period + 1) * period;
  }
}

void ym2612_run(int target) {
  ym2612_state_t *y = &gwenesis_ym2612;
  if (target <= y->clock) return;
  const int elapsed = target - y->clock;
  y->clock = target;
  const uint8_t mode = y->regs[0][0x27];
  if (mode & 0x01) run_timer(&y->ta_left, timer_a_period(), elapsed, mode & 0x04, 0x01);
  if (mode & 0x02) run_timer(&y->tb_left, timer_b_period(), elapsed, mode & 0x08, 0x02);
}

void ym2612_frame_end(int frame_clocks) {
  ym2612_run(frame_clocks);
  gwenesis_ym2612.clock -= frame_clocks;
}

static void write_mode(unsigned int v) {
  ym2612_state_t *y = &gwenesis_ym2612;
  const uint8_t old = y->regs[0][0x27];
  /* A timer reloads when its load bit goes from 0 to 1. */
  if ((v & 0x01) && !(old & 0x01)) y->ta_left = timer_a_period();
  if ((v & 0x02) && !(old & 0x02)) y->tb_left = timer_b_period();
  /* Bits 4 and 5 clear the overflow flags. */
  y->status &= (uint8_t)~((v >> 4) & 0x03);
  y->regs[0][0x27] = (uint8_t)v;
}

void YM2612Write(unsigned int a, unsigned int v, int target) {
  ym2612_state_t *y = &gwenesis_ym2612;
  ym2612_run(target);
  v &= 0xFF;
  switch (a & 3) {
    case 0: y->address = (uint16_t)v; break;
    case 2: y->address = (uint16_t)(v | 0x100); break;
    default: {
      const unsigned int addr = y->address;
      /* The sound itself is Core 1's (md_fm.c), at this write's time. */
      md_fm_write(addr, v, target);
      if (addr == 0x27) {
        write_mode(v);
      } else if (addr == 0x28) {
        /* Key on/off: channel in bits 2-0 (0-2, then 4-6 for 3-5). */
        const unsigned int c = v & 7;
        if ((c & 3) != 3) y->key[(c & 3) + ((c & 4) ? 3 : 0)] = (uint8_t)(v >> 4);
        y->regs[0][0x28] = (uint8_t)v;
      } else {
        y->regs[addr >> 8][addr & 0xFF] = (uint8_t)v;
      }
      break;
    }
  }
}

unsigned int YM2612Read(int target) {
  ym2612_run(target);
  return gwenesis_ym2612.status; /* never busy */
}
