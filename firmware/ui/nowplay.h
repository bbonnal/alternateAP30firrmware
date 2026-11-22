/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The play screen: the cover, what plays, where in it. Left and Right skip, A or Start pause,
 * B goes back to the lists. */
#ifndef UI_NOWPLAY_H
#define UI_NOWPLAY_H

#include <stdint.h>

void np_init(void);
void np_show(void);
int np_visible(void);
void np_tick(void);                     /* now and then: time, and the track when it changed */
void np_message(const char *text);      /* a line at the bottom for a moment (the volume) */

extern int np_art_result;              /* of the last cover read (art.h; 1: none tried) */
extern uint32_t np_art_ms;              /* and how long it took */

extern int (*np_busy)(void);    /* the platform's: something else waits (the wheel turned) */
extern uint32_t np_art_cancels; /* cover decodes given up for a key */

#endif
