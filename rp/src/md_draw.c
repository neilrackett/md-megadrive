/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_draw.c
 * Description: Bitplane drawing into the cartridge framebuffer. See
 *              md_draw.h.
 */

#include "md_draw.h"

#include <string.h>

#include "cart_shared.h"
#include "constants.h"
#include "font8x8.h" /* defines `font8x8`; included from this file only */

static inline uint8_t *cart_fb(void) {
  return (uint8_t *)&__rom_in_ram_start__ + CART_FRAMEBUFFER_OFFSET;
}

/* Natural image offset -> offset in the cart framebuffer. The main body
 * is in 48-byte chunks stored last-first (the m68k's predecrement MOVEM
 * puts them back); the 32-byte tail is in natural order. */
static inline uint32_t cart_offset(uint32_t off) {
  if (off >= CART_FB_CHUNK_COVERED) return off;
  const uint32_t k = off / CART_FB_CHUNK_BYTES;
  const uint32_t r = off - k * CART_FB_CHUNK_BYTES;
  return (CART_FB_CHUNK_COUNT - 1u - k) * CART_FB_CHUNK_BYTES + r;
}

uint16_t *md_draw_group(uint32_t off) {
  return (uint16_t *)(cart_fb() + cart_offset(off));
}

void __not_in_flash_func(md_draw_put_row)(int y, const uint16_t *planar) {
  /* A row is 160 bytes from a multiple of 16, and chunks are 48 bytes,
   * so it splits into at most five pieces, each a whole number of
   * 16-byte runs: copy them a word at a time. */
  uint32_t off = (uint32_t)y * MD_FB_ROW_BYTES;
  const uint32_t end = off + MD_FB_ROW_BYTES;
  const uint32_t *src = (const uint32_t *)planar;
  while (off < end) {
    uint32_t run;
    if (off >= CART_FB_CHUNK_COVERED) {
      run = end - off;
    } else {
      run = CART_FB_CHUNK_BYTES - (off % CART_FB_CHUNK_BYTES);
      if (run > end - off) run = end - off;
    }
    uint32_t *dst = (uint32_t *)(cart_fb() + cart_offset(off));
    for (uint32_t i = 0; i < run / 4u; i++) dst[i] = *src++;
    off += run;
  }
}

void md_draw_clear(uint8_t pen) {
  /* Every group is the same, so the chunk order does not matter. */
  const uint32_t lo = ((pen & 1) ? 0xFFFFu : 0u) | ((pen & 2) ? 0xFFFF0000u : 0u);
  const uint32_t hi = ((pen & 4) ? 0xFFFFu : 0u) | ((pen & 8) ? 0xFFFF0000u : 0u);
  uint32_t *p = (uint32_t *)cart_fb();
  for (uint32_t i = 0; i < CART_FRAMEBUFFER_SIZE / 8u; i++) {
    p[2 * i] = lo;
    p[2 * i + 1] = hi;
  }
}

/* Set the pixels in `mask` of the group at natural offset `off` to `pen`. */
static inline void group_apply(uint32_t off, uint16_t mask, uint8_t pen) {
  uint16_t *g = md_draw_group(off);
  for (int k = 0; k < 4; k++) {
    if (pen & (1u << k)) g[k] |= mask;
    else g[k] &= (uint16_t)~mask;
  }
}

void md_draw_fill_rect(int x, int y, int w, int h, uint8_t pen) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > MD_FB_W) w = MD_FB_W - x;
  if (y + h > MD_FB_H) h = MD_FB_H - y;
  if (w <= 0 || h <= 0) return;
  const int x1 = x + w; /* exclusive */
  for (int row = y; row < y + h; row++) {
    const uint32_t base = (uint32_t)row * MD_FB_ROW_BYTES;
    for (int gx = x >> 4; gx <= (x1 - 1) >> 4; gx++) {
      const int g0 = gx << 4;
      const int a = (x > g0) ? x - g0 : 0;          /* first pixel in group */
      const int b = (x1 < g0 + 16) ? x1 - g0 : 16;  /* one past the last    */
      const uint16_t mask =
          (uint16_t)((0xFFFFu >> a) & (0xFFFFu << (16 - b)));
      group_apply(base + (uint32_t)gx * 8u, mask, pen);
    }
  }
}

void md_draw_pixel(int x, int y, uint8_t pen) {
  if (x < 0 || y < 0 || x >= MD_FB_W || y >= MD_FB_H) return;
  group_apply((uint32_t)y * MD_FB_ROW_BYTES + (uint32_t)(x >> 4) * 8u,
              (uint16_t)(0x8000u >> (x & 15)), pen);
}

int md_draw_text_width(const char *s) {
  return (int)strlen(s) * font8x8.w;
}

/* Bits of a glyph row, leftmost pixel in bit 0, reversed so the leftmost
 * pixel is bit 7 -- the order the bitplanes hold them in. */
static inline uint32_t reverse8(uint32_t v) {
  v = ((v & 0xF0u) >> 4) | ((v & 0x0Fu) << 4);
  v = ((v & 0xCCu) >> 2) | ((v & 0x33u) << 2);
  v = ((v & 0xAAu) >> 1) | ((v & 0x55u) << 1);
  return v;
}

void md_draw_text(int x, int y, uint8_t pen, const char *s,
                  enum FONT_ALIGNMENT align) {
  const struct FB_FONT *f = &font8x8;
  if (align == FONT_ALIGN_CENTER) x -= md_draw_text_width(s) / 2;
  else if (align == FONT_ALIGN_RIGHT) x -= md_draw_text_width(s);

  for (; *s; s++, x += f->w) {
    const int ch = (unsigned char)*s - f->first_char;
    if (ch < 0 || ch >= f->num_chars) continue;
    if (x <= -f->w || x >= MD_FB_W) continue;
    const unsigned char *glyph = &f->data[ch * f->h];
    for (int gy = 0; gy < f->h; gy++) {
      const int row = y + gy;
      if (row < 0 || row >= MD_FB_H || glyph[gy] == 0) continue;
      if (x < 0 || x + 8 > MD_FB_W) {
        /* Clipped at a screen edge: one pixel at a time. */
        for (int gx = 0; gx < 8; gx++)
          if (glyph[gy] & (1u << gx)) md_draw_pixel(x + gx, row, pen);
        continue;
      }
      /* The eight pixels span at most two groups: place them in a
       * 32-bit window whose top half is the first group. */
      const uint32_t m = reverse8(glyph[gy]) << (24 - (x & 15));
      const uint32_t off = (uint32_t)row * MD_FB_ROW_BYTES + (uint32_t)(x >> 4) * 8u;
      if (m >> 16) group_apply(off, (uint16_t)(m >> 16), pen);
      if (m & 0xFFFFu) group_apply(off + 8u, (uint16_t)m, pen);
    }
  }
}

void md_draw_text_up(int x, int y_bottom, uint8_t pen, const char *s) {
  const struct FB_FONT *f = &font8x8;
  for (; *s; s++, y_bottom -= f->w) {
    const int ch = (unsigned char)*s - f->first_char;
    if (ch < 0 || ch >= f->num_chars) continue;
    const unsigned char *glyph = &f->data[ch * f->h];
    for (int gy = 0; gy < f->h; gy++) {
      for (int gx = 0; gx < f->w; gx++) {
        if (glyph[gy] & (1u << gx)) md_draw_pixel(x + gy, y_bottom - gx, pen);
      }
    }
  }
}
