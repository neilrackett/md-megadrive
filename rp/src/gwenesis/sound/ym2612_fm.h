/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * MD/MegaDrive: the YM2612's FM synthesis (ym2612_fm.c), driven from
 * Core 1 by md_fm.c. The bus still talks to ym2612.c, the registers and
 * timers the games poll; this only makes the sound.
 */
#ifndef YM2612_FM_H
#define YM2612_FM_H

#include <stdint.h>

/* Set up for a chip clocked at `clock` Hz (the master clock / 7),
 * rendering `rate` samples a second, and reset it. */
void ym2612_fm_init(uint32_t clock, uint32_t rate);

/* The chip's power-on state. */
void ym2612_fm_reset(void);

/* A data write to register `addr` (bit 8: part II). */
void ym2612_fm_write(unsigned int addr, unsigned int v);

/* Render `length` mono samples: the six channels' 14-bit outputs summed
 * (+-49152 at most). */
void ym2612_fm_update(int32_t *buffer, int length);

#endif
