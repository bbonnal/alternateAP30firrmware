/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's design and filter reduced to a few numbers, the same code on the PC
 * (ap30-eqtest --hash) and on the Cortex-M3 (tests/qemu/run_eq.sh): the lines must be equal. */
#ifndef EQHASH_H
#define EQHASH_H

#include "eq.h"

static uint32_t eqh_fnv(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = p;
    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

static void eq_hash_lines(void (*line)(const char *fmt, ...))
{
    static const uint32_t rates[] = { 44100, 96000, 192000 };
    static struct eq_state st;
    static int32_t buf[2 * 500];
    struct eq_coefs k;

    for (unsigned r = 0; r < 3; r++)
        for (unsigned p = 1; p <= eq_preset_count; p++) {
            struct eq_curve c = eq_presets[p < eq_preset_count ? p : 1].curve;
            uint32_t seed = 12345 + p, hk, hs = 2166136261u;
            if (p == eq_preset_count) {                 /* and the extremes: 12 dB up at both ends */
                c.band[0].gain_tdb = 120;
                c.band[0].freq_hz = 30;
                c.band[1].gain_tdb = 120;
                c.band[1].freq_hz = 6000;
                c.band[1].type = EQ_HIGH_SHELF;
            }
            int n = eq_design(&c, rates[r], EQ_MAX_BANDS, &k);
            hk = eqh_fnv(2166136261u, &k, 8 + 24 * k.n);
            eq_reset(&st);
            for (int block = 0; block < 40; block++) {
                for (unsigned i = 0; i < 1000; i++) {   /* 24-bit noise, full scale in every fourth block */
                    seed = seed * 1664525u + 1013904223u;
                    buf[i] = (int32_t)(seed & 0xffffff00u) >> (block & 3 ? 2 : 0);
                }
                eq_run(&k, &st, buf, 500);
                hs = eqh_fnv(hs, buf, sizeof buf);
            }
            line("eq %u Hz curve %u: %d filters, room %d, coefficients %08x, samples %08x", (unsigned)rates[r], p, n,
                 (int)k.pre, (unsigned)hk, (unsigned)hs);
        }
}

#endif
