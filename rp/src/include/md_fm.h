/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_fm.h
 * Description: The YM2612's FM sound, synthesised on Core 1 and played by
 *              the ST's DMA sound.
 *
 * The bus hands every YM2612 data write to md_fm_write() with its time in
 * the frame (master clocks), and the frame's end to md_fm_frame_end().
 * Both go on a queue to Core 1, which renders the chip (ym2612_fm.c) up
 * to each write's time, so a DAC sample lands where the game wrote it,
 * and puts the samples, signed 8-bit at MD_FM_RATE, in the shared
 * region's audio FIFO (CART_AUDIO_FIFO_OFFSET) for the m68k to play.
 *
 * The m68k reports what it has taken (md_fm_consumed()). Each frame's
 * sample count is steered to keep the FIFO near MD_FM_FILL_TARGET:
 * stretched when the emulation runs slow (the tempo follows the game's,
 * the pitch is the chip's), shortened when it runs ahead.
 *
 * Off (MD_FM 0 at build time) every call is a no-op and Core 1 is never
 * started.
 */
#ifndef MD_FM_H
#define MD_FM_H

#include <stdbool.h>
#include <stdint.h>

#ifndef MD_FM
#define MD_FM 1
#endif

/* The STE's DMA sound at its 25 kHz setting (8 MHz / 320). */
#define MD_FM_RATE 25033u

#if MD_FM
/* Start Core 1. Once, at boot. */
void md_fm_init(void);

/* Stop Core 1 (flash programming), and start it again. */
void md_fm_stop(void);
void md_fm_start(void);

/* A new cartridge or a reset: the chip's power-on state, for a console of
 * master clock `mclock` Hz and `frame_mclk` master clocks a frame. */
void md_fm_reset(uint32_t mclock, uint32_t frame_mclk);

/* A data write to register `addr` (bit 8: part II), `mclk` master clocks
 * into the frame. */
void md_fm_write(unsigned int addr, unsigned int v, int mclk);

/* The end of a frame of `frame_mclk` master clocks. */
void md_fm_frame_end(int frame_mclk);

/* Silence the output (the SOUND setting, the menu). The chip keeps
 * running, so the music picks up where it is. */
void md_fm_set_mute(bool mute);

/* From the ROM3 window: the m68k's FIFO read index / 8. */
void md_fm_consumed(uint8_t index8);
#else
static inline void md_fm_init(void) {}
static inline void md_fm_stop(void) {}
static inline void md_fm_start(void) {}
static inline void md_fm_reset(uint32_t mclock, uint32_t frame_mclk) {
  (void)mclock;
  (void)frame_mclk;
}
static inline void md_fm_write(unsigned int addr, unsigned int v, int mclk) {
  (void)addr;
  (void)v;
  (void)mclk;
}
static inline void md_fm_frame_end(int frame_mclk) { (void)frame_mclk; }
static inline void md_fm_set_mute(bool mute) { (void)mute; }
static inline void md_fm_consumed(uint8_t index8) { (void)index8; }
#endif

#endif /* MD_FM_H */
