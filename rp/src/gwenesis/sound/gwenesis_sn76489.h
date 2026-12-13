/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * MD/MegaDrive: the SN76489 PSG as register state only.
 *
 * Gwenesis synthesised the PSG into a sample buffer. MD/MegaDrive does
 * not make samples at all: the ST's own YM2149 is a square-wave PSG of
 * the same family, so the front-end (md_sound.c) reads the registers
 * kept here once a frame and drives the YM with them. The entry points
 * keep Gwenesis's names so the bus, VDP and Z80 glue are unchanged.
 */
#ifndef _GWENESIS_SN76489_H_
#define _GWENESIS_SN76489_H_

#include <stdint.h>

/* Register file, as the chip latches it:
 *   [0] tone 0 period (10 bits)   [1] tone 0 attenuation (4 bits)
 *   [2] tone 1 period             [3] tone 1 attenuation
 *   [4] tone 2 period             [5] tone 2 attenuation
 *   [6] noise control (3 bits)    [7] noise attenuation
 * Attenuation 15 is silence. */
typedef struct {
  uint16_t regs[8];
  uint8_t latched; /* register the next data byte goes to */
} sn76489_state_t;

extern sn76489_state_t gwenesis_sn76489;

void gwenesis_SN76489_Init(int PSGClockValue, int SamplingRate, int freq_divisor);
void gwenesis_SN76489_Reset(void);
void gwenesis_SN76489_Write(int data, int target);

#endif /* _GWENESIS_SN76489_H_ */
