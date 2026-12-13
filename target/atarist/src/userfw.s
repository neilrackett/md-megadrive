; Copyright (C) 2026 Neil Rackett
; SPDX-License-Identifier: GPL-3.0-or-later
;
; userfw.s -- MD/MegaDrive's m68k side.
;
; Entry point: USERFW ($FA0800), reached from main.s.
;
; The RP2040 emulates the Mega Drive and draws a frame straight into the
; cartridge framebuffer ($FA8300) whenever the ST has taken the last one.
; This loop is the ST's half of that hand-off, once per VBL:
;
;   1. Write the YM2149 registers the RP publishes (YM_REGS_ADDR): the
;      Mega Drive's PSG, rescaled for the YM.
;   2. Report the machine to the RP (SNDCAP_WINDOW_BASE + caps), which
;      also tells it a VBL has passed, and an Xpad's buttons if there is
;      one.
;   3. If FB_FRAME_COUNTER has changed since the last copy, copy the
;      32,000-byte framebuffer into the hidden screen page (FBDRV_INLINE)
;      and the 16 palette words into RAM, flip the screen to that page,
;      and acknowledge with a read at FRAMEACK_WINDOW_BASE + the
;      counter's low byte. The new page and its palette both take effect
;      at the next VBL: the base registers are latched then, and the VBL
;      handler copies the palette.
;   4. Leave for GEM when the RP posts CMD_BOOT_GEM.
;
; Until the acknowledgement the framebuffer is the ST's: the RP does not
; touch it (rp/src/fb.c). A frame takes ~18 ms to copy on a plain ST,
; which leaves the RP too little of the VBL to draw the next one, so the
; ST shows a new frame every other VBL, 25 a second.
;
; IRQ ownership: TOS's HBL ($68), Timer-A/B/C/D ($134/$120/$114/$110)
; handlers are stubbed to single-rte dummies and the MFP sources are
; disabled. The VBL ($70) and the keyboard ACIA ($118) have handlers of
; our own: IKBD bytes are forwarded to the RP the moment they arrive, as
; a cart-bus read at IKBD_WINDOW_BASE + byte.
;
; --- Constants ----------------------------------------------------

; Atari ST shifter video base registers. Only HIGH+MID are written; the
; STE-only LOW byte stays at TOS's 0, matching our 256-byte-aligned
; screens at $70000 and $78000.
VIDEO_BASE_ADDR_HIGH  equ $FFFF8201
VIDEO_BASE_ADDR_MID   equ $FFFF8203

PALETTE_BASE          equ $FFFF8240          ; 16 hardware palette words

; Scratch word in TOS's _dskbufp ($4C6..$4C9). userfw does no disk I/O,
; so the slot is free while userfw owns the machine. .vbl_loop arms it
; to -1 then `stop`s; userfw_vbl clears it, so a wake by any other IRQ
; stops again.
UFW_VBL_FLAG          equ $4C6               ; word

; State in the tail of screen page A: the shifter shows the first 32,000
; bytes of each 32 KB page, and the copy writes no more, so the 768
; bytes from $77D00 are ours.
UFW_PEND_PAL          equ $00077E00          ; 32 bytes: the palette of the page just flipped to
UFW_SNDCAP            equ $00077F06          ; byte: the machine report (SNDCAP_* bits)
UFW_SPK_STATE         equ $00077F07          ; byte: TT speaker setting last applied ($00 off, $FF on, $01 none yet)
UFW_SPK_PORTA         equ $00077F08          ; byte: YM port A as TOS left it (TT: bit 6 put back on exit)
UFW_LAST_FRAME        equ $00077F10          ; longword: FB_FRAME_COUNTER at the last copy
UFW_PAL_PENDING       equ $00077F14          ; word: non-zero = userfw_vbl applies UFW_PEND_PAL
UFW_CPU               equ $00077F16          ; word: the _CPU cookie, 0/10/20/30/40/60
UFW_OLD_CACR          equ $00077F18          ; longword: a 68020 or later's CACR, at start
UFW_XPAD_HDR          equ $00077FD0          ; longword: Xpad block base, 0 = no provider
UFW_XPAD_BUF0         equ $00077FD4          ; longword: address of pad 0 in buffer 0
UFW_XPAD_BUF1         equ $00077FD8          ; longword: address of pad 0 in buffer 1
UFW_VBL_VEC_SAVE      equ $00077FE0          ; longword: TOS VBL vector ($70)
UFW_PHYSBASE_SAVE     equ $00077FE8          ; longword: XBIOS Physbase result
UFW_SCREEN_PAGE       equ $00077FEC          ; longword: current draw page address

; Number of 320-px lines the copy covers. FBDRV_TAIL_BYTES depends on it
; (see the macro).
FB_COPY_LINES         equ 200
FB_ROW_BYTES          equ 160                 ; 320 px * 4 bpp / 8

; fbdrv iteration arithmetic.
FBDRV_ITER_BYTES      equ 48                            ; 12 longwords: D0-D7 + A1-A4
FBDRV_TOTAL_BYTES     equ (FB_COPY_LINES * FB_ROW_BYTES)
FBDRV_MAIN_ITERS      equ (FBDRV_TOTAL_BYTES / FBDRV_ITER_BYTES)
FBDRV_MAIN_BYTES      equ (FBDRV_MAIN_ITERS * FBDRV_ITER_BYTES)
FBDRV_TAIL_BYTES      equ (FBDRV_TOTAL_BYTES - FBDRV_MAIN_BYTES)  ; 32 at 200 lines
FBDRV_TAIL_DISP       equ FBDRV_MAIN_BYTES

;----------------------------------------------------------------
; FBDRV_INLINE -- fully unrolled cart->ST screen framebuffer copy.
;
; Each REPT iteration emits:
;   movem.l (a6)+, d0-d7/a1-a4   ; read 48 B forward
;   movem.l d0-d7/a1-a4, -(a5)   ; predec store
;
; A7 (SP) is not in the list, so IRQs can fire during the copy; A0 is
; left out too and is free for the caller.
;
; Predec mode is 4 cycles faster per iteration than d16(a5), at the cost
; of storing each 48-byte chunk in reverse order relative to the source,
; from the page end down to its start. The RP lays the cart framebuffer
; out with its chunks pre-reversed so the image lands the right way round
; (cart_shared.h, "Framebuffer chunk layout for the m68k MOVEM blit").
;
; Caller: A5 = destination page + FBDRV_MAIN_BYTES. Clobbers D0-D7,
; A1-A4, A6; leaves A5 at the page start.
FBDRV_INLINE          macro
    movea.l #UFW_FB_SRC, a6
    rept    FBDRV_MAIN_ITERS
    movem.l (a6)+, d0-d7/a1-a4
    movem.l d0-d7/a1-a4, -(a5)
    endr
    ; The last FBDRV_TAIL_BYTES, which the RP leaves in natural order,
    ; forwards via d16(a5). The register list must hold exactly
    ; FBDRV_TAIL_BYTES/4 longwords: d0-d7 for the 32 bytes of 200 lines.
    ifne    FBDRV_TAIL_BYTES
    movem.l (a6)+, d0-d7
    movem.l d0-d7, FBDRV_TAIL_DISP(a5)
    endc
                      endm

VBL_VECTOR            equ $70

; FB dirty-frame counter ($FA400C): written by the RP, last, after it has
; finished a frame and its palette. Must match main.s and cart_shared.h.
FB_FRAME_COUNTER      equ $00FA400C

; RP->m68k command sentinel. Must agree with main.s.
CMD_MAGIC_SENTINEL    equ $00FA4000
CMD_BOOT_GEM          equ 2

; The frame's 16 ST palette words, published with it (CART_PALETTE_OFFSET).
PALETTE_ADDR          equ $00FA4040

; Screen pages.
UFW_SCREEN_A          equ $00070000
UFW_SCREEN_B          equ $00078000
UFW_SCREEN_XOR        equ (UFW_SCREEN_A ^ UFW_SCREEN_B)

UFW_FB_SRC            equ $00FA8300           ; FRAMEBUFFER_ADDR

; --- YM2149 --------------------------------------------------------
; Write a register number to YM_SELECT, then its value to YM_DATA.
YM_SELECT             equ $FFFF8800
YM_DATA               equ $FFFF8802
YM_REG_MIXER          equ 7
YM_REG_CHA_VOL        equ 8
YM_REG_PORT_A         equ 14                 ; I/O port A: floppy selects, RTS/DTR, printer strobe, bits 6/7 per machine
YM_PORTA_TT_SPEAKER   equ 6                  ; TT: set = internal speaker off; TOS leaves it clear (on)
YM_MIXER_SILENT       equ $FF                ; every tone and noise off, both ports outputs

; Registers 0..10 as the RP publishes them (cart_shared.h
; CART_YM_REGS_OFFSET / CART_YM_REGS_COUNT): byte N is register N.
YM_REGS_ADDR          equ $00FA4100
YM_REGS_COUNT         equ 11

; The menu's TT speaker setting (CART_SPEAKER_OFFSET): one word, 0 = off.
SPEAKER_ADDR          equ $00FA4010

; --- IKBD ------------------------------------------------------------
; Keyboard ACIA at $FFFFFC00/02 (status bit 0 = RX ready, bit 1 = TX
; empty). The MIDI ACIA at $FFFFFC04/06 shares the one MFP interrupt, so
; the handler drains it too.
ACIA_KBD_STATUS       equ $FFFFFC00
ACIA_KBD_DATA         equ $FFFFFC02
ACIA_MIDI_STATUS      equ $FFFFFC04
ACIA_MIDI_DATA        equ $FFFFFC06
MFP_ACIA_BIT          equ 6                  ; IERB/IMRB bit for keyboard/MIDI ACIA

; MC68901 MFP registers (subset we manipulate).
MFP_IERA              equ $FFFFFA07
MFP_IERB              equ $FFFFFA09
MFP_IMRA              equ $FFFFFA13
MFP_IMRB              equ $FFFFFA15
MFP_VR                equ $FFFFFA17          ; bit 3 = S: 1 = software EOI, 0 = auto-EOI
MFP_TACR              equ $FFFFFA19
MFP_TBCR              equ $FFFFFA1B

; IRQ vector slots we take over.
VEC_HBL               equ $68
VEC_TIMERD            equ $110
VEC_TIMERC            equ $114
VEC_ACIA              equ $118
VEC_TIMERB            equ $120
VEC_TIMERA            equ $134

; --- ROM3 report windows (captured by the RP's commemul ring) --------
; The m68k cannot write the shared region, so it talks to the RP by
; reading addresses in $FB0000..$FBFFFF: the high byte says what, the
; low byte carries a value.
IKBD_WINDOW_BASE      equ $FB8200            ; + IKBD byte
FRAMEACK_WINDOW_BASE  equ $FB8400            ; + low byte of the frame copied (CART_FRAME_ACK_WINDOW)
SNDCAP_WINDOW_BASE    equ $FB8600            ; + SNDCAP bits, every VBL
SNDCAP_TT_SPEAKER     equ 1                  ; bit: a TT, whose internal speaker the menu switches

; Cookie jar (_p_cookies).
COOKIE_JAR_PTR        equ $000005A0          ; longword: cookie jar base (0 = none)
COOKIE_MCH            equ $5F4D4348          ; '_MCH'; value high word = machine
COOKIE_CPU            equ $5F435055          ; '_CPU'; 0, 10, 20, 30, 40 or 60
MCH_TT                equ 2                  ; _MCH high word of a TT

; --- Xpad: extended controller input ------------------------------
; Xpad (https://github.com/neilrackett/atarist-xpad) is an open standard
; for describing a modern gamepad to ST software: a provider publishes a
; shared block and installs the 'XPAD' cookie pointing at it; consumers
; poll it. It is how MD/MegaDrive reaches the pad's A, C and Start, which a
; one-button ST joystick cannot express.
;
; This is the CONSUMER half. We locate and validate the block once at
; boot, then read pad 0 every VBL and forward its button mask to the RP.
; Nothing here is required: with no provider the RP falls back to the
; IKBD joystick, which is the standard's own fallback ladder.
;
; Header layout (v1, big-endian, see xpad.h):
;    0  magic       long  'XPAD'
;    4  version     word  major<<8 | minor
;    6  hdr_size    word
;    8  pads_offset word
;   10  pad_size    word
;   12  caps        word
;   14  seq         word   bumped on every commit, BEFORE active flips
;   16  pad_count   byte   1..4
;   17  active      byte   front buffer index, 0 or 1
; XPAD_PAD (12 bytes): 0 buttons(long), 4..9 axes/triggers,
;   10 type (0 = disconnected), 11 flags.
; ABI equates come from the xpad submodule (lib/xpad), generated from
; xpad.h by its own build so they cannot drift from the header. The file
; is staged into src/inc/ by target/atarist/build.sh -- see the note
; there about stcmd mounting only this folder.
    include "inc/xpad.inc"

; Xpad report windows: the low and high bytes of pad 0's button mask,
; emitted every VBL as two cart-bus reads. HIGH is emitted first and the
; RP latches it, committing the pair when the LOW byte lands, so a ring
; drain that falls between the two reads can't tear the value.
XPAD_HI_WINDOW_BASE   equ $FB8800
XPAD_LO_WINDOW_BASE   equ $FB8A00

; XPAD_ENABLE=1 compiles the Xpad consumer in. Off by default: it is
; the newest code on the boot path, it dereferences a pointer handed
; over by a third party, and until the emulator itself is proven on
; hardware it is one variable too many. With it off the RP simply never
; receives a report and falls back to the IKBD joystick, which is the
; standard's own fallback ladder -- nothing else changes.
    ifnd    XPAD_ENABLE
XPAD_ENABLE           equ 0
    endc

; Save area for vectors + MFP regs we restore on exit: the top 32 bytes
; of the 4 KB copied-code area below ST screen memory (pre_auto in
; main.s relocates its bootstrap there; the top is free).
;   offset  0: $68  HBL vector save (long)
;   offset  4: $110 Timer-D vector save (long)
;   offset  8: $114 Timer-C vector save (long)
;   offset 12: $118 ACIA vector save (long)
;   offset 16: $120 Timer-B vector save (long)
;   offset 20: $134 Timer-A vector save (long)
;   offset 24: MFP IERA save (byte)
;   offset 25: MFP IERB save (byte)
;   offset 26: MFP IMRA save (byte)
;   offset 27: MFP IMRB save (byte)
;   offset 28: MFP VR save (byte)
UFW_SAVE_SIZE         equ 32

    section text

userfw:
    ; --- Boot setup (runs once) ---

    ; Save the original screen base so we can restore it on exit.
    move.w  #2, -(sp)                ; XBIOS Physbase
    trap    #14
    addq.l  #2, sp
    move.l  d0, UFW_PHYSBASE_SAVE

    ; --- The CPU, and a TT? ------------------------------------------
    ; One walk of the jar for _CPU and _MCH. A null jar or a missing
    ; cookie is a 68000 ST. Clobbers D0-D2/A0, reloaded below.
    clr.w   UFW_CPU
    moveq   #0, d2                   ; SNDCAP bits
    move.l  COOKIE_JAR_PTR.w, d1
    beq.s   .jar_done
    movea.l d1, a0
.jar_loop:
    move.l  (a0), d1                 ; cookie tag
    beq.s   .jar_done                ; tag 0 = end of jar
    cmp.l   #COOKIE_CPU, d1
    bne.s   .jar_not_cpu
    move.w  6(a0), UFW_CPU           ; low word of the value
.jar_not_cpu:
    cmp.l   #COOKIE_MCH, d1
    bne.s   .jar_next
    cmpi.w  #MCH_TT, 4(a0)           ; high word of the _MCH value
    bne.s   .jar_next
    bset    #SNDCAP_TT_SPEAKER, d2
.jar_next:
    addq.l  #8, a0
    bra.s   .jar_loop
.jar_done:
    move.b  d2, UFW_SNDCAP
    move.b  #1, UFW_SPK_STATE        ; neither off nor on: the first VBL applies the setting

    ; A 68020 or later (a TT, a Falcon): its data cache off before the
    ; loop reads the cartridge, or a read the cache answered would
    ; never reach the RP and a stale frame counter would stop the
    ; picture. Its instruction cache stays on, both emptied. A 68040 or
    ; 68060: both off, written back first. TOS 3.06's PMMU already makes
    ; the cartridge cache-inhibited on a TT, but nothing promises that
    ; of every TOS. Put back as it was on the way out.
    cmpi.w  #20, UFW_CPU
    blo.s   .cache_done
    dc.w    $4E7A, $0002             ; movec cacr, d0
    move.l  d0, UFW_OLD_CACR
    cmpi.w  #40, UFW_CPU
    bhs.s   .cache_040
    move.l  #$0809, d0               ; EI, CI, CD
    dc.w    $4E7B, $0002             ; movec d0, cacr
    bra.s   .cache_done
.cache_040:
    dc.w    $F4F8                    ; cpusha bc
    moveq   #0, d0
    dc.w    $4E7B, $0002             ; movec d0, cacr
.cache_done:

    ; --- Locate an Xpad provider (optional) -----------------------
    ; Walk the jar for 'XPAD', then validate the block the way
    ; xpad_valid() does: right magic, a major version we understand,
    ; and layout fields describing a pad area that fits inside the
    ; block. Everything the per-VBL read trusts is checked here once,
    ; so that path is a straight load. On any failure UFW_XPAD_HDR
    ; stays 0 and the RP never hears from us.
    ;
    ; The two pad-0 addresses are precomputed now (the header's layout
    ; fields never change) so the VBL path needs no multiply:
    ;   buffer b, pad i  =  base + pads_offset
    ;                       + (b * pad_count + i) * pad_size
    ; Clobbers D0/D1/D2/A0/A1 -- all reloaded by the boot code below.
    ifne    XPAD_ENABLE
    clr.l   UFW_XPAD_HDR
    move.l  COOKIE_JAR_PTR.w, d1
    beq     .xpad_done
    movea.l d1, a0
.xpad_cookie_loop:
    move.l  (a0), d1                 ; cookie tag
    beq     .xpad_done               ; tag 0 = end of jar, no Xpad
    cmp.l   #XPAD_COOKIE, d1         ; the jar tag, not XPAD_MAGIC
    beq.s   .xpad_found
    addq.l  #8, a0                   ; next 8-byte entry (tag, value)
    bra.s   .xpad_cookie_loop
.xpad_found:
    move.l  4(a0), d1                ; cookie value = block address
    beq     .xpad_done
    btst    #0, d1                   ; odd pointer would bus-error below
    bne     .xpad_done
    movea.l d1, a1
    cmp.l   #XPAD_MAGIC, (a1)        ; XPAD.magic -- the block sentinel,
                                     ; deliberately a different constant
                                     ; from the jar tag matched above
    bne     .xpad_done
    cmpi.b  #XPAD_VER_MAJOR, XPAD_VERSION_OFF(a1)   ; high byte = major
    bne     .xpad_done

    moveq   #0, d0
    move.b  XPAD_PADCOUNT_OFF(a1), d0
    beq     .xpad_done               ; no slots at all
    move.w  XPAD_PADSIZE_OFF(a1), d1
    cmp.w   #XPAD_PAD_SIZE_V1, d1
    blo     .xpad_done               ; smaller than v1 = broken provider

    ; pads_offset + 2 * pad_count * pad_size must fit in hdr_size.
    ; pad_count <= 255 and pad_size is a word, so the mulu result is
    ; taken as a long and compared unsigned -- an absurd pad_size then
    ; fails the test rather than wrapping into it.
    move.w  d1, d2
    mulu    d0, d2                   ; d2 = pad_count * pad_size (long)
    add.l   d2, d2                   ; both buffers
    moveq   #0, d1
    move.w  XPAD_PADSOFF_OFF(a1), d1
    add.l   d1, d2
    moveq   #0, d1
    move.w  XPAD_HDRSIZE_OFF(a1), d1
    cmp.l   d1, d2
    bhi     .xpad_done               ; pad area runs past the block

    ; Precompute pad 0 in each buffer and publish the block pointer
    ; last, so the VBL path never sees half-built state.
    moveq   #0, d1
    move.w  XPAD_PADSOFF_OFF(a1), d1
    move.l  a1, d2
    add.l   d1, d2
    move.l  d2, UFW_XPAD_BUF0
    moveq   #0, d1
    move.w  XPAD_PADSIZE_OFF(a1), d1
    mulu    d0, d1                   ; pad_count * pad_size = buffer stride
    add.l   d1, d2
    move.l  d2, UFW_XPAD_BUF1
    move.l  a1, UFW_XPAD_HDR
.xpad_done:
    endc

    ; Nothing copied yet: the RP's counter starts at 0 with nothing
    ; drawn, so 0 is "seen". After an ST reset the RP's counter carries
    ; on from wherever it was, and the first VBL copies what is there.
    clr.l   UFW_LAST_FRAME
    clr.w   UFW_PAL_PENDING

    ; Save TOS's VBL vector and install ours.
    move.l  VBL_VECTOR.w, UFW_VBL_VEC_SAVE
    lea     userfw_vbl(pc), a0
    move.l  a0, VBL_VECTOR.w

    ; A5 = save area pointer (physbase - 32).
    movea.l UFW_PHYSBASE_SAVE, a5
    lea     -UFW_SAVE_SIZE(a5), a5

    ; Mask all maskable IRQs while we rewrite vectors + MFP state.
    move.w  sr, -(sp)
    ori.w   #$0700, sr

    move.l  VEC_HBL.w, 0(a5)
    move.l  VEC_TIMERD.w, 4(a5)
    move.l  VEC_TIMERC.w, 8(a5)
    move.l  VEC_ACIA.w, 12(a5)
    move.l  VEC_TIMERB.w, 16(a5)
    move.l  VEC_TIMERA.w, 20(a5)
    move.b  MFP_IERA.w, 24(a5)
    move.b  MFP_IERB.w, 25(a5)
    move.b  MFP_IMRA.w, 26(a5)
    move.b  MFP_IMRB.w, 27(a5)
    move.b  MFP_VR.w, 28(a5)

    ; A TT: save port A as TOS left it, so the exit can put the internal
    ; speaker back the way it found it (.vbl_loop switches it).
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_saved
    move.b  #YM_REG_PORT_A, YM_SELECT.w
    move.b  YM_SELECT.w, UFW_SPK_PORTA   ; a read of the select register reads the latched one
.spk_saved:

    ; Dummies at HBL / Timer-A / B / C / D; our handler at the ACIA.
    lea     userfw_dummy_irq(pc), a0
    move.l  a0, VEC_HBL.w
    move.l  a0, VEC_TIMERD.w
    move.l  a0, VEC_TIMERC.w
    move.l  a0, VEC_TIMERB.w
    move.l  a0, VEC_TIMERA.w
    lea     userfw_acia_irq(pc), a0
    move.l  a0, VEC_ACIA.w

    ; Stop the timers and disable + mask every MFP source.
    clr.b   MFP_TBCR.w
    clr.b   MFP_TACR.w
    clr.b   MFP_IERA.w
    clr.b   MFP_IERB.w
    clr.b   MFP_IMRA.w
    clr.b   MFP_IMRB.w

    ; Auto-EOI (clear the S bit): the ACIA handler never writes an
    ; in-service acknowledge.
    move.b  28(a5), d0
    andi.b  #$F7, d0
    move.b  d0, MFP_VR.w

    ; YM silent until the RP says otherwise.
    lea     YM_SELECT.w, a1
    moveq   #0, d1
.ym_clear:
    move.b  d1, (a1)
    clr.b   2(a1)
    addq.b  #1, d1
    cmpi.b  #YM_REGS_COUNT, d1
    bne.s   .ym_clear
    move.b  #YM_REG_MIXER, (a1)
    move.b  #YM_MIXER_SILENT, 2(a1)

    bset    #MFP_ACIA_BIT, MFP_IERB.w     ; keyboard/MIDI ACIA IRQ on
    bset    #MFP_ACIA_BIT, MFP_IMRB.w     ; and unmasked

    move.w  (sp)+, sr

    ; --- The IKBD for joystick play: mouse reporting off ($12), joystick
    ; event reporting on ($14). Keyboard scancodes carry on alongside.
.ikbd_tx_mouse:
    btst    #1, ACIA_KBD_STATUS.w        ; TX data register empty?
    beq.s   .ikbd_tx_mouse
    move.b  #$12, ACIA_KBD_DATA.w
.ikbd_tx_joy:
    btst    #1, ACIA_KBD_STATUS.w
    beq.s   .ikbd_tx_joy
    move.b  #$14, ACIA_KBD_DATA.w

    ; The hidden page, and the screen base's HIGH byte, the same for both
    ; pages: only the MID byte changes from here on.
    move.l  #UFW_SCREEN_A, UFW_SCREEN_PAGE
    move.b  #(UFW_SCREEN_A >> 16), VIDEO_BASE_ADDR_HIGH.w

    ; IPL 3: the VBL (4) and the MFP (6) get through.
    move.w  #$2300, sr

    ; --- Per-VBL loop ---
.vbl_loop:
    move.w  #-1, UFW_VBL_FLAG.w
.wait_vbl:
    stop    #$2300
    tst.w   UFW_VBL_FLAG.w
    bne.s   .wait_vbl

    ; The YM, from the RP's registers 0..10. Nothing else drives the YM
    ; while the loop runs (the TT speaker code below is the loop too).
    lea     YM_REGS_ADDR, a1
    lea     YM_SELECT.w, a2
    moveq   #0, d1
.ym_write:
    move.b  d1, (a2)
    move.b  (a1)+, 2(a2)
    addq.b  #1, d1
    cmpi.b  #YM_REGS_COUNT, d1
    bne.s   .ym_write

    ; The TT's internal speaker, as the menu has it (SPEAKER_ADDR).
    ; Setting bit 6 of the YM's port A switches it off; TOS leaves it
    ; clear, with the speaker on. Only on a TT, and only when the setting
    ; has changed (UFW_SPK_STATE starts at neither, so the first VBL
    ; applies it). The other port A bits are the floppy selects, the
    ; printer strobe, RTS/DTR and the LAN select, so this is a
    ; read-modify-write, at IPL 7 because the latch is shared.
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_done                     ; not a TT
    tst.w   SPEAKER_ADDR
    sne     d1                            ; d1: $FF on, $00 off
    cmp.b   UFW_SPK_STATE, d1
    beq.s   .spk_done                     ; as it is already
    move.b  d1, UFW_SPK_STATE
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    move.b  #YM_REG_PORT_A, (a2)
    move.b  (a2), d0                      ; port A as it stands
    bset    #YM_PORTA_TT_SPEAKER, d0      ; off...
    tst.b   d1
    beq.s   .spk_write
    bclr    #YM_PORTA_TT_SPEAKER, d0      ; ...or on
.spk_write:
    move.b  d0, 2(a2)                     ; YM_DATA
    move.w  (sp)+, sr
.spk_done:

    ; The machine report, every VBL: it is also the RP's VBL tick.
    moveq   #0, d1
    move.b  UFW_SNDCAP, d1
    lea     SNDCAP_WINDOW_BASE, a1
    tst.b   (a1, d1.w)

    ; Report pad 0's Xpad buttons to the RP, when a provider was found
    ; at boot. Read tear-free the way the standard prescribes: sample
    ; seq and active, copy, then recheck both -- the provider bumps seq
    ; before flipping active, so a mismatch means the copy straddled a
    ; refresh and this frame is simply skipped. A disconnected slot
    ; (type 0) is skipped too, which is what tells the RP to fall back
    ; to the IKBD joystick. D0-D3/A1/A2 are scratch here.
    ifne    XPAD_ENABLE
    move.l  UFW_XPAD_HDR, d1
    beq.s   .no_xpad
    movea.l d1, a1
    move.w  XPAD_SEQ_OFF(a1), d3         ; seq before
    moveq   #0, d2
    move.b  XPAD_ACTIVE_OFF(a1), d2      ; front buffer index
    beq.s   .xpad_buf0
    movea.l UFW_XPAD_BUF1, a2
    bra.s   .xpad_have_buf
.xpad_buf0:
    movea.l UFW_XPAD_BUF0, a2
.xpad_have_buf:
    move.l  (a2), d0                     ; buttons
    tst.b   XPAD_PAD_TYPE(a2)        ; 0 = nothing in this slot
    beq.s   .no_xpad
    cmp.b   XPAD_ACTIVE_OFF(a1), d2      ; buffer flipped under us?
    bne.s   .no_xpad
    cmp.w   XPAD_SEQ_OFF(a1), d3         ; refreshed under us?
    bne.s   .no_xpad
    ; High byte first, low byte second -- the RP commits the pair on the
    ; low byte, so the two reads are atomic from its side.
    ; Only D1's low word indexes the window, so the high byte needs a
    ; word shift (which leaves the top 8 bits clear -- no mask) and the
    ; low byte a zero-extended byte move.
    move.w  d0, d1
    lsr.w   #8, d1
    lea     XPAD_HI_WINDOW_BASE, a2
    tst.b   (a2, d1.w)
    moveq   #0, d1
    move.b  d0, d1
    lea     XPAD_LO_WINDOW_BASE, a2
    tst.b   (a2, d1.w)
.no_xpad:
    endc

    ; A new frame? The RP writes the counter last, so once it has changed
    ; the framebuffer and the palette beside it are complete, and they
    ; stay put until we acknowledge.
    move.l  FB_FRAME_COUNTER, d0
    cmp.l   UFW_LAST_FRAME, d0
    beq     .input_check
    move.l  d0, UFW_LAST_FRAME

    ; A5 = END of the destination page's chunk-covered region; the copy
    ; walks it back to the page start.
    movea.l UFW_SCREEN_PAGE, a5
    lea     FBDRV_MAIN_BYTES(a5), a5
    FBDRV_INLINE

    ; The frame's palette into RAM, for userfw_vbl to apply when the
    ; page we have just written goes up.
    lea     PALETTE_ADDR, a1
    lea     UFW_PEND_PAL, a2
    movem.l (a1), d0-d7
    movem.l d0-d7, (a2)

    ; Flip: the base registers are latched at the next VBL, and the
    ; palette is applied then too. Both together, so a VBL can't fall
    ; between them.
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    move.b  UFW_SCREEN_PAGE+2, VIDEO_BASE_ADDR_MID.w
    move.w  #1, UFW_PAL_PENDING
    move.w  (sp)+, sr

    move.l  a5, d0                        ; A5 is back at the page start
    eor.l   #UFW_SCREEN_XOR, d0
    move.l  d0, UFW_SCREEN_PAGE

    ; Acknowledge: the framebuffer is the RP's again.
    moveq   #0, d1
    move.b  UFW_LAST_FRAME+3, d1          ; the counter's low byte
    lea     FRAMEACK_WINDOW_BASE, a1
    tst.b   (a1, d1.w)

.input_check:
    ; Exit when the RP posts CMD_BOOT_GEM (the menu's EXIT TO GEM).
    move.l  CMD_MAGIC_SENTINEL, d0
    cmp.l   #CMD_BOOT_GEM, d0
    bne     .vbl_loop

    ; --- Exit: restore IRQ state and return to TOS --------------------
    ori.w   #$0700, sr

    ; The YM silent.
    lea     YM_SELECT.w, a1
    moveq   #8, d1
.ym_quiet:
    move.b  d1, (a1)
    clr.b   2(a1)
    addq.b  #1, d1
    cmpi.b  #YM_REGS_COUNT, d1
    bne.s   .ym_quiet
    move.b  #YM_REG_MIXER, (a1)
    move.b  #YM_MIXER_SILENT, 2(a1)

    ; A TT: its internal speaker back as TOS had it. Only bit 6.
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_restored
    move.b  #YM_REG_PORT_A, YM_SELECT.w
    move.b  YM_SELECT.w, d0
    bclr    #YM_PORTA_TT_SPEAKER, d0
    btst    #YM_PORTA_TT_SPEAKER, UFW_SPK_PORTA
    beq.s   .spk_restore
    bset    #YM_PORTA_TT_SPEAKER, d0
.spk_restore:
    move.b  d0, YM_DATA.w
.spk_restored:

    ; The caches as TOS had them, emptied first.
    cmpi.w  #20, UFW_CPU
    blo.s   .cache_back_done
    move.l  UFW_OLD_CACR, d0
    cmpi.w  #40, UFW_CPU
    bhs.s   .cache_back_040
    ori.w   #$0808, d0               ; CI, CD
    dc.w    $4E7B, $0002             ; movec d0, cacr
    bra.s   .cache_back_done
.cache_back_040:
    dc.w    $F4D8                    ; cinva bc
    dc.w    $4E7B, $0002             ; movec d0, cacr
.cache_back_done:

    movea.l UFW_PHYSBASE_SAVE, a5
    lea     -UFW_SAVE_SIZE(a5), a5

    clr.b   MFP_TBCR.w
    clr.b   MFP_TACR.w
    move.b  24(a5), MFP_IERA.w
    move.b  25(a5), MFP_IERB.w
    move.b  26(a5), MFP_IMRA.w
    move.b  27(a5), MFP_IMRB.w
    move.b  28(a5), MFP_VR.w

    move.l  0(a5), VEC_HBL.w
    move.l  4(a5), VEC_TIMERD.w
    move.l  8(a5), VEC_TIMERC.w
    move.l  12(a5), VEC_ACIA.w
    move.l  16(a5), VEC_TIMERB.w
    move.l  20(a5), VEC_TIMERA.w
    move.l  UFW_VBL_VEC_SAVE, VBL_VECTOR.w

    move.w  #$2300, sr

    ; Restore the screen base via XBIOS Setscreen.
    move.w  #-1, -(sp)                ; no rez change
    move.l  UFW_PHYSBASE_SAVE, -(sp)  ; physical screen
    move.l  UFW_PHYSBASE_SAVE, -(sp)  ; logical screen
    move.w  #5, -(sp)                 ; XBIOS Setscreen
    trap    #14
    lea     12(sp), sp
    rts

; -------------------------------------------------------------------
; userfw_vbl -- VBL interrupt handler. Clears UFW_VBL_FLAG, so the loop
; can tell a VBL wake from any other, and applies the palette of a page
; the loop has just flipped to: the base registers have been latched by
; now, so the new page and its colours appear together. A0/A1 are saved,
; since the VBL can land in the middle of the copy.
;
; This replaces TOS's VBL handler entirely while userfw runs, so the
; mouse, cursor blink, key repeat and _vblqueue all stop.
userfw_vbl:
    clr.w   UFW_VBL_FLAG.w
    tst.w   UFW_PAL_PENDING
    beq.s   .vbl_done
    move.l  a0, -(sp)
    move.l  a1, -(sp)
    lea     UFW_PEND_PAL, a0
    lea     PALETTE_BASE.w, a1
    rept    8
    move.l  (a0)+, (a1)+
    endr
    clr.w   UFW_PAL_PENDING
    movea.l (sp)+, a1
    movea.l (sp)+, a0
.vbl_done:
    rte

; -------------------------------------------------------------------
; userfw_acia_irq -- keyboard/MIDI ACIA IRQ handler.
;
; Reads each IKBD byte the instant it arrives -- interrupt-driven, so no
; byte is lost -- and forwards it to the RP over the same cart-bus
; window. This is what makes multi-byte joystick packets survive
; (polling drops them).
;
; The keyboard and MIDI ACIAs share this one MFP interrupt (IERB bit 6),
; so the MIDI ACIA is drained as well -- otherwise its level-asserted
; IRQ line could re-trigger us forever. MFP is auto-EOI (VR S=0), so no
; in-service ack. Only D0/A1 are touched, and both are saved, so the
; handler is safe to fire mid-copy (which holds D0-D7/A1-A4 live).
userfw_acia_irq:
    move.l  d0, -(sp)
    move.l  a1, -(sp)
    lea     IKBD_WINDOW_BASE, a1
    btst    #0, ACIA_KBD_STATUS.w         ; keyboard RX-data-ready?
    beq.s   .acia_midi
    moveq   #0, d0                        ; clean 0..255 word
    move.b  ACIA_KBD_DATA.w, d0           ; read byte (clears kbd RX-full)
    tst.b   (a1, d0.w)                    ; forward via cart-bus read
.acia_midi:
    btst    #0, ACIA_MIDI_STATUS.w        ; drain MIDI too (shared IRQ line)
    beq.s   .acia_done
    move.b  ACIA_MIDI_DATA.w, d0          ; read + discard
.acia_done:
    movea.l (sp)+, a1
    move.l  (sp)+, d0
    rte

; -------------------------------------------------------------------
; userfw_dummy_irq -- single-rte IRQ handler for vectors we want to
; silence (HBL $68, Timer-A $134, Timer-B $120, Timer-C $114,
; Timer-D $110). Stopping TOS's handlers cuts the per-frame jitter they
; impose on the copy; we don't need their behaviour because MD/MegaDrive
; owns the screen and the IKBD until the exit.
userfw_dummy_irq:
    rte
