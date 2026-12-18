/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: fb.h
 * Description: The cartridge framebuffer and its hand-off to the ST.
 *
 * There is one framebuffer in the shared region ($FA8300, 32,000 bytes);
 * the ST double-buffers on its own side. In 16 colours a frame is drawn
 * into it in place (md_video.c) and then published:
 *
 *   if (fb_frame_acquire()) {   // the ST is not reading it
 *     ... draw ...
 *     fb_frame_publish(palette); // the ST copies it at its next VBL
 *   }
 *
 * In 256 colours (a TT or a Falcon, fb_display_mode()) and in overscan
 * (an ST with its top border open) a frame is bigger than the framebuffer
 * and streams through it a row at a time:
 *
 *   if (fb_frame_acquire()) {
 *     fb_stream_begin(rows, format);
 *     for each row: p = fb_stream_row(r); ... write the row ...;
 *                   fb_stream_row_done(r);
 *     fb_stream_end(colours);   // or fb_stream_end16(palette)
 *   }
 *
 * From the publish (or the stream's start) until the m68k acknowledges
 * the frame, the framebuffer belongs to the ST and fb_frame_acquire()
 * returns false. Nothing blocks for long: the emulator keeps running and
 * simply does not draw the frames that fall in that window (see
 * megadrive.c).
 */

#ifndef FB_H
#define FB_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Zero the frame counter and claim the framebuffer. */
void fb_init(void);

/* True when the framebuffer may be written: the ST has acknowledged the
 * last frame published, or never will (it has not acknowledged within
 * FB_ACK_TIMEOUT_US, as when it is not running MD/MegaDrive's loop). */
bool fb_frame_acquire(void);

/* Hand the 16-colour frame drawn since fb_frame_acquire() to the ST,
 * together with the 16 palette words in `palette` (ST format, applied
 * when the new frame is shown). */
void fb_frame_publish(const uint16_t palette[16]);

/* Start streaming a frame of `rows` rows: CART_FORMAT_PLANES6, six
 * planes (cart_shared.h, "256 colours"), or CART_FORMAT_ROWS4, 16-colour
 * rows ("Overscan"). Call once fb_frame_acquire() is true. */
void fb_stream_begin(int rows, unsigned format);

/* Where row `row` (0, 1, 2, ... in order) goes: a row of the format's
 * bytes in the framebuffer, free once the m68k has copied the row the
 * slot held before -- this waits for that. NULL when the frame has been
 * given up (the m68k turned it away, or stopped taking rows): write
 * nothing, and the rest of the frame is dropped too. */
uint8_t *fb_stream_row(int row);

/* Row `row` is written. */
void fb_stream_row_done(int row);

/* The last row is written: publish the frame's colours, as 9-bit
 * r << 6 | g << 3 | b, one per pen, and let the m68k finish. */
void fb_stream_end(const uint16_t rgb[64]);

/* The same for a CART_FORMAT_ROWS4 frame: its 16 ST palette words. */
void fb_stream_end16(const uint16_t palette[16]);

/* Time fb_stream_row() has spent waiting for the m68k, since boot. */
uint32_t fb_stream_wait_us(void);

/* Frames the ST has acknowledged, and VBLs it has reported, since boot. */
uint32_t fb_frames_acked(void);
uint32_t fb_vbl_count(void);

/* Drain the ROM3 capture ring once, routing each captured cart-bus read
 * to the IKBD demux, the Xpad receiver, the acknowledgements and the
 * machine report. */
void fb_pump_rom3(void);

/* What the m68k reported about the machine. Zero until its first
 * report. */
uint8_t fb_machine_caps(void);
#define FB_CAPS_DMA 0x01u      /* DMA sound: the FM can be played */
#define FB_CAPS_TT 0x02u       /* a TT */
#define FB_CAPS_FALCON 0x04u   /* a Falcon */
#define FB_CAPS_256 0x40u      /* 256 colours are possible here */
#define FB_CAPS_OVERSCAN 0x80u /* the top border can be opened here */

/* The screen the m68k has now (the report's bits 3-5): how a frame must
 * be drawn. */
uint8_t fb_display_mode(void);
#define FB_MODE_16 0u         /* ST Low, 16 colours: fb_frame_publish() */
#define FB_MODE_TT 1u         /* TT Low, 224 rows, TT colours */
#define FB_MODE_FALCON_VGA 2u /* 320x240 on VGA, 224 rows, Falcon colours */
#define FB_MODE_FALCON_RGB 3u /* 320x200 on RGB or a TV, 200 rows */
#define FB_MODE_OVERSCAN 4u   /* ST Low, top border open, 224 rows of 16 colours */

#ifdef __cplusplus
}
#endif

#endif /* FB_H */
