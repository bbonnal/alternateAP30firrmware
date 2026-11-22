/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser (plan 6.5): a curve of up to ten bands (peaks and shelves) becomes a chain of
 * second-order filters in fixed point. The design (eq_design.c: floating point, core A and the
 * PC) and the filter (eq_run.c: integers only, meant for core B after the decoder) are apart:
 * what passes between them is struct eq_coefs, small enough for the control page.
 * With no band at work the samples are not touched at all (n = 0: bit-perfect). */
#ifndef EQ_H
#define EQ_H

#include <stdint.h>

#define EQ_MAX_BANDS 10
#define EQ_GAIN_MAX_TDB 120     /* +/- 12.0 dB */

enum { EQ_PEAK, EQ_LOW_SHELF, EQ_HIGH_SHELF };

struct eq_band {
    uint16_t freq_hz;           /* 20 to 20,000 */
    uint16_t q_x100;            /* Q * 100, 10 to 1,000 (shelves: 71 is the classic slope) */
    int16_t gain_tdb;           /* tenths of a dB */
    uint8_t type;
};

struct eq_curve {
    uint8_t n;
    struct eq_band band[EQ_MAX_BANDS];
};

/* a0 = 1. a1, a2: Q2.30. b0, b1, b2: Q2.30 of the true value divided by 2^sh (a treble boost
 * of 12 dB has b1 near -8), sh chosen so that |b0| + |b1| + |b2| stays below 2: the filter's
 * sums then fit 64 bits whatever the samples are. */
struct eq_biquad { int32_t b0, b1, b2, a1, a2, sh; };

struct eq_coefs {
    uint32_t n;                 /* filters in the chain; 0: bypass */
    int32_t pre;                /* gain before the chain, Q2.30: at most 1 (room for the boosts) */
    struct eq_biquad s[EQ_MAX_BANDS];
};

struct eq_state {
    struct { int32_t x1, x2, y1, y2, e1, e2; } h[2][EQ_MAX_BANDS];
};

/* The chain for a curve at a sample rate. Bands of 0 dB and bands at or above 0.45 of the rate
 * cost nothing. Returns the number of filters (0: nothing to do), or -1: the curve is not valid,
 * -2: more filters than max_bands (the caller's budget for this rate): out is a bypass then. */
int eq_design(const struct eq_curve *c, uint32_t rate, uint32_t max_bands, struct eq_coefs *out);
/* The chain's gain at a frequency, in dB, 'pre' included or not (the curve as drawn) */
double eq_response_db(const struct eq_coefs *k, uint32_t rate, double hz, int with_pre);

void eq_reset(struct eq_state *st);
/* 'frames' stereo frames in place: left, right, left... as 32-bit samples (24-bit sources
 * left-justified). Saturates instead of wrapping. */
void eq_run(const struct eq_coefs *k, struct eq_state *st, int32_t *pcm, uint32_t frames);

struct eq_preset {
    const char *name;
    struct eq_curve curve;
};
extern const struct eq_preset eq_presets[];
extern const unsigned eq_preset_count;

/* The user's own curve: ten bands an octave apart (31 Hz to 16 kHz), a low shelf, eight peaks,
 * a high shelf. A band left at 0 dB costs nothing. (Five bands two octaves apart until 2026-11.) */
#define EQ_CUSTOM_BANDS 10
extern const uint16_t eq_custom_hz[EQ_CUSTOM_BANDS];
void eq_custom_curve(const int8_t *gain_db, struct eq_curve *out);     /* gains in dB, -12 to 12 */

#endif
