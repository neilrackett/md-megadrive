/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_draw.h
 * Description: The menu's drawing, a row at a time, and 16-colour rows
 *              into the cartridge framebuffer.
 *
 * There is no room in RAM for a frame, in either of the ST's formats, so
 * the menu, the loading screen and the timings readout are drawn onto
 * each row of a frame as it is converted (md_video.c): md_draw_target()
 * names the row -- its pens, one byte a pixel -- and every call below
 * then draws only what falls on it. The coordinates are those of a
 * 320x200 screen; md_video places that on taller ones.
 *
 * md_draw_put_row() is the other half: a 16-colour row, already in
 * bitplanes, into the cartridge framebuffer in the chunk-reversed order
 * the m68k's MOVEM copy expects (see "Framebuffer chunk layout" in
 * cart_shared.h). Only between fb_frame_acquire() and fb_frame_publish()
 * (fb.h): outside that window the m68k may be copying the framebuffer.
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

/* Copy one converted 16-colour scanline (160 bytes of bitplanes, natural
 * order) into the framebuffer at row `y`. */
void md_draw_put_row(int y, const uint16_t *planar);

/* Draw onto `pens` (MD_FB_W of them), which is row `y` of the screen. */
void md_draw_target(uint8_t *pens, int y);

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
