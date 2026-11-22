/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "eq_feed.h"

static struct {
    volatile uint32_t *seq;
    volatile struct eq_coefs *dst;
    struct eq_curve curve;
    uint32_t rate;                      /* of the track that plays, 0: none */
    uint32_t made_rate;                 /* the rate 'k' was made for, 0: 'k' is to be made */
    int made;                           /* eq_design's answer for 'k' */
    struct eq_coefs k;
    uint32_t gen;                       /* the last even value given */
    int state;
} f;

uint32_t eqf_budget(uint32_t rate)
{
    return rate <= 48000 ? 10 : rate <= 96000 ? 5 : 0;
}

void eqf_target(volatile uint32_t *seq, volatile struct eq_coefs *k)
{
    f.seq = seq;
    f.dst = k;
}

/* The chain for the track's rate into the control block: the counter odd while the words are
 * written, then a value core B has never seen */
static void give(void)
{
    if (f.made_rate != f.rate) {        /* the design costs core A tens of ms: once a rate */
        f.made = eq_design(&f.curve, f.rate, eqf_budget(f.rate), &f.k);
        f.made_rate = f.rate;
    }
    f.state = f.made > 0 ? EQF_ON : f.made == -2 ? EQF_TOO_FAST : EQF_OFF;
    if (!f.seq)
        return;
    const uint32_t *s = (const uint32_t *)&f.k;
    volatile uint32_t *d = (volatile uint32_t *)f.dst;
    *f.seq = f.gen + 1;
    for (unsigned i = 0; i < sizeof f.k / 4; i++)
        d[i] = s[i];
    f.gen += 2;
    *f.seq = f.gen;
}

void eqf_curve(const struct eq_curve *c)
{
    static const struct eq_curve none;
    f.curve = c ? *c : none;
    f.made_rate = 0;
    if (f.rate)
        give();
}

void eqf_track(uint32_t rate)
{
    f.rate = rate;
    if (rate)
        give();
    else
        f.state = EQF_OFF;
}

int eqf_state(void)
{
    return f.rate ? f.state : EQF_OFF;
}
