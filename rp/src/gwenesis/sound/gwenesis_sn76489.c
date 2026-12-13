/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * MD/MegaDrive: SN76489 register file, written by the 68000 (via the VDP
 * port at $C00011) and the Z80 (at $7F11). See gwenesis_sn76489.h.
 */
#include "gwenesis_sn76489.h"

#include <string.h>

sn76489_state_t gwenesis_sn76489;

void gwenesis_SN76489_Init(int PSGClockValue, int SamplingRate,
                           int freq_divisor) {
  (void)PSGClockValue;
  (void)SamplingRate;
  (void)freq_divisor;
  gwenesis_SN76489_Reset();
}

void gwenesis_SN76489_Reset(void) {
  memset(&gwenesis_sn76489, 0, sizeof(gwenesis_sn76489));
  /* All four channels silent, as the chip powers up in practice. */
  gwenesis_sn76489.regs[1] = 15;
  gwenesis_sn76489.regs[3] = 15;
  gwenesis_sn76489.regs[5] = 15;
  gwenesis_sn76489.regs[7] = 15;
}

void gwenesis_SN76489_Write(int data, int target) {
  (void)target; /* only the state at the end of the frame is used */
  sn76489_state_t *s = &gwenesis_sn76489;
  if (data & 0x80) {
    /* Latch/data byte: register in bits 6-4, low four bits of data. */
    const int r = (data >> 4) & 7;
    s->latched = (uint8_t)r;
    if (r == 0 || r == 2 || r == 4) {
      s->regs[r] = (uint16_t)((s->regs[r] & 0x3F0) | (data & 0x0F));
    } else {
      s->regs[r] = (uint16_t)(data & 0x0F);
    }
  } else {
    /* Data byte: the upper six bits of a tone period, or a whole
     * attenuation/noise value for the other registers. */
    const int r = s->latched;
    if (r == 0 || r == 2 || r == 4) {
      s->regs[r] = (uint16_t)((s->regs[r] & 0x00F) | ((data & 0x3F) << 4));
    } else {
      s->regs[r] = (uint16_t)(data & 0x0F);
    }
  }
}
