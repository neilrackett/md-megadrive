/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: cart_shared.h
 * Description: Cart 64 KB shared-region layout + cart-bus helpers.
 *
 * The cart shared region at $FA0000..$FAFFFF on the m68k mirrors RP
 * RAM starting at __rom_in_ram_start__. This header defines the
 * region's sub-block offsets (cart image, command sentinel, dirty
 * frame counter, indexed shared variables, palette, audio buffer,
 * APP_FREE, framebuffer) plus the cart_asM68kLong() helper for
 * exact-value uint32_t RP→m68k writes (see the
 * project_cartbus_long_byteswap memory note).
 *
 * The constants used to live in `chandler.h` under the `CHANDLER_*`
 * prefix. The chandler / TPROTOCOL command-channel machinery was
 * removed; the layout constants survived the
 * cull because IKBD and the framebuffer pipeline both need them.
 *
 * Layout must match target/atarist/src/main.s on the m68k side.
 */

#ifndef CART_SHARED_H
#define CART_SHARED_H

#include <inttypes.h>
#include <stdbool.h>

/* All offsets are relative to __rom_in_ram_start__, which mirrors
 * ROM4_ADDR ($FA0000) on the m68k side. Layout (single source of
 * truth, must match target/atarist/src/main.s):
 *
 *   $FA0000  CARTRIDGE             m68k header + code (max 16 KB).
 *                                  The unrolled MOVEM-loop cart->ST
 *                                  copy is emitted inline into
 *                                  userfw.s by the FBDRV_INLINE
 *                                  macro (there is no separate
 *                                  fbdrv block at $2000 any more).
 *   $FA4000  CMD_MAGIC_SENTINEL    4 B  (m68k polls here for
 *                                        NOP / RESET / BOOT_GEM / START)
 *   $FA4004  (reserved)            8 B  (was RANDOM_TOKEN +
 *                                        RANDOM_TOKEN_SEED for the
 *                                        former TPROTOCOL handshake;
 *                                        unused)
 *   $FA400C  FB_FRAME_COUNTER      4 B  (RP-incremented dirty-frame
 *                                        marker; m68k VBL loop skips
 *                                        the cart->ST blit when this
 *                                        is unchanged since the
 *                                        previous iteration)
 *   $FA4010  SHARED_VARIABLES    240 B  (60 indexed 4-byte slots.
 *                                        Slots 0..2 hold SPEAKER,
 *                                        OVERSCAN and the frame's
 *                                        format, slots 12..19
 *                                        PALETTE,
 *                                        below -- the other 49 slots
 *                                        are app-free.)
 *   $FA4010    SPEAKER             2 B  (slot 0; TT internal speaker
 *                                        on/off, see
 *                                        CART_SPEAKER_OFFSET)
 *   $FA4014    (reserved)          2 B  (slot 1; was COLOURS)
 *   $FA4016    OVERSCAN            2 B  (slot 1; an ST's top border,
 *                                        see CART_OVERSCAN_OFFSET)
 *   $FA4018    FRAME_FORMAT        2 B  (slot 2; 16 colours, six
 *                                        planes or 16-colour rows,
 *                                        then ROWS_READY: see "256
 *                                        colours" and "Overscan" below)
 *   $FA4040    PALETTE            32 B  (slots 12..19; 16 ST colour
 *                                        words, applied to
 *                                        $FFFF8240.. by the m68k VBL
 *                                        handler every frame)
 *   $FA4100  YM_REGS            1024 B  (YM2149 registers 0..10 the
 *                                        m68k writes every VBL; see
 *                                        below -- 12 B used)
 *   $FA4300    PAL8              256 B  (a 6-plane frame's 64 colours,
 *                                        in the YM block's spare space)
 *   $FA4500  APP_FREE          15872 B  (~15.5 KB free arena, ends at
 *                                        FRAMEBUFFER)
 *   $FA8300  FRAMEBUFFER       32000 B  (320x200 4 bpp low-res, or in 256
 *                                        colours a ring of 133 6-plane rows,
 *                                        in overscan of 200 4-plane ones)
 *   $FAFFFF  end of region
 */
#define CART_CARTRIDGE_CODE_SIZE         0x4000  /* 16 KB cart-image budget */
#define CART_SHARED_BLOCK_OFFSET         CART_CARTRIDGE_CODE_SIZE
#define CART_CMD_SENTINEL_OFFSET         CART_SHARED_BLOCK_OFFSET
#define CART_FB_FRAME_COUNTER_OFFSET     (CART_SHARED_BLOCK_OFFSET + 0x0C)
#define CART_SHARED_VARIABLES_OFFSET     (CART_SHARED_BLOCK_OFFSET + 0x10)
#define CART_SHARED_VARIABLES_SLOTS      60      /* 240 bytes total */

/* TT internal speaker (SHARED_VARIABLES slot 0, $FA4010): one word, the
 * menu's TT speaker setting, published by the RP every frame
 * (megadrive.c): 0 = off, 1 = on. Zero, as the erased region starts, is
 * off, the default. On a TT only, the m68k applies it at its next VBL by
 * switching bit 6 of the YM's port A (.vbl_loop in userfw.s). Must match
 * SPEAKER_ADDR in userfw.s. */
#define CART_SPEAKER_OFFSET              CART_SHARED_VARIABLES_OFFSET  /* $4010 */

/* Overscan ($FA4016, the second word of slot 1; the first is unused):
 * the menu's OVERSCAN setting, published by the RP every pass of its
 * loop: 0 = off, 1 = the top border open where the ST can (see "Overscan"
 * below). Zero, as the erased region starts, is off, the default. The
 * m68k puts its screen in that mode between frames (check_mode in
 * userfw.s) and reports the mode it is in; the RP draws in whatever the
 * report says. Must match OVERSCAN_ADDR in userfw.s. */
#define CART_OVERSCAN_OFFSET             (CART_SHARED_VARIABLES_OFFSET + 6)  /* $4016 */

/* The frame's format (SHARED_VARIABLES slot 2, $FA4018): one word, written
 * before the frame counter is bumped. CART_FORMAT_16 for a 16-colour
 * frame, CART_FORMAT_PLANES6 for a frame in six planes (see "256 colours"
 * below). The m68k acknowledges a frame that is not in its mode without
 * copying it. Then, at $FA401A, ROWS_READY: the rows of a 6-plane frame
 * in the framebuffer so far. Must match FRAME_FORMAT_ADDR and
 * ROWS_READY_ADDR in userfw.s. */
#define CART_FRAME_FORMAT_OFFSET         (CART_SHARED_VARIABLES_OFFSET + 8)  /* $4018 */
#define CART_ROWS_READY_OFFSET           (CART_SHARED_VARIABLES_OFFSET + 10) /* $401A */
#define CART_FORMAT_16                   0u
#define CART_FORMAT_PLANES6              1u
#define CART_FORMAT_ROWS4                2u

/* 16-entry ST palette published by the RP, applied by the m68k VBL
 * handler to $FFFF8240..$FFFF825E each frame. Format: 16 contiguous
 * 16-bit words. Each word is the standard ST 9-bit palette format
 * 0000.0RRR.0GGG.0BBB. uint16_t writes are transparent across the
 * cart-bus byte-swap so the RP can write the m68k-observable word
 * value directly.
 *
 * Lives inside SHARED_VARIABLES (slots 12..19 = offsets +0x30..0x4F
 * = absolute $FA4040..$FA405F). Apps that don't want RP-driven
 * palette publishing can leave the slot at zeros (= black palette
 * = all-black screen) and write $FFFF8240 from their own m68k code
 * instead. */
#define CART_PALETTE_OFFSET                                                   \
  (CART_SHARED_VARIABLES_OFFSET + (12 * 4))      /* $4040 */
#define CART_PALETTE_ENTRIES             16
#define CART_PALETTE_SIZE                (CART_PALETTE_ENTRIES * 2)  /* 32 B */

/* YM2149 register block, published by the RP after every emulated frame
 * (md_sound.c) and written to the ST's YM by the m68k every VBL
 * (.ym_regs in userfw.s). Eleven registers, 0..10: the three tone
 * periods, the noise period, the mixer and the three volumes -- never
 * the envelope or the I/O ports. Stored as six big-endian words, so
 * register N is the byte at offset N on the m68k side: word i is
 * (reg[2i] << 8) | reg[2i + 1]. The mixer's port-direction bits (7, 6)
 * are always set, as TOS leaves them.
 *
 * It sits where the template's 1 KB audio buffer did, so the offsets of
 * everything after it are unchanged. The 64 colours of a 6-plane frame
 * use 256 bytes of the rest (CART_PAL8_OFFSET, below). Must match
 * YM_REGS_ADDR in userfw.s. */
#define CART_YM_REGS_OFFSET                                                   \
  (CART_SHARED_VARIABLES_OFFSET + (CART_SHARED_VARIABLES_SLOTS * 4))
#define CART_YM_REGS_COUNT               11
#define CART_YM_BLOCK_SIZE               1024

/* Kept for the layout arithmetic below. */
#define CART_AUDIO_BUFFER_OFFSET         CART_YM_REGS_OFFSET
#define CART_AUDIO_BUFFER_SIZE           CART_YM_BLOCK_SIZE

/* APP_FREE arena starts after the audio buffer. */
#define CART_APP_FREE_OFFSET                                                  \
  (CART_AUDIO_BUFFER_OFFSET + CART_AUDIO_BUFFER_SIZE)

/* Framebuffer sized for low-res 4 bpp (320 x 200 = 32000 bytes). Sits
 * flush against the top of the 64 KB region: end = $FB0000 exactly,
 * start = $FB0000 - 32000 = $FA8300. APP_FREE's upper bound is
 * implicitly the framebuffer base. */
#define CART_FRAMEBUFFER_SIZE         32000
#define CART_FRAMEBUFFER_OFFSET       (0x10000 - CART_FRAMEBUFFER_SIZE)
#define CART_REGION_END               0x10000  /* 64 KB shared region top */

/* ---------------------------------------------------------------------
 * Framebuffer chunk layout for the m68k MOVEM blit
 *
 * The m68k FBDRV_INLINE macro copies the cart framebuffer into a
 * hidden ST screen page using a fully unrolled
 *
 *     movem.l (a6)+, d0-d7/a1-a4        ; read 48 bytes
 *     movem.l d0-d7/a1-a4, -(a5)        ; predec store, reverse-order
 *
 * pair per iteration (A0 and A7 omitted from the list: A0 is left
 * free for the caller, A7 keeps the supervisor SP valid so IRQs may
 * fire during the macro). The predec store
 * mode is 4 cycles per iter faster than `d16(a5)` displacement mode
 * (8+8n vs 12+8n on 68000), but it writes each 12-longword group in
 * REVERSE memory order relative to the source -- chunks land in the
 * destination screen page from the END (page+31968) down to the
 * START (page+0).
 *
 * For the screen to display the correct image, the cart-FB at
 * $FA8300 must therefore be laid out with the image's 48-byte chunks
 * already pre-reversed:
 *
 *     cart-FB chunk K (bytes K*48 .. K*48+47)
 *       holds image chunk (665-K)
 *
 *   i.e.:
 *     cart-FB bytes      0 ..    47   <-- image bytes 31920 .. 31967
 *     cart-FB bytes     48 ..    95   <-- image bytes 31872 .. 31919
 *     ...
 *     cart-FB bytes  31920 .. 31967   <-- image bytes     0 ..    47
 *     cart-FB bytes  31968 .. 31999   <-- natural-order 32-byte tail
 *
 * Within each 48-byte chunk the bytes are in natural order; only the
 * chunk-level sequence is reversed.
 *
 * The 32-byte tail at image bytes 31968..31999 (= last 64 pixels of
 * scanline 199) is handled by a separate small `d16(a5)` MOVEM
 * after the main predec unroll, so the RP leaves those bytes in
 * NATURAL (non-reversed) order at cart-FB[31968..31999].
 *
 * Chunks DO NOT align with scanlines (LCM(48, 160) = 480), so this
 * is not a simple row reversal -- each m68k chunk covers exactly
 * scanline (112 pixels at 4 bpp) and may span row boundaries. The
 * RP side writes each converted row straight into its chunks
 * (md_draw_put_row() in md_draw.c): a 160-byte row splits into at
 * most five pieces, each copied to its reversed chunk.
 *
 * The m68k saves ~4 cycles per iteration this way, ~2.7K cycles a
 * copy, for one `lea` to find the end of the page.
 */
#define CART_FB_CHUNK_BYTES           48   /* size of one m68k MOVEM-burst group (12 longwords; A0 and A7 omitted -- A0 is free for the caller, A7 is the SP) */
#define CART_FB_BLIT_LINES            200  /* must match FB_COPY_LINES in target/atarist/src/userfw.s */
#define CART_FB_BLIT_BYTES            (CART_FB_BLIT_LINES * 160)  /* total bytes the m68k blits per VBL (160 = ST 4bpp scanline) */
#define CART_FB_CHUNK_COUNT           (CART_FB_BLIT_BYTES / CART_FB_CHUNK_BYTES)  /* iterations of the unrolled MOVEM-pair */
#define CART_FB_CHUNK_COVERED         (CART_FB_CHUNK_BYTES * CART_FB_CHUNK_COUNT)
#define CART_FB_CHUNK_TAIL            (CART_FB_BLIT_BYTES - CART_FB_CHUNK_COVERED)  /* bytes copied by the m68k via d16(a5) MOVEM after the main predec unroll */

/* Frame hand-off. The RP renders a frame straight into the framebuffer
 * and then bumps the counter at CART_FB_FRAME_COUNTER_OFFSET. At its next
 * VBL the m68k sees the change, copies the palette and the framebuffer
 * into its hidden screen page, flips to it, and acknowledges with one
 * read at FRAME_ACK_WINDOW + (counter & 0xFF) -- after which the RP may
 * write the framebuffer again. Until then it must not: the ST could be
 * in the middle of copying it. See fb_frame_acquire() in fb.c and
 * FRAMEACK_WINDOW_BASE in userfw.s. */
#define CART_FRAME_ACK_WINDOW         0x8400u /* $FB8400, low 16 bits */

/* ---------------------------------------------------------------------
 * 256 colours: TT Low, or a Falcon's 8-plane modes
 *
 * On a TT or a Falcon the m68k can put the screen in an 8-plane mode, and
 * a frame then crosses as six bitplanes: 64 pens, one for each entry of
 * the Mega Drive's colour RAM, so every colour of every line is exact. A
 * row is 320 pixels in 20 groups of 16, each group six plane words (plane
 * 0 first, the leftmost pixel in bit 15): 240 bytes. The m68k puts them
 * in planes 0-5 of each 16-byte group of its page; planes 6 and 7 stay
 * clear, so pens 64-255 are never shown.
 *
 * A frame is 224 rows (a TT; a Falcon on VGA) or 200 (a Falcon on RGB or
 * a TV): more than the framebuffer holds, so it streams through it. The
 * framebuffer is a ring of CART_RING_ROWS rows, row r in slot r % ring,
 * in natural order (no chunk reversal: this copy runs forwards).
 *
 *   1. The RP writes FRAME_FORMAT = CART_FORMAT_PLANES6 and ROWS_READY =
 *      0, then bumps the frame counter.
 *   2. Each row goes into its slot as the VDP draws it, and ROWS_READY
 *      is then raised -- but a slot is only written once the m68k has
 *      copied the row it held before: the m68k reports the rows of the
 *      frame it has copied with a read at CART_ROWS_ACK_WINDOW + that
 *      count, after every batch.
 *   3. After the last row the frame's 64 colours go to CART_PAL8_OFFSET,
 *      and only then is ROWS_READY set to the frame's rows.
 *   4. With every row copied, the m68k latches the colours, flips, and
 *      acknowledges the frame at CART_FRAME_ACK_WINDOW as for 16 colours.
 *      It starts on the next frame once the page it flipped to is on
 *      screen.
 *
 * Colours, one per pen:
 *   TT:     words 0000RRRR GGGGBBBB, as $FF8400 takes them.
 *   Falcon: longs RRRRRR00 GGGGGG00 00000000 BBBBBB00, as $FF9800 does
 *           (written with cart_asM68kLong).
 * Mirrored as PAL8_ADDR, ROW8_BYTES, RING_ROWS and ROWSACK_WINDOW_BASE in
 * userfw.s. */
#define CART_PLANES6_ROW_BYTES        240
#define CART_RING_ROWS                (CART_FRAMEBUFFER_SIZE / CART_PLANES6_ROW_BYTES) /* 133 */
#define CART_ROWS_ACK_WINDOW          0x8C00u /* $FB8C00, low 16 bits */
#define CART_PAL8_OFFSET              (CART_YM_REGS_OFFSET + 0x200) /* $4300 */
#define CART_PAL8_ENTRIES             64

/* ---------------------------------------------------------------------
 * Overscan: an ST's top border open
 *
 * On an ST, STE or Mega STE the m68k can open the top border (Timer A
 * flips the sync rate inside the GLUE's top-border test), which shows 228
 * lines rather than 200: room for all of a Mega Drive's 224. A frame is
 * then 16 colours as usual, but 224 rows of 160 bytes, more than the
 * framebuffer, so it streams through it as a 6-plane frame does: the same
 * steps, with FRAME_FORMAT = CART_FORMAT_ROWS4, a ring of
 * CART_RING4_ROWS rows of CART_ROWS4_ROW_BYTES, each row in the ST's own
 * order (20 groups of four plane words, leftmost pixel in bit 15), and in
 * step 3 the 16 palette words at CART_PALETTE_OFFSET rather than PAL8.
 * The rows acknowledged at CART_ROWS_ACK_WINDOW are this ring's. Mirrored
 * as FORMAT_ROWS4, ROW4_BYTES and RING4_ROWS in userfw.s. */
#define CART_ROWS4_ROW_BYTES          160
#define CART_RING4_ROWS               (CART_FRAMEBUFFER_SIZE / CART_ROWS4_ROW_BYTES) /* 200 */

/* RP→m68k command sentinel values. The m68k polls the longword at
 * CART_CMD_SENTINEL_OFFSET; non-zero values steer it out of the
 * userfw loop or the bootstrap dispatcher. Must match the m68k-side
 * equs in target/atarist/src/main.s. */
/* ---------------------------------------------------------------------
 * FM sound (md_fm.c): a FIFO of signed 8-bit samples at 25,033 Hz, which
 * the m68k copies every VBL into the ring its DMA sound loops over. It
 * takes the top 2 KB of the APP_FREE hole, under the framebuffer (the
 * CART_APP_FREE linker region stops short of it). The RP writes the
 * index of the next sample it will write to CART_AUDIO_PROD_OFFSET
 * (SHARED_VARIABLES slot 3, $FA401C, a word); the m68k reports the index
 * of the next it will read, / 8, with a read at CART_AUDIO_ACK_WINDOW +
 * that. Sample k is byte k on the m68k side, byte k ^ 1 on the RP's.
 * Mirrored as AUDIO_FIFO_ADDR, AUDIO_FIFO_SIZE, AUDIO_PROD_ADDR and
 * AUDIOACK_WINDOW_BASE in userfw.s. */
#define CART_AUDIO_FIFO_SIZE          2048u
#define CART_AUDIO_FIFO_OFFSET        (CART_FRAMEBUFFER_OFFSET - CART_AUDIO_FIFO_SIZE) /* $7B00 */
#define CART_AUDIO_PROD_OFFSET        (CART_SHARED_VARIABLES_OFFSET + 12) /* $401C */
#define CART_AUDIO_ACK_WINDOW         0x8E00u /* $FB8E00, low 16 bits */

#define CART_CMD_NOP        0u
#define CART_CMD_RESET      1u
#define CART_CMD_BOOT_GEM   2u
#define CART_CMD_START      4u

/* Tag a buffer into the .cart_app_free linker section -- the unused
 * RAM between APP_FREE and the framebuffer inside the shared region
 * (see memmap_rp.ld), reclaimed so the 192 KB main RAM region can hold
 * the emulated Mega Drive's 136 KB of RAM, VRAM and Z80 RAM.
 * Mirrors the pico-sdk __scratch_x() idiom. The section is NOLOAD:
 * nothing here is zero-inited by the CRT, so only park buffers first
 * touched after emul_start() has called ERASE_FIRMWARE_IN_RAM(), and
 * never anything a pre-main consumer (newlib, settings, stdio) relies
 * on being zeroed. emul_start() verifies the section stays inside the
 * hole at boot. */
#define __cart_app_free(name) \
  __attribute__((section(".cart_app_free." name)))

/* The cart bus byte-swaps WITHIN each 16-bit word: RP stores LE,
 * m68k reads BE, and the swap makes that transparent for uint16_t.
 * For uint32_t, m68k's BE long-read is two word reads in (high, low)
 * order, but the two 16-bit halves stay in their RP-LE positions --
 * so m68k sees the halves SWAPPED.
 *
 * For exact-value RP→m68k longword protocols (CMD_MAGIC_SENTINEL,
 * etc.) the RP must store the half-swapped value so the m68k's
 * move.l observes the intended uint32_t. Protocols that only care
 * about inequality (the FB dirty-frame counter is the canonical
 * example) don't need this -- both sides see distinct values for
 * distinct writes regardless of the swap. */
static inline uint32_t cart_asM68kLong(uint32_t v) {
  return (v << 16) | (v >> 16);
}

#endif /* CART_SHARED_H */
