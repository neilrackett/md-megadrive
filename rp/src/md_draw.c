/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_draw.c
 * Description: The menu's drawing, a row at a time, and 16-colour rows
 *              into the cartridge framebuffer. See md_draw.h.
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

/* The row being drawn on, and which row of the screen it is. */
static uint8_t *s_row;
static int s_y = -1;

void md_draw_target(uint8_t *pens, int y) {
  s_row = pens;
  s_y = y;
}

void md_draw_fill_rect(int x, int y, int w, int h, uint8_t pen) {
  if (s_y < y || s_y >= y + h) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > MD_FB_W) w = MD_FB_W - x;
  if (w > 0) memset(s_row + x, pen, (size_t)w);
}

void md_draw_pixel(int x, int y, uint8_t pen) {
  if (y == s_y && x >= 0 && x < MD_FB_W) s_row[x] = pen;
}

int md_draw_text_width(const char *s) {
  return (int)strlen(s) * font8x8.w;
}

void md_draw_text(int x, int y, uint8_t pen, const char *s,
                  enum FONT_ALIGNMENT align) {
  const struct FB_FONT *f = &font8x8;
  const int gy = s_y - y; /* the glyph row on this screen row */
  if (gy < 0 || gy >= f->h) return;
  if (align == FONT_ALIGN_CENTER) x -= md_draw_text_width(s) / 2;
  else if (align == FONT_ALIGN_RIGHT) x -= md_draw_text_width(s);

  for (; *s; s++, x += f->w) {
    const int ch = (unsigned char)*s - f->first_char;
    if (ch < 0 || ch >= f->num_chars) continue;
    /* A glyph row's leftmost pixel is bit 0. */
    const unsigned bits = f->data[ch * f->h + gy];
    for (int gx = 0; bits >> gx; gx++)
      if (bits & (1u << gx)) md_draw_pixel(x + gx, s_y, pen);
  }
}

void md_draw_text_up(int x, int y_bottom, uint8_t pen, const char *s) {
  /* Glyph pixel (gx, gy) of the character whose baseline is at y_bottom
   * lands at (x + gy, y_bottom - gx): this screen row is glyph column
   * y_bottom - s_y of the one character, if any, that covers it. */
  const struct FB_FONT *f = &font8x8;
  for (; *s; s++, y_bottom -= f->w) {
    const int gx = y_bottom - s_y;
    if (gx < 0 || gx >= f->w) continue;
    const int ch = (unsigned char)*s - f->first_char;
    if (ch < 0 || ch >= f->num_chars) continue;
    const unsigned char *glyph = &f->data[ch * f->h];
    for (int gy = 0; gy < f->h; gy++)
      if (glyph[gy] & (1u << gx)) md_draw_pixel(x + gy, s_y, pen);
  }
}
