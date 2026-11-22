/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's design: bands to filter coefficients, with the formulas of Robert
 * Bristow-Johnson's "Audio EQ Cookbook" (peak, and shelves given by a Q). */
#include <math.h>
#include "eq.h"

#define PI 3.14159265358979323846
#define ONE 1073741824.0        /* 2^30 */

static int valid(const struct eq_curve *c)
{
    if (c->n > EQ_MAX_BANDS)
        return 0;
    for (unsigned i = 0; i < c->n; i++) {
        const struct eq_band *b = &c->band[i];
        if (b->freq_hz < 20 || b->freq_hz > 20000 || b->q_x100 < 10 || b->q_x100 > 1000 ||
            b->gain_tdb < -EQ_GAIN_MAX_TDB || b->gain_tdb > EQ_GAIN_MAX_TDB || b->type > EQ_HIGH_SHELF)
            return 0;
    }
    return 1;
}

static int32_t q30(double v)
{
    v = v * ONE;
    v += v < 0 ? -0.5 : 0.5;
    return v > 2147483647.0 ? 2147483647 : v < -2147483648.0 ? -2147483647 - 1 : (int32_t)v;
}

static void one(const struct eq_band *b, uint32_t rate, struct eq_biquad *o)
{
    double A = pow(10.0, b->gain_tdb / 400.0), w = 2.0 * PI * b->freq_hz / rate, cw = cos(w);
    double alpha = sin(w) / (2.0 * (b->q_x100 / 100.0));
    double b0, b1, b2, a0, a1, a2;

    if (b->type == EQ_PEAK) {
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cw;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cw;
        a2 = 1.0 - alpha / A;
    } else {
        double s = b->type == EQ_LOW_SHELF ? 1.0 : -1.0, t = 2.0 * sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - s * (A - 1.0) * cw + t);
        b1 = s * 2.0 * A * ((A - 1.0) - s * (A + 1.0) * cw);
        b2 = A * ((A + 1.0) - s * (A - 1.0) * cw - t);
        a0 = (A + 1.0) + s * (A - 1.0) * cw + t;
        a1 = -s * 2.0 * ((A - 1.0) + s * (A + 1.0) * cw);
        a2 = (A + 1.0) + s * (A - 1.0) * cw - t;
    }
    o->sh = 0;
    while (o->sh < 3 && (fabs(b0) + fabs(b1) + fabs(b2)) / a0 / (1 << o->sh) >= 1.999)
        o->sh++;
    o->b0 = q30(b0 / a0 / (1 << o->sh));
    o->b1 = q30(b1 / a0 / (1 << o->sh));
    o->b2 = q30(b2 / a0 / (1 << o->sh));
    o->a1 = q30(a1 / a0);
    o->a2 = q30(a2 / a0);
}

/* |H|^2 of one filter, from the coefficients as they will run */
static double power(const struct eq_biquad *q, double w)
{
    double c1 = cos(w), s1 = sin(w), c2 = cos(2.0 * w), s2 = sin(2.0 * w);
    double nr = q->b0 + q->b1 * c1 + q->b2 * c2, ni = q->b1 * s1 + q->b2 * s2;
    double dr = ONE + q->a1 * c1 + q->a2 * c2, di = q->a1 * s1 + q->a2 * s2;
    return (nr * nr + ni * ni) * (1 << 2 * q->sh) / (dr * dr + di * di);
}

/* The largest |H|^2 after the first filter, the first two, ... at one frequency */
static double prefix_peak(const struct eq_coefs *k, double w)
{
    double p = 1.0, peak = 1.0;
    for (unsigned i = 0; i < k->n; i++) {
        p *= power(&k->s[i], w);
        if (p > peak)
            peak = p;
    }
    return peak;
}

int eq_design(const struct eq_curve *c, uint32_t rate, uint32_t max_bands, struct eq_coefs *out)
{
    out->n = 0;
    out->pre = 1 << 30;
    if (!rate || !valid(c))
        return -1;
    for (unsigned i = 0; i < c->n; i++) {
        const struct eq_band *b = &c->band[i];
        if (!b->gain_tdb || (uint32_t)b->freq_hz * 20 >= rate * 9)
            continue;
        if (out->n >= max_bands || out->n >= EQ_MAX_BANDS) {
            out->n = 0;
            return -2;
        }
        one(b, rate, &out->s[out->n++]);
    }
    /* Room for the boosts: the largest gain a steady tone meets after any number of the
     * filters (not only after all of them: a boost followed by a cut at the same place must
     * not overflow in between). Looked for at each band's own frequency and on 40 points an
     * octave from 10 Hz to the top. */
    double peak = 1.0;
    for (unsigned i = 0; i < c->n; i++)
        if ((uint32_t)c->band[i].freq_hz * 2 < rate)
            peak = fmax(peak, prefix_peak(out, 2.0 * PI * c->band[i].freq_hz / rate));
    for (double f = 10.0; f < rate * 0.5; f *= 1.0174796921026863)
        peak = fmax(peak, prefix_peak(out, 2.0 * PI * f / rate));
    peak = fmax(peak, prefix_peak(out, PI));
    if (peak > 1.0001)                                          /* (cuts alone: the level stays) */
        out->pre = (int32_t)(ONE / (sqrt(peak) * 1.006));       /* and 0.05 dB between the points */
    return (int)out->n;
}

double eq_response_db(const struct eq_coefs *k, uint32_t rate, double hz, int with_pre)
{
    double p = 1.0, w = 2.0 * PI * hz / rate;
    for (unsigned i = 0; i < k->n; i++)
        p *= power(&k->s[i], w);
    if (with_pre)
        p *= (k->pre / ONE) * (k->pre / ONE);
    return 10.0 * log10(p);
}
