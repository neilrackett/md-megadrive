/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_sound.c
 * Description: The Mega Drive's SN76489 PSG on the ST's YM2149. See
 *              md_sound.h.
 */

#include "md_sound.h"

#include <stdint.h>

#include "cart_shared.h"
#include "constants.h"

#include "gwenesis/sound/gwenesis_sn76489.h"

/* YM period = PSG period x 4 MHz / PSG clock (the PSG divides its clock
 * by 32 for a tone, the ST's 2 MHz YM by 16), in 16.16 fixed point.
 * PSG clock = master clock / 15: 3,579,545 Hz NTSC, 3,546,894 Hz PAL. */
#define SCALE_NTSC 73233u /* 1.11746 */
#define SCALE_PAL 73907u  /* 1.12775 */

#define YM_MIXER_PORTS 0xC0u /* both I/O ports outputs, as TOS has them */

static uint32_t s_scale = SCALE_PAL;
static int s_noise_ch = 2; /* YM channel the noise was last put on */
static volatile uint16_t *s_regs;

static void publish(const uint8_t r[CART_YM_REGS_COUNT]) {
  /* Register N is byte N on the m68k side: word i is r[2i] << 8 |
   * r[2i+1] (cart_shared.h). */
  for (int i = 0; i < 6; i++) {
    const uint16_t hi = r[2 * i];
    const uint16_t lo = (2 * i + 1 < CART_YM_REGS_COUNT) ? r[2 * i + 1] : 0;
    s_regs[i] = (uint16_t)((hi << 8) | lo);
  }
}

void md_sound_init(void) {
  s_regs = (volatile uint16_t *)((uint8_t *)&__rom_in_ram_start__ +
                                 CART_YM_REGS_OFFSET);
  md_sound_frame(false);
}

void md_sound_set_pal(bool pal) { s_scale = pal ? SCALE_PAL : SCALE_NTSC; }

/* PSG attenuation (2 dB a step, 15 = off) -> YM volume (~3 dB a step,
 * 0 = off). */
static inline uint8_t ym_volume(unsigned att) {
  if (att >= 15) return 0;
  return (uint8_t)(15 - (2 * att + 1) / 3);
}

static inline unsigned ym_period(unsigned n) {
  unsigned p = (unsigned)(((uint32_t)n * s_scale + 0x8000u) >> 16);
  if (p < 1) p = 1;
  if (p > 0xFFF) p = 0xFFF;
  return p;
}

void md_sound_frame(bool audible) {
  uint8_t r[CART_YM_REGS_COUNT] = {0};
  uint8_t mixer = YM_MIXER_PORTS | 0x3F; /* everything off */

  if (audible) {
    const uint16_t *psg = gwenesis_sn76489.regs;
    unsigned att[3];

    for (int ch = 0; ch < 3; ch++) {
      const unsigned n = psg[2 * ch] & 0x3FF;
      att[ch] = psg[2 * ch + 1] & 15;
      /* A period of 0 or 1 holds the output high: games use it with
       * volume writes to play samples, far faster than once a frame,
       * so it is left silent. */
      if (n <= 1) att[ch] = 15;
      const unsigned p = ym_period(n);
      r[2 * ch] = (uint8_t)(p & 0xFF);
      r[2 * ch + 1] = (uint8_t)(p >> 8);
      r[8 + ch] = ym_volume(att[ch]);
      if (r[8 + ch]) mixer &= (uint8_t)~(1u << ch);
    }

    const unsigned natt = psg[7] & 15;
    if (natt < 15) {
      /* Noise shift rate = PSG clock / (32 x 16, 32, 64), or tone 2's. */
      const unsigned ctrl = psg[6];
      const unsigned rate = ctrl & 3;
      const unsigned n = (rate == 3) ? (psg[4] & 0x3FF) : (16u << rate);

      /* The quietest channel takes the noise; on a tie, the one it was
       * on last, then channel C (tone 2, which rate 3 borrows and which
       * games therefore tend to mute). */
      int ch = s_noise_ch;
      for (int c = 2; c >= 0; c--)
        if (att[c] > att[ch]) ch = c;
      if (natt < att[ch]) {
        s_noise_ch = ch;
        const unsigned np = ym_period(n);
        if (ctrl & 4) {
          /* White noise. */
          r[6] = (uint8_t)(np > 31 ? 31 : np);
          mixer |= (uint8_t)(1u << ch);              /* its tone off */
          mixer &= (uint8_t)~(1u << (3 + ch));       /* noise on */
        } else {
          /* Periodic noise: a buzz at 1/16 of the shift rate. */
          const unsigned p = (np * 16u > 0xFFF) ? 0xFFF : np * 16u;
          r[2 * ch] = (uint8_t)(p & 0xFF);
          r[2 * ch + 1] = (uint8_t)(p >> 8);
          mixer &= (uint8_t)~(1u << ch);
        }
        r[8 + ch] = ym_volume(natt);
      }
    }
  }

  r[7] = mixer;
  publish(r);
}
