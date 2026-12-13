/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: fb_font.h
 * Description: The bitmap font descriptor font8x8.h fills in. The text
 *              renderer itself is md_draw.c, which draws straight into
 *              the cartridge framebuffer's bitplanes.
 */

#ifndef FB_FONT_H
#define FB_FONT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct FB_FONT {
  int w;                     /* glyph width in pixels */
  int h;                     /* glyph height in pixels */
  int first_char;            /* first ASCII codepoint represented */
  int num_chars;             /* count of sequential characters */
  const unsigned char *data; /* bitmap rows: (h rows) * num_chars */
};

enum FONT_ALIGNMENT { FONT_ALIGN_LEFT, FONT_ALIGN_CENTER, FONT_ALIGN_RIGHT };

#ifdef __cplusplus
}
#endif

#endif /* FB_FONT_H */
