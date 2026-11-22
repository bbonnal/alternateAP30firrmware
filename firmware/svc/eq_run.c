/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's filter: integers only, no library (it is to run on core B). Each filter is a
 * direct form I section with a 64-bit sum. The bits lost when the sum is cut back to 32 are
 * kept for the next two samples (2 e1 - e2 added to the sum): the cut then adds no error at
 * the low frequencies, where a 30 Hz filter at 192 kHz would otherwise multiply it by a
 * million, and a quiet tone gets the same gain as a loud one. */
#include "eq.h"

void eq_reset(struct eq_state *st)
{
    for (int ch = 0; ch < 2; ch++)
        for (int b = 0; b < EQ_MAX_BANDS; b++)
            st->h[ch][b].x1 = st->h[ch][b].x2 = st->h[ch][b].y1 = st->h[ch][b].y2 = st->h[ch][b].e1 =
                st->h[ch][b].e2 = 0;
}

static inline int32_t sat32(int64_t v)
{
    return v > 2147483647LL ? 2147483647 : v < -2147483647LL - 1 ? -2147483647 - 1 : (int32_t)v;
}

void eq_run(const struct eq_coefs *k, struct eq_state *st, int32_t *pcm, uint32_t frames)
{
    if (!k->n || !frames)
        return;
    for (int ch = 0; ch < 2; ch++) {
        int32_t *p = pcm + ch, *end = p + 2 * frames;
        if (k->pre != (1 << 30))
            for (int32_t *q = p; q < end; q += 2)
                *q = (int32_t)(((int64_t)*q * k->pre) >> 30);
        /* one filter over the whole block, then the next: its state stays in registers */
        for (uint32_t b = 0; b < k->n && b < EQ_MAX_BANDS; b++) {
            const int32_t b0 = k->s[b].b0, b1 = k->s[b].b1, b2 = k->s[b].b2, a1 = k->s[b].a1, a2 = k->s[b].a2;
            const int sh = k->s[b].sh & 3, down = 30 - sh;
            int32_t x1 = st->h[ch][b].x1, x2 = st->h[ch][b].x2, y1 = st->h[ch][b].y1, y2 = st->h[ch][b].y2;
            int32_t e1 = st->h[ch][b].e1, e2 = st->h[ch][b].e2;
            for (int32_t *q = p; q < end; q += 2) {
                int32_t x = *q;
                /* the input side, below 2^62 (|b0| + |b1| + |b2| < 2^31), worth 2^sh times more
                 * than the output side: its upper part is added after the cut */
                int64_t in = (int64_t)b0 * x + (int64_t)b1 * x1 + (int64_t)b2 * x2;
                int64_t low = (int64_t)(uint32_t)(in & ((1 << down) - 1)) << sh;
                /* below 2^63: |a1| < 2, |a2| <= 1, the rest is small */
                int64_t acc = low - (int64_t)a1 * y1 - (int64_t)a2 * y2 + 2 * (int64_t)e1 - e2;
                e2 = e1;
                e1 = (int32_t)(acc & 0x3fffffff);
                int32_t y = sat32((in >> down) + (acc >> 30));
                x2 = x1;
                x1 = x;
                y2 = y1;
                y1 = y;
                *q = y;
            }
            st->h[ch][b].x1 = x1;
            st->h[ch][b].x2 = x2;
            st->h[ch][b].y1 = y1;
            st->h[ch][b].y2 = y2;
            st->h[ch][b].e1 = e1;
            st->h[ch][b].e2 = e2;
        }
    }
}
