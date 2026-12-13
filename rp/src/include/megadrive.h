/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: megadrive.h
 * Description: The Mega Drive emulator front-end: the cartridge menu,
 *              the SD -> flash loader, the emulation loop and its pacing,
 *              and the ST keyboard / joystick / Xpad -> Mega Drive pad
 *              mapping. emul.c drives it.
 */

#ifndef MEGADRIVE_H
#define MEGADRIVE_H

#include "ikbd.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Scan the cartridge folder and open the menu. */
void megadrive_init(void);

/* One key event from the ST keyboard. */
void megadrive_handle_key(const ikbd_key_event_t *k);

/* Do whatever is due: emulate a frame if one is due (drawing it if the
 * framebuffer is free), or redraw the menu. Returns quickly; call it in
 * a loop. */
void megadrive_poll(void);

#ifdef __cplusplus
}
#endif

#endif /* MEGADRIVE_H */
