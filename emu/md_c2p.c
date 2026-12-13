/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_c2p.c
 * Description: The host build's stand-in for md_c2p_asm.S, which is
 *              Thumb assembly: pens [src, src_end) as 16-pixel blocks of
 *              four plane words, the leftmost pixel in bit 15.
 */

#include <stdint.h>
#include <string.h>

void md_c2p(uint16_t *dst, const uint8_t *src, const uint8_t *src_end) {
  for (; src < src_end; src += 16, dst += 4) {
    uint16_t planes[4] = {0, 0, 0, 0};
    for (unsigned i = 0; i < 16; i++) {
      for (unsigned k = 0; k < 4; k++) {
        planes[k] |= (uint16_t)(((src[i] >> k) & 1u) << (15u - i));
      }
    }
    memcpy(dst, planes, sizeof(planes));
  }
}
