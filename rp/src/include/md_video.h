/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_video.h
 * Description: Mega Drive scanlines -> 16-colour ST bitplanes.
 *
 * The VDP draws 64 colours a line (four 16-colour CRAM palettes) out of
 * 512; the ST low-resolution screen shows 16 out of the same 512 (both
 * are 3 bits a channel, so any one Mega Drive colour is exact on an ST).
 * At the start of every frame it draws, md_video picks the 16 colours
 * that matter most from what the last drawn frame actually used, and
 * every CRAM colour outside them becomes a 2x2 ordered-dither mix of two
 * that are in it. Each scanline is then converted the moment the VDP has
 * drawn it, straight into the cartridge framebuffer.
 */

#ifndef MD_VIDEO_H
#define MD_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Number of Mega Drive scanlines shown: the ST screen's 200. */
#define MD_VIDEO_LINES 200

void md_video_init(void);

/* Forget the colours of the last game (a new one is starting). */
void md_video_reset(void);

/* Start converting a frame: choose this frame's 16 colours and set the
 * VDP to draw into md_video's line buffer. `active_lines` is the
 * Mega Drive's visible height (224 or 240) and `width` its line width
 * (320 or 256); the middle MD_VIDEO_LINES are shown. Returns the first
 * VDP line shown. */
int md_video_frame_begin(int active_lines, int width);

/* Convert the line the VDP has just drawn into screen row `row`
 * (0..MD_VIDEO_LINES-1). */
void md_video_line(int row);

/* The 16 ST palette words of the frame being converted. */
const uint16_t *md_video_palette(void);

/* The darkest and lightest pens of that palette, for text drawn over
 * the picture. */
void md_video_extreme_pens(uint8_t *dark, uint8_t *light);

/* Ordered dither on (default) or off (nearest colour). */
void md_video_set_dither(bool on);

/* Called by the VDP (gwenesis_vdp_mem.c) whenever a CRAM entry is
 * written, so a colour changed mid-frame is re-mapped from the next line
 * on. */
void md_cram_changed(int index);

#ifdef __cplusplus
}
#endif

#endif /* MD_VIDEO_H */
