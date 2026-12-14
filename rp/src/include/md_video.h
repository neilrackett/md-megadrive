/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_video.h
 * Description: Mega Drive scanlines -> ST bitplanes, in 16 colours or 64.
 *
 * The VDP draws 64 colours a line (four 16-colour CRAM palettes) out of
 * 512. Both ST formats are converted a line at a time, the moment the VDP
 * has drawn it, straight into the cartridge framebuffer; which one a frame
 * takes is the m68k's screen mode (fb_display_mode()).
 *
 * 16 colours (ST Low): the ST shows 16 out of the same 512. At the start
 * of every frame it draws, md_video picks the 16 colours that matter most
 * from what the last drawn frame actually used, and every CRAM colour
 * outside them becomes a 2x2 ordered-dither mix of two that are in it.
 * 200 lines, the middle of the picture.
 *
 * 256 colours (a TT or a Falcon): six planes, 64 pens, one for each
 * distinct colour in CRAM, so the picture is exact. 224 lines, or 200 on
 * a Falcon on RGB or a TV.
 *
 * A frame is: md_video_frame_begin() (or md_video_blank_begin()), then
 * md_video_line() for each of its md_video_rows() rows in order, then
 * md_video_frame_end(), which publishes it. An overlay, the menu or the
 * timings, can be drawn onto its rows as they go (md_video_set_overlay()).
 */

#ifndef MD_VIDEO_H
#define MD_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void md_video_init(void);

/* Forget the colours of the last game (a new one is starting). */
void md_video_reset(void);

/* Start converting a frame: choose its colours and set the VDP to draw
 * into md_video's line buffer. `active_lines` is the Mega Drive's visible
 * height (224 or 240) and `width` its line width (320 or 256); the middle
 * md_video_rows() lines are shown. Returns the first VDP line shown. */
int md_video_frame_begin(int active_lines, int width);

/* Start a frame with no picture, every pixel pen 0, for the overlay to
 * draw on, in the 16 ST palette words `palette`. */
void md_video_blank_begin(const uint16_t palette[16]);

/* Rows in the frame begun. */
int md_video_rows(void);

/* Convert row `row` (0..md_video_rows()-1, in order): the line the VDP
 * has just drawn, or nothing in a blank frame, then the overlay. */
void md_video_line(int row);

/* The frame's last row is done: publish it, with its colours. */
void md_video_frame_end(void);

/* Draw `draw` onto every row of the frames begun from now on that falls
 * in [y0, y1) of the 320x200 screen md_draw works in (centred on a taller
 * frame); NULL for none. In a picture frame it draws in the pens
 * md_video_overlay_pens() gives. With `recolour`, when the picture has no
 * real contrast to borrow, they take a navy and a white of their own. */
void md_video_set_overlay(void (*draw)(void), int y0, int y1, bool recolour);

/* The overlay's pens in the frame begun: `bg`, dark, for its boxes, and
 * `ink`, light, for its text. Colours the picture already has (so it is
 * unchanged round the overlay), or pens of their own where 256 colours
 * leave some spare. */
void md_video_overlay_pens(uint8_t *bg, uint8_t *ink);

/* Ordered dither on (default) or off (nearest colour), in 16 colours. */
void md_video_set_dither(bool on);

/* Called by the VDP (gwenesis_vdp_mem.c) whenever a CRAM entry is
 * written, so a colour changed mid-frame is re-mapped from the next line
 * on. */
void md_cram_changed(int index);

#ifdef __cplusplus
}
#endif

#endif /* MD_VIDEO_H */
