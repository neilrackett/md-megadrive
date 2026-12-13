/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_video.c
 * Description: Mega Drive scanlines -> 16-colour ST bitplanes. See
 *              md_video.h.
 */

#include "md_video.h"

#include <string.h>

#include "cart_shared.h"
#include "md_draw.h"
#include "pico.h"

#include "gwenesis/vdp/gwenesis_vdp.h"

extern unsigned short CRAM[];              /* gwenesis_vdp_mem.c */
extern unsigned char gwenesis_vdp_regs[];  /* gwenesis_vdp_mem.c */

/* fb_c2p (md_c2p_asm.S): 16 pens a group -> four bitplane words. */
extern void md_c2p(uint16_t *dst, const uint8_t *src, const uint8_t *src_end);

#define NO_COLOUR 0xFFFFu

/* ------------------------------------------------------------------ */
/* State                                                              */
/* ------------------------------------------------------------------ */

/* What the VDP draws a line into: one byte a pixel, the CRAM index in
 * the low six bits. Room for a full H40 line. */
static uint8_t s_line[MD_FB_W] __attribute__((aligned(4)));
/* The same line as ST pens, then as bitplanes. */
static uint8_t s_pens[MD_FB_W] __attribute__((aligned(4)));
static uint16_t s_planar[MD_FB_ROW_BYTES / 2] __attribute__((aligned(4)));

/* The frame's 16 colours: 9-bit RGB (r << 6 | g << 3 | b) and as ST
 * palette words. */
static uint16_t s_pal_rgb[16];
static uint16_t s_pal_st[16];
static int s_pal_count;
static uint32_t s_pal_gen; /* bumped whenever the colours change */

/* Pen for each CRAM index at each position of the 2x2 dither cell:
 * [row parity][column parity][index]. */
static uint8_t s_lut[2][2][64];
static uint64_t s_dirty; /* CRAM indices whose entries are stale */

/* Dither choice per 9-bit colour, valid while its generation matches
 * the palette's: bits 0-15 the four pens (y0x0, y0x1, y1x0, y1x1, a
 * nibble each), bits 16-31 the generation. Parked in the cart-region
 * hole; it is rebuilt on demand, so nothing depends on its contents. */
static uint32_t s_dither[512] __cart_app_free("dither");

/* How much each CRAM index was used in the last frame drawn (sampled),
 * and in this one so far. */
static uint16_t s_hist_now[64];
static uint16_t s_hist_last[64];

static int s_x0;      /* first pen column of the picture (32 for H32) */
static int s_width;   /* picture width in pixels */
static bool s_dither_on = true;

/* ------------------------------------------------------------------ */
/* Colour arithmetic                                                  */
/* ------------------------------------------------------------------ */

/* CRAM word 0000 BBB0 GGG0 RRR0 -> 9-bit r<<6 | g<<3 | b. */
static inline uint16_t cram_rgb(uint16_t c) {
  return (uint16_t)((((c >> 1) & 7u) << 6) | (((c >> 5) & 7u) << 3) |
                    ((c >> 9) & 7u));
}
#define RGB_R(c) (((c) >> 6) & 7)
#define RGB_G(c) (((c) >> 3) & 7)
#define RGB_B(c) ((c) & 7)

/* ST palette word. Each 3-bit level is stretched to the STE's four bits
 * (7 -> 15), the extra bit going where the STE keeps it (bit 3 of the
 * nibble), which a plain ST ignores. */
static inline uint16_t st_word(uint16_t c) {
  const unsigned r = RGB_R(c), g = RGB_G(c), b = RGB_B(c);
  const unsigned rr = r | ((r >> 2) << 3), gg = g | ((g >> 2) << 3),
                 bb = b | ((b >> 2) << 3);
  return (uint16_t)((rr << 8) | (gg << 4) | bb);
}

/* Weighted squared distance; green counts most, blue least. */
static inline int dist2(uint16_t a, uint16_t b) {
  const int dr = RGB_R(a) - RGB_R(b), dg = RGB_G(a) - RGB_G(b),
            db = RGB_B(a) - RGB_B(b);
  return 3 * dr * dr + 4 * dg * dg + 2 * db * db;
}

static inline int luma(uint16_t c) {
  return 3 * RGB_R(c) + 6 * RGB_G(c) + RGB_B(c);
}

/* ------------------------------------------------------------------ */
/* Dithering                                                          */
/* ------------------------------------------------------------------ */

/* Position of each cell in the 2x2 ordered-dither matrix: a mix with k
 * quarters of pen A puts A in the cells whose threshold is below k.
 * Order (y0x0, y0x1, y1x0, y1x1). */
static const uint8_t BAYER[4] = {0, 2, 3, 1};

/* The four pens for 9-bit colour `c`: its own pen when the palette has
 * it, the nearest when dithering is off, else the best mix of two of
 * the four nearest in quarters. */
static uint16_t dither_pens(uint16_t c) {
  /* Four nearest palette entries. */
  int best[4] = {-1, -1, -1, -1};
  int bestd[4] = {1 << 30, 1 << 30, 1 << 30, 1 << 30};
  for (int i = 0; i < s_pal_count; i++) {
    const int d = dist2(c, s_pal_rgb[i]);
    for (int j = 0; j < 4; j++) {
      if (d < bestd[j]) {
        for (int k = 3; k > j; k--) { bestd[k] = bestd[k - 1]; best[k] = best[k - 1]; }
        bestd[j] = d;
        best[j] = i;
        break;
      }
    }
  }
  int pa = best[0] < 0 ? 0 : best[0], pb = pa, mix = 4;
  if (s_dither_on && bestd[0] > 0) {
    /* Error in quarter-levels: 16x the solid distance. A dither must
     * beat the nearest solid colour by a margin to be worth its grain. */
    int err = bestd[0] * 16 - 24;
    const int R = 4 * RGB_R(c), G = 4 * RGB_G(c), B = 4 * RGB_B(c);
    for (int i = 0; i < 4 && best[i] >= 0; i++) {
      for (int j = i + 1; j < 4 && best[j] >= 0; j++) {
        const uint16_t a = s_pal_rgb[best[i]], b = s_pal_rgb[best[j]];
        for (int k = 1; k <= 3; k++) {
          const int dr = R - (k * RGB_R(a) + (4 - k) * RGB_R(b));
          const int dg = G - (k * RGB_G(a) + (4 - k) * RGB_G(b));
          const int db = B - (k * RGB_B(a) + (4 - k) * RGB_B(b));
          const int e = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
          if (e < err) {
            err = e;
            pa = best[i];
            pb = best[j];
            mix = k;
          }
        }
      }
    }
  }
  uint16_t pens = 0;
  for (int cell = 0; cell < 4; cell++) {
    const int pen = (BAYER[cell] < mix) ? pa : pb;
    pens |= (uint16_t)(pen << (4 * cell));
  }
  return pens;
}

static inline uint16_t pens_for(uint16_t c) {
  const uint32_t e = s_dither[c];
  if ((e >> 16) == (s_pal_gen & 0xFFFFu)) return (uint16_t)e;
  const uint16_t pens = dither_pens(c);
  s_dither[c] = ((s_pal_gen & 0xFFFFu) << 16) | pens;
  return pens;
}

static void lut_update(int index) {
  const uint16_t pens = pens_for(cram_rgb(CRAM[index]));
  s_lut[0][0][index] = (uint8_t)(pens & 15u);
  s_lut[0][1][index] = (uint8_t)((pens >> 4) & 15u);
  s_lut[1][0][index] = (uint8_t)((pens >> 8) & 15u);
  s_lut[1][1][index] = (uint8_t)((pens >> 12) & 15u);
}

void md_cram_changed(int index) { s_dirty |= (uint64_t)1 << (index & 63); }

/* ------------------------------------------------------------------ */
/* Palette choice                                                     */
/* ------------------------------------------------------------------ */

/* Total weighted error of showing `cols` (weights `w`) with palette
 * `pal`, each colour at its nearest entry. */
static uint32_t palette_error(const uint16_t *pal, int pn, const uint16_t *cols,
                              const uint32_t *w, int n) {
  uint32_t total = 0;
  for (int j = 0; j < n; j++) {
    int d = 1 << 30;
    for (int i = 0; i < pn; i++) {
      const int e = dist2(cols[j], pal[i]);
      if (e < d) d = e;
    }
    total += (uint32_t)d * w[j];
  }
  return total;
}

static void choose_palette(void) {
  /* The distinct colours in CRAM, weighted by how much the last frame
   * used them. On the first frame of a game nothing has been seen yet,
   * so every entry counts the same. */
  uint16_t cols[64];
  uint32_t w[64];
  int n = 0;
  bool any = false;
  for (int i = 0; i < 64; i++) any |= (s_hist_last[i] != 0);
  for (int i = 0; i < 64; i++) {
    const uint32_t wi = any ? s_hist_last[i] : 1u;
    if (wi == 0) continue;
    const uint16_t c = cram_rgb(CRAM[i]);
    int j = 0;
    while (j < n && cols[j] != c) j++;
    if (j == n) { cols[n] = c; w[n] = 0; n++; }
    w[j] += wi;
  }
  /* The backdrop colour is the ST border too (see below), so make sure
   * it is in. */
  const uint16_t bg = cram_rgb(CRAM[gwenesis_vdp_regs[7] & 63]);
  {
    int j = 0;
    while (j < n && cols[j] != bg) j++;
    if (j == n) { cols[n] = bg; w[n] = 1; n++; }
  }

  uint16_t pal[16];
  int pn = 0;
  if (n <= 16) {
    for (int j = 0; j < n; j++) pal[pn++] = cols[j];
  } else {
    /* Weighted farthest-point: start from the most used colour, then
     * keep adding the one that is most used for how badly the colours
     * chosen so far cover it. */
    uint32_t mind[64];
    int first = 0;
    for (int j = 1; j < n; j++) if (w[j] > w[first]) first = j;
    pal[pn++] = cols[first];
    for (int j = 0; j < n; j++) mind[j] = (uint32_t)dist2(cols[j], cols[first]);
    while (pn < 16) {
      int pick = -1;
      uint64_t score = 0;
      for (int j = 0; j < n; j++) {
        const uint64_t s = (uint64_t)mind[j] * w[j];
        if (s > score) { score = s; pick = j; }
      }
      if (pick < 0) break; /* everything is covered exactly */
      pal[pn++] = cols[pick];
      for (int j = 0; j < n; j++) {
        const uint32_t d = (uint32_t)dist2(cols[j], cols[pick]);
        if (d < mind[j]) mind[j] = d;
      }
    }
  }

  /* Hysteresis: keep the current palette unless the new one is clearly
   * better, so the colours do not shimmer from frame to frame. */
  if (s_pal_count > 0) {
    const uint32_t e_old = palette_error(s_pal_rgb, s_pal_count, cols, w, n);
    const uint32_t e_new = palette_error(pal, pn, cols, w, n);
    if (e_old <= e_new + e_new / 8u + 4u) {
      /* ...but the backdrop still has to be pen 0. */
      if (s_pal_rgb[0] == bg) return;
    }
  }

  /* Adopt it, keeping a colour that was already in the palette on the
   * pen it had, and the backdrop on pen 0 (the ST shows pen 0 in the
   * border, as the Mega Drive shows its backdrop). */
  uint16_t next[16];
  bool used[16] = {false};
  bool placed[16] = {false};
  for (int i = 0; i < 16; i++) next[i] = NO_COLOUR;
  for (int j = 0; j < pn; j++) {
    if (pal[j] == bg) { next[0] = bg; used[0] = true; placed[j] = true; }
  }
  for (int j = 0; j < pn; j++) {
    if (placed[j]) continue;
    for (int i = 1; i < s_pal_count && i < 16; i++) {
      if (!used[i] && s_pal_rgb[i] == pal[j]) {
        next[i] = pal[j]; used[i] = true; placed[j] = true;
        break;
      }
    }
  }
  int slot = 0;
  for (int j = 0; j < pn; j++) {
    if (placed[j]) continue;
    while (slot < 16 && used[slot]) slot++;
    if (slot >= 16) break;
    next[slot] = pal[j];
    used[slot] = true;
  }
  int count = 0;
  for (int i = 0; i < 16; i++) {
    if (next[i] == NO_COLOUR) next[i] = 0; /* spare pens: black */
    else count = i + 1;
  }
  memcpy(s_pal_rgb, next, sizeof(s_pal_rgb));
  s_pal_count = count;
  for (int i = 0; i < 16; i++) s_pal_st[i] = st_word(s_pal_rgb[i]);
  s_pal_gen++;
}

/* ------------------------------------------------------------------ */
/* Public                                                             */
/* ------------------------------------------------------------------ */

void md_video_init(void) {
  memset(s_dither, 0, sizeof(s_dither));
  md_video_reset();
}

void md_video_reset(void) {
  memset(s_hist_now, 0, sizeof(s_hist_now));
  memset(s_hist_last, 0, sizeof(s_hist_last));
  memset(s_pal_rgb, 0, sizeof(s_pal_rgb));
  memset(s_pal_st, 0, sizeof(s_pal_st));
  s_pal_count = 0;
  s_pal_gen++;
  s_dirty = ~(uint64_t)0;
}

void md_video_set_dither(bool on) {
  if (on == s_dither_on) return;
  s_dither_on = on;
  s_pal_gen++; /* every cached choice is stale */
  s_dirty = ~(uint64_t)0;
}

int md_video_frame_begin(int active_lines, int width) {
  memcpy(s_hist_last, s_hist_now, sizeof(s_hist_now));
  memset(s_hist_now, 0, sizeof(s_hist_now));

  const uint32_t gen = s_pal_gen;
  choose_palette();
  if (gen != s_pal_gen) s_dirty = ~(uint64_t)0;

  s_width = (width > MD_FB_W) ? MD_FB_W : width;
  s_x0 = (MD_FB_W - s_width) / 2;
  gwenesis_vdp_set_buffer(s_line);
  return (active_lines - MD_VIDEO_LINES) / 2;
}

void __not_in_flash_func(md_video_line)(int row) {
  /* Re-map any CRAM entry written since the last line. */
  if (s_dirty) {
    uint64_t d = s_dirty;
    s_dirty = 0;
    for (int i = 0; d; i++, d >>= 1)
      if (d & 1u) lut_update(i);
  }

  const int py = row & 1;
  const uint8_t *le = s_lut[py][0];
  const uint8_t *lo = s_lut[py][1];
  const uint8_t *src = s_line;
  uint8_t *dst = s_pens + s_x0;

  /* Sample every fourth pixel for the next frame's palette. */
  for (int x = 0; x < s_width; x += 4) s_hist_now[src[x] & 63]++;

  for (int x = 0; x < s_width; x += 2) {
    dst[x] = le[src[x] & 63];
    dst[x + 1] = lo[src[x + 1] & 63];
  }
  if (s_x0) {
    /* H32: the border either side shows the backdrop. */
    const uint8_t bgi = gwenesis_vdp_regs[7] & 63;
    memset(s_pens, le[bgi], (size_t)s_x0);
    memset(s_pens + s_x0 + s_width, le[bgi], (size_t)s_x0);
  }

  md_c2p(s_planar, s_pens, s_pens + MD_FB_W);
  md_draw_put_row(row, s_planar);
}

const uint16_t *md_video_palette(void) { return s_pal_st; }

void md_video_extreme_pens(uint8_t *dark, uint8_t *light) {
  int d = 0, l = 0;
  const int n = s_pal_count > 0 ? s_pal_count : 16;
  for (int i = 1; i < n; i++) {
    if (luma(s_pal_rgb[i]) < luma(s_pal_rgb[d])) d = i;
    if (luma(s_pal_rgb[i]) > luma(s_pal_rgb[l])) l = i;
  }
  *dark = (uint8_t)d;
  *light = (uint8_t)l;
}
