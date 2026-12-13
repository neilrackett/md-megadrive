/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: fb.h
 * Description: The cartridge framebuffer and its hand-off to the ST.
 *
 * There is one framebuffer in the shared region ($FA8300, 32,000 bytes,
 * ST low resolution); the ST double-buffers on its own side. A frame is
 * drawn into it in place (md_draw.h, md_video.h) and then published:
 *
 *   if (fb_frame_acquire()) {   // the ST is not reading it
 *     ... draw ...
 *     fb_frame_publish(palette); // the ST copies it at its next VBL
 *   }
 *
 * From the publish until the m68k acknowledges its copy the framebuffer
 * belongs to the ST, and fb_frame_acquire() returns false. Nothing
 * blocks: the emulator keeps running and simply does not draw the
 * frames that fall in that window (see megadrive.c).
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

/* Hand the frame drawn since fb_frame_acquire() to the ST, together with
 * the 16 palette words in `palette` (ST format, applied when the new
 * frame is shown). */
void fb_frame_publish(const uint16_t palette[16]);

/* Frames the ST has acknowledged, and VBLs it has reported, since boot. */
uint32_t fb_frames_acked(void);
uint32_t fb_vbl_count(void);

/* Drain the ROM3 capture ring once, routing each captured cart-bus read
 * to the IKBD demux, the Xpad receiver, the frame acknowledgement and
 * the machine report. */
void fb_pump_rom3(void);

/* What the m68k reported about the machine (bit 1: a TT). Zero until its
 * first report. */
uint8_t fb_machine_caps(void);
#define FB_CAPS_TT 0x02u

#ifdef __cplusplus
}
#endif

#endif /* FB_H */
