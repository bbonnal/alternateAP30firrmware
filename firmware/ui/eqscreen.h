/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's screen: Left and Right go through the presets and the user's own curve, drawn
 * as it will sound (20 Hz to 20 kHz, 12 dB up and down). On the user's own curve A opens the
 * bands: Left and Right choose one, Up and Down set it, A or B close them. B goes back. */
#ifndef UI_EQSCREEN_H
#define UI_EQSCREEN_H

#include "eq.h"

/* Given by the platform: the curve to play with from now on (n = 0: none). 0: this build has
 * no equaliser, and Settings does not offer it. */
extern void (*app_eq)(const struct eq_curve *c);
/* What the sound path does with it for the track that plays (eq_feed.h: EQF_*); may be 0 */
extern int (*app_eq_state)(void);

void eqs_apply(void);                   /* the curve of the settings to the platform (at the start) */
const char *eqs_name(void);             /* of the curve in use, for the Settings list */
void eqs_show(void);
int eqs_visible(void);

#endif
