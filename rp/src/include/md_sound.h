/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: md_sound.h
 * Description: The Mega Drive's SN76489 PSG on the ST's YM2149.
 *
 * Both are three-channel square-wave PSGs, so the PSG's state maps onto
 * YM registers almost directly: periods rescaled for the YM's 2 MHz
 * clock, the PSG's 2 dB attenuation steps turned into the YM's ~3 dB
 * volume steps, and the PSG's separate noise channel moved onto
 * whichever YM channel is quietest. Once per emulated frame the result
 * is published to the shared region, and the m68k writes it to the YM
 * every VBL. The YM2612 FM chip is not heard.
 */

#ifndef MD_SOUND_H
#define MD_SOUND_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Silence the published registers. */
void md_sound_init(void);

/* The PSG's clock: PAL (true) or NTSC. */
void md_sound_set_pal(bool pal);

/* Publish the PSG's current state, or silence when `audible` is false. */
void md_sound_frame(bool audible);

#ifdef __cplusplus
}
#endif

#endif /* MD_SOUND_H */
