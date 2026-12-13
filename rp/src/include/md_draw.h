/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_draw.h
 * Description: Drawing straight into the cartridge framebuffer.
 *
 * The framebuffer the m68k copies is ST low resolution -- 320x200, four
 * interleaved bitplanes, 16 pixels to a group of four words -- laid out
 * in the chunk-reversed order the m68k's MOVEM copy expects (see
 * "Framebuffer chunk layout" in cart_shared.h). There is no room in RAM
 * for a chunky copy of it, so everything here writes the bitplanes in
 * place: the menu, the loading screen and the timings readout, and the
 * emulator's scanlines (md_video.c), which arrive already converted.
 *
 * Only write between fb_frame_acquire() and fb_frame_publish() (fb.h):
 * outside that window the m68k may be copying the framebuffer.
 */

#ifndef MD_DRAW_H
#define MD_DRAW_H

#include <stdbool.h>
#include <stdint.h>

#include "fb_font.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MD_FB_W 320
#define MD_FB_H 200
#define MD_FB_ROW_BYTES 160
#define MD_CELL_W 8
#define MD_CELL_H 8

extern const struct FB_FONT font8x8; /* font8x8.h, instantiated in md_draw.c */

/* Address of the 16-pixel group holding natural byte offset `off`
 * (a multiple of 8) of the ST screen image. */
uint16_t *md_draw_group(uint32_t off);

/* Copy one converted scanline (160 bytes of bitplanes, natural order)
 * into the framebuffer at row `y`. */
void md_draw_put_row(int y, const uint16_t *planar);

/* Every pixel to `pen`. */
void md_draw_clear(uint8_t pen);

/* Solid rectangle, clipped to the screen. */
void md_draw_fill_rect(int x, int y, int w, int h, uint8_t pen);

/* One pixel; off-screen is ignored. */
void md_draw_pixel(int x, int y, uint8_t pen);

/* Text in font8x8, transparent background. `x` is the left edge, the
 * centre or the right edge according to `align`. */
void md_draw_text(int x, int y, uint8_t pen, const char *s,
                  enum FONT_ALIGNMENT align);

/* Text turned a quarter-turn anticlockwise, reading upwards from
 * `y_bottom`, as on a MiSTer OSD strip. */
void md_draw_text_up(int x, int y_bottom, uint8_t pen, const char *s);

/* Pixel width of `s` in font8x8. */
int md_draw_text_width(const char *s);

#ifdef __cplusplus
}
#endif

#endif /* MD_DRAW_H */
