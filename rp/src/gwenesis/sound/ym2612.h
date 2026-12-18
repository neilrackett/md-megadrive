/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * MD/MegaDrive: the YM2612 as registers and timers only.
 *
 * Upstream pico-megadrive never ran the FM synthesis (its ym2612_run
 * was commented out), so the chip only ever answered status reads. This
 * keeps that, adds the two timers so a sound driver that waits on them
 * sees them overflow, and keeps the register file and key state. Each
 * data write is also handed, with its time, to md_fm.c, which synthesises
 * the sound on Core 1 (ym2612_fm.c). The entry points keep Gwenesis's
 * names so the bus and Z80 glue are unchanged.
 */
#ifndef _H_YM2612_
#define _H_YM2612_

#include <stdint.h>

typedef struct {
  uint8_t regs[2][256]; /* last value written to each register, per part */
  uint8_t key[6];       /* operator key-on bits (reg $28 bits 7-4), per channel */
  uint16_t address;     /* latched register, bit 8 = part II */
  uint8_t status;       /* bit 0 timer A overflowed, bit 1 timer B */
  int clock;            /* master clock the timers have been run to */
  int ta_left;          /* master clocks to the next timer A overflow */
  int tb_left;          /* ... timer B */
} ym2612_state_t;

extern ym2612_state_t gwenesis_ym2612;

void YM2612Init(void);
void YM2612Config(unsigned char dac_bits);
void YM2612ResetChip(void);
void YM2612Write(unsigned int a, unsigned int v, int target);
unsigned int YM2612Read(int target);
void ym2612_run(int target);

/* MD/MegaDrive: end of an emulated frame of `frame_clocks` master clocks.
 * Runs the timers to it and makes the next frame's clocks start at 0. */
void ym2612_frame_end(int frame_clocks);

#endif /* _H_YM2612_ */
