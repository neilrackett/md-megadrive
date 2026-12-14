/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_video.c
 * Description: Mega Drive scanlines -> ST bitplanes, in 16 colours or 64.
 *              See md_video.h.
 */

#include "md_video.h"

#include <string.h>

#include "cart_shared.h"
#include "fb.h"
#include "md_draw.h"
#include "pico.h"

#include "gwenesis/vdp/gwenesis_vdp.h"

extern unsigned short CRAM[];              /* gwenesis_vdp_mem.c */
extern unsigned char gwenesis_vdp_regs[];  /* gwenesis_vdp_mem.c */

/* fb_c2p (md_c2p_asm.S): 16 pens a group -> four bitplane words. */
extern void md_c2p(uint16_t *dst, const uint8_t *src, const uint8_t *src_end);

#define NO_COLOUR 0xFFFFu

/* Rows of a frame: ST Low's 200, or 224 in 256 colours (but for a Falcon
 * on RGB or a TV, whose 8-plane screen is 320x200 too) and in overscan. */
#define ROWS_ST 200
#define ROWS_TALL 224

/* 256 colours: six planes' worth of pens. Where a frame leaves two to
 * spare, the overlay has the top two to itself. */
#define PENS8 64
#define OV_BG8 62
#define OV_INK8 63

/* An overlay borrows the picture's darkest and lightest colours unless
 * they are closer than this (in luma(): 0..70); then, if it may, it
 * takes a navy and a white instead. */
#define OVERLAY_MIN_CONTRAST 20
#define RGB_NAVY 0x002u
#define RGB_WHITE 0x1FFu

/* 16 colours: a sprite pixel counts this many times over when the
 * palette is chosen. The characters are small next to the scenery and
 * would otherwise lose their colours to it (Sonic his blue and his red
 * shoes). Measured against the exact colours, x4 cuts the error on
 * Sonic by 10-55% (most where he is large) for a frame as a whole at
 * most about 20% further off, and in Green Hill closer. x8 gets Sonic
 * nearly exact but costs the scenery up to 80% where a sprite is large;
 * below x4 the palette's hysteresis mostly keeps the old choice. */
#define SPRITE_WEIGHT 4u

/* 16 colours: the palette is chosen from how much each colour was used
 * over the frames drawn lately, not the last one alone, or an animation
 * swaps colours in and out of it as it runs: Sonic's rings, turning,
 * moved the light brown of Green Hill's checkered ground from pen to
 * pen. Each frame adds its count and takes 1/2^HIST_SHIFT of the
 * running total away, so the total settles at 2^HIST_SHIFT frames'
 * worth, and a colour new to the picture has two thirds of its weight
 * after that many. Over 8 frames, in Green Hill at 25 and at 50 frames
 * a second, no pixel whose colour stayed the same changed pen; from one
 * frame, about one frame in ten had some that did. */
#define HIST_SHIFT 3

/* ------------------------------------------------------------------ */
/* State                                                              */
/* ------------------------------------------------------------------ */

/* What the VDP draws a line into: one byte a pixel, the CRAM index in
 * the low six bits. Room for a full H40 line. */
static uint8_t s_line[MD_FB_W] __attribute__((aligned(4)));
/* The same line as ST pens, then as bitplanes. */
static uint8_t s_pens[MD_FB_W] __attribute__((aligned(4)));
static uint16_t s_planar[MD_FB_ROW_BYTES / 2] __attribute__((aligned(4)));

/* 16 colours: the frame's palette, 9-bit RGB (r << 6 | g << 3 | b). */
static uint16_t s_pal_rgb[16];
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

/* How much each CRAM index was used in this frame so far (sampled), and
 * over the frames drawn before it: a running average, HIST_SHIFT. */
static uint32_t s_hist_now[64];
static uint32_t s_hist[64];

static int s_x0;      /* first pen column of the picture (32 for H32) */
static int s_width;   /* picture width in pixels */
static bool s_dither_on = false;
static bool s_lut_stale; /* s_lut missed CRAM changes in 256-colour frames */

/* 256 colours: a pen for each distinct colour, the backdrop's first. A
 * colour keeps its pen from frame to frame while it is in CRAM, so a
 * game cycling colours through its palette moves none, and a frame's
 * palette differs from the last one's only in colours new to it. Shown
 * with the last frame's palette for a VBL (as Hatari's TT shows each new
 * page, a VBL before its palette), the picture keeps its colours but for
 * those. */
static uint16_t s_p8_rgb[PENS8]; /* each pen's colour, kept between frames */
static uint64_t s_p8_used;       /* pens the frame has given colours */
static uint64_t s_p8_avail;      /* pens it may give (not the overlay's) */
static uint8_t s_pen8[64];       /* pen of each CRAM index */

/* The frame begun. */
static bool s_eight;                /* six planes, streamed (fb.h) */
static bool s_tall16;               /* 16 colours, streamed: overscan */
static bool s_blank;                /* no picture: md_video_blank_begin() */
static const uint16_t *s_blank_pal; /* its 16 ST palette words */
static int s_rows;                  /* rows in it */
static int s_yoff;                  /* its row of md_draw's row 0 */

/* The overlay, and the pens it draws in. Up to two pens have their
 * colours replaced in the frame's palette (s_fix_*). */
static void (*s_ov_draw)(void);
static int s_ov_y0, s_ov_y1;
static bool s_ov_recolour;
static uint8_t s_ov_bg, s_ov_ink;
static int s_fix_n;
static uint8_t s_fix_pen[2];
static uint16_t s_fix_rgb[2];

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

/* An ST palette word back to 9-bit RGB (the STE's extra bit dropped). */
static inline uint16_t st_rgb(uint16_t w) {
  return (uint16_t)((((w >> 8) & 7u) << 6) | (((w >> 4) & 7u) << 3) | (w & 7u));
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

/* The frame just drawn into the running average. Rounding the decay up
 * takes an index no longer used all the way to zero. */
static void hist_fold(void) {
  const uint32_t round = (1u << HIST_SHIFT) - 1u;
  for (int i = 0; i < 64; i++)
    s_hist[i] += s_hist_now[i] - ((s_hist[i] + round) >> HIST_SHIFT);
}

static void choose_palette(void) {
  /* The distinct colours in CRAM, weighted by how much the frames drawn
   * lately used them, sprites SPRITE_WEIGHT times over. On the first
   * frame of a game nothing has been seen yet, so every entry counts the
   * same. */
  uint16_t cols[64];
  uint32_t w[64];
  int n = 0;
  bool any = false;
  for (int i = 0; i < 64; i++) any |= (s_hist[i] != 0);
  for (int i = 0; i < 64; i++) {
    const uint32_t wi = any ? s_hist[i] : 1u;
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
  s_pal_gen++;
}

/* ------------------------------------------------------------------ */
/* 256 colours                                                        */
/* ------------------------------------------------------------------ */

#define PEN_BIT(p) ((uint64_t)1 << (p))
#define OV_PENS8 (PEN_BIT(OV_BG8) | PEN_BIT(OV_INK8))
#define NO_PEN 0xFFu

/* The first of `pens` whose colour is `c`, or -1. */
static int pen8_holding(uint64_t pens, uint16_t c) {
  for (; pens; pens &= pens - 1) {
    const int i = __builtin_ctzll(pens);
    if (s_p8_rgb[i] == c) return i;
  }
  return -1;
}

/* A pen the frame has not used yet, still holding `c` from an earlier
 * frame, claimed; or -1. */
static int pen8_reclaim(uint16_t c) {
  const int p = pen8_holding(s_p8_avail & ~s_p8_used, c);
  if (p >= 0) s_p8_used |= PEN_BIT(p);
  return p;
}

/* The pen for 9-bit colour `c`: the one it has this frame, the one it
 * had before, the lowest free one, else the nearest. A pen keeps its
 * colour for the whole frame, as rows already sent use it. */
static uint8_t pen8_for(uint16_t c) {
  int p = pen8_holding(s_p8_used, c);
  if (p < 0) p = pen8_reclaim(c);
  if (p >= 0) return (uint8_t)p;
  const uint64_t free = s_p8_avail & ~s_p8_used;
  if (free) {
    p = __builtin_ctzll(free);
    s_p8_rgb[p] = c;
    s_p8_used |= PEN_BIT(p);
    return (uint8_t)p;
  }
  int best = 0, bd = 1 << 30;
  for (uint64_t u = s_p8_used; u; u &= u - 1) {
    const int i = __builtin_ctzll(u);
    const int d = dist2(c, s_p8_rgb[i]);
    if (d < bd) {
      bd = d;
      best = i;
    }
  }
  return (uint8_t)best;
}

/* Pens for all 64 CRAM entries, the backdrop's colour on pen 0: the ST
 * shows pen 0 in the border, as the Mega Drive shows its backdrop. The
 * colours that had pens get them back before any new colour gets one,
 * so none loses its pen to a newcomer. With an overlay to draw, its two
 * pens are the last given out, and only to a frame with no others left
 * (overlay_begin() then borrows two of the frame's). */
static void pens8_begin(void) {
  s_p8_rgb[0] = cram_rgb(CRAM[gwenesis_vdp_regs[7] & 63]);
  s_p8_used = PEN_BIT(0);
  s_p8_avail = s_ov_draw ? ~OV_PENS8 : ~(uint64_t)0;
  for (int i = 0; i < 64; i++) {
    const uint16_t c = cram_rgb(CRAM[i]);
    int p = pen8_holding(s_p8_used, c);
    if (p < 0) p = pen8_reclaim(c);
    s_pen8[i] = p >= 0 ? (uint8_t)p : NO_PEN;
  }
  for (int i = 0; i < 64; i++) {
    if (s_pen8[i] != NO_PEN) continue;
    if (!(s_p8_avail & ~s_p8_used)) s_p8_avail = ~(uint64_t)0;
    s_pen8[i] = pen8_for(cram_rgb(CRAM[i]));
  }
}

/* Plane k's four bits for the four pixels of q, pixel 0 (the low byte)
 * in the nibble's top bit: md_c2p's multiply trick. */
#define NIB(q, k) (((((q) >> (k)) & 0x01010101u) * 0x80402010u) >> 28)

/* 320 pens (0..63) to a row in six planes: each 16 pixels make six plane
 * words, plane 0 first, the leftmost pixel in bit 15, stored as
 * little-endian word pairs so that the cart bus presents them to the m68k
 * in plane order. */
static void __not_in_flash_func(c2p6)(uint32_t *dst, const uint8_t *src) {
  for (int n = 0; n < MD_FB_W / 16; n++) {
    uint32_t p01 = 0, p23 = 0, p45 = 0;
    for (unsigned g = 0; g < 4u; g++) {
      uint32_t q;
      memcpy(&q, src, 4);
      src += 4;
      const unsigned sh = 12u - 4u * g;
      p01 |= (NIB(q, 0) << sh) | (NIB(q, 1) << (sh + 16u));
      p23 |= (NIB(q, 2) << sh) | (NIB(q, 3) << (sh + 16u));
      p45 |= (NIB(q, 4) << sh) | (NIB(q, 5) << (sh + 16u));
    }
    dst[0] = p01;
    dst[1] = p23;
    dst[2] = p45;
    dst += 3;
  }
}

/* ------------------------------------------------------------------ */
/* The overlay                                                        */
/* ------------------------------------------------------------------ */

static void fix(uint8_t pen, uint16_t rgb) {
  s_fix_pen[s_fix_n] = pen;
  s_fix_rgb[s_fix_n] = rgb;
  s_fix_n++;
}

/* The overlay's pens for a picture frame: the darkest colour for its
 * boxes and the lightest for its text, so the picture round it keeps its
 * colours. In 256 colours with two pens to spare they get pens of their
 * own and the picture is untouched whatever their colours. */
static void overlay_begin(void) {
  s_fix_n = 0;
  if (!s_ov_draw) return;
  const uint16_t *pal = s_eight ? s_p8_rgb : s_pal_rgb;
  const uint64_t pens =
      s_eight ? s_p8_used : PEN_BIT(s_pal_count > 0 ? s_pal_count : 16) - 1u;
  int d = 0, l = 0;
  for (int i = 1; i < 64; i++) {
    if (!(pens & PEN_BIT(i))) continue;
    if (luma(pal[i]) < luma(pal[d])) d = i;
    if (luma(pal[i]) > luma(pal[l])) l = i;
  }
  if (d == l) l = (d + 1) & 15;
  uint16_t cd = pal[d], cl = pal[l];
  const bool flat = luma(cl) - luma(cd) < OVERLAY_MIN_CONTRAST;
  if (flat && s_ov_recolour) {
    cd = RGB_NAVY;
    cl = RGB_WHITE;
  }
  if (s_eight && !(s_p8_used & OV_PENS8)) {
    s_p8_avail = ~OV_PENS8;
    s_ov_bg = OV_BG8;
    s_ov_ink = OV_INK8;
    fix(OV_BG8, cd);
    fix(OV_INK8, cl);
  } else {
    s_ov_bg = (uint8_t)d;
    s_ov_ink = (uint8_t)l;
    if (flat && s_ov_recolour) {
      fix((uint8_t)d, cd);
      fix((uint8_t)l, cl);
    }
  }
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
  memset(s_hist, 0, sizeof(s_hist));
  memset(s_pal_rgb, 0, sizeof(s_pal_rgb));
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

void md_video_set_overlay(void (*draw)(void), int y0, int y1, bool recolour) {
  s_ov_draw = draw;
  s_ov_y0 = y0;
  s_ov_y1 = y1;
  s_ov_recolour = recolour;
}

void md_video_overlay_pens(uint8_t *bg, uint8_t *ink) {
  *bg = s_ov_bg;
  *ink = s_ov_ink;
}

/* The format the m68k's screen wants, and so the frame's rows. */
static void frame_mode(void) {
  const uint8_t mode = fb_display_mode();
  s_tall16 = mode == FB_MODE_OVERSCAN;
  s_eight = mode != FB_MODE_16 && !s_tall16;
  s_rows = ((s_eight && mode != FB_MODE_FALCON_RGB) || s_tall16) ? ROWS_TALL : ROWS_ST;
  s_yoff = (s_rows - MD_FB_H) / 2;
}

static void stream_begin(void) {
  if (s_eight) fb_stream_begin(s_rows, CART_FORMAT_PLANES6);
  else if (s_tall16) fb_stream_begin(s_rows, CART_FORMAT_ROWS4);
}

int md_video_frame_begin(int active_lines, int width) {
  frame_mode();
  s_blank = false;
  hist_fold();
  memset(s_hist_now, 0, sizeof(s_hist_now));

  if (s_eight) {
    pens8_begin();
    s_dirty = 0;
    s_lut_stale = true;
  } else {
    const uint32_t gen = s_pal_gen;
    choose_palette();
    if (gen != s_pal_gen || s_lut_stale) s_dirty = ~(uint64_t)0;
    s_lut_stale = false;
  }
  overlay_begin();

  s_width = (width > MD_FB_W) ? MD_FB_W : width;
  s_x0 = (MD_FB_W - s_width) / 2;
  gwenesis_vdp_set_buffer(s_line);
  stream_begin();
  const int top = (active_lines - s_rows) / 2;
  return top > 0 ? top : 0;
}

void md_video_blank_begin(const uint16_t palette[16]) {
  frame_mode();
  s_blank = true;
  s_blank_pal = palette;
  s_fix_n = 0;
  stream_begin();
}

int md_video_rows(void) { return s_rows; }

void __not_in_flash_func(md_video_line)(int row) {
  if (s_blank) {
    memset(s_pens, 0, sizeof(s_pens));
  } else {
    /* Re-map any CRAM entry written since the last line. */
    if (s_dirty) {
      uint64_t d = s_dirty;
      s_dirty = 0;
      for (int i = 0; d; i++, d >>= 1) {
        if (!(d & 1u)) continue;
        if (s_eight) s_pen8[i] = pen8_for(cram_rgb(CRAM[i]));
        else lut_update(i);
      }
    }

    const uint8_t *src = s_line;
    uint8_t *dst = s_pens + s_x0;
    const uint8_t bgi = gwenesis_vdp_regs[7] & 63;
    uint8_t border;

    /* Sample every fourth pixel for the next frame's palette, a sprite's
     * (the VDP marks its pixels PIXATTR_SPRITE) SPRITE_WEIGHT times. */
    for (int x = 0; x < s_width; x += 4)
      s_hist_now[src[x] & 63] += (src[x] & PIXATTR_SPRITE) ? SPRITE_WEIGHT : 1u;

    if (s_eight) {
      for (int x = 0; x < s_width; x++) dst[x] = s_pen8[src[x] & 63];
      border = s_pen8[bgi];
    } else {
      const int py = row & 1;
      const uint8_t *le = s_lut[py][0];
      const uint8_t *lo = s_lut[py][1];
      for (int x = 0; x < s_width; x += 2) {
        dst[x] = le[src[x] & 63];
        dst[x + 1] = lo[src[x + 1] & 63];
      }
      border = le[bgi];
    }
    if (s_x0) {
      /* H32: the border either side shows the backdrop. */
      memset(s_pens, border, (size_t)s_x0);
      memset(s_pens + s_x0 + s_width, border, (size_t)s_x0);
    }
  }

  const int y = row - s_yoff;
  if (s_ov_draw && y >= s_ov_y0 && y < s_ov_y1 && y >= 0 && y < MD_FB_H) {
    md_draw_target(s_pens, y);
    s_ov_draw();
  }

  if (s_eight) {
    uint8_t *slot = fb_stream_row(row);
    if (slot) {
      c2p6((uint32_t *)slot, s_pens);
      fb_stream_row_done(row);
    }
  } else if (s_tall16) {
    /* Overscan: the row in the ST's own order, straight into its slot. */
    uint8_t *slot = fb_stream_row(row);
    if (slot) {
      md_c2p((uint16_t *)slot, s_pens, s_pens + MD_FB_W);
      fb_stream_row_done(row);
    }
  } else {
    md_c2p(s_planar, s_pens, s_pens + MD_FB_W);
    md_draw_put_row(row, s_planar);
  }
}

void md_video_frame_end(void) {
  if (s_eight) {
    uint16_t rgb[CART_PAL8_ENTRIES];
    memset(rgb, 0, sizeof(rgb));
    if (s_blank) {
      for (int i = 0; i < 16; i++) rgb[i] = st_rgb(s_blank_pal[i]);
    } else {
      memcpy(rgb, s_p8_rgb, sizeof(s_p8_rgb));
    }
    for (int i = 0; i < s_fix_n; i++) rgb[s_fix_pen[i]] = s_fix_rgb[i];
    fb_stream_end(rgb);
  } else {
    uint16_t pal[16];
    if (s_blank) {
      memcpy(pal, s_blank_pal, sizeof(pal));
    } else {
      for (int i = 0; i < 16; i++) pal[i] = st_word(s_pal_rgb[i]);
      for (int i = 0; i < s_fix_n; i++) pal[s_fix_pen[i]] = st_word(s_fix_rgb[i]);
    }
    if (s_tall16) fb_stream_end16(pal);
    else fb_frame_publish(pal);
  }
}
