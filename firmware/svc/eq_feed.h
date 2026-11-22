/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Core A's side of the equaliser: the curve chosen is kept here, made into a chain of filters
 * for the rate of each track (eq_design) and handed to core B through two fields of the
 * control block (hifi_proto.h: eq_seq, eq). */
#ifndef EQ_FEED_H
#define EQ_FEED_H

#include "eq.h"

enum { EQF_OFF, EQF_ON, EQF_TOO_FAST };

/* Filters core B can afford at a rate (plan 6.5: five up to 48 kHz, fewer above, none over
 * 96 kHz). A curve that needs more is not played in part: the track goes untouched. */
uint32_t eqf_budget(uint32_t rate);

/* Where the chain goes (the control block's fields). Before anything else. */
void eqf_target(volatile uint32_t *seq, volatile struct eq_coefs *k);
/* The user's choice (0: none). A track that plays gets it at once. */
void eqf_curve(const struct eq_curve *c);
/* A track's rate is known and core B waits for the order to play: the control block was
 * cleared for this track, the chain is written again. 0: no track any more. */
void eqf_track(uint32_t rate);
/* For the track that plays: EQF_OFF nothing asked, EQF_ON, EQF_TOO_FAST: asked, but the curve
 * costs more than core B has at this rate */
int eqf_state(void);

#endif
