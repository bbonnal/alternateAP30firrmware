/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's place in core B's output (hifi/eqo.c) reduced to a few numbers, the same
 * code on the PC (ap30-eqtest --hash) and on the Cortex-M3 (tests/qemu/run_eq.sh): both frame
 * sizes, by words and by blocks, a chain replaced on the way. After eqhash.h. */
#ifndef EQOHASH_H
#define EQOHASH_H

static uint32_t eqoh_hash, eqoh_words, eqoh_seq;
static struct eq_coefs eqoh_k;

static uint32_t eqo_raw_space(void) { return 4096; }
static void eqo_raw_word(uint32_t w)
{
    eqoh_hash = eqh_fnv(eqoh_hash, &w, 4);
    eqoh_words++;
}
static void eqo_raw_write(const uint32_t *w, uint32_t words)
{
    while (words--)
        eqo_raw_word(*w++);
}
static void eqo_wait(void) {}
static uint32_t eqo_ctl_seq(void) { return eqoh_seq; }
static void eqo_ctl_copy(struct eq_coefs *k) { *k = eqoh_k; }

#include "../../hifi/eqo.c"

static void eqo_hash_lines(void (*line)(const char *fmt, ...))
{
    static uint32_t w[64];
    for (uint32_t fb = 4; fb <= 8; fb += 4)
        for (unsigned p = 0; p < 3; p++) {      /* nothing, one preset, one replaced by another */
            uint32_t seed = 777 + p + fb;
            eqoh_seq = 0;
            eqoh_hash = 2166136261u;
            eqoh_words = 0;
            eqo.on = 0;
            eqo.seq = eqo.rnd = 0;
            eqo_start(fb);
            for (unsigned block = 0; block < 600; block++) {
                if ((p && block == 0) || (p == 2 && block == 300)) {
                    eq_design(&eq_presets[block ? 5 : 2].curve, 44100, EQ_MAX_BANDS, &eqoh_k);
                    eqoh_seq += 2;
                }
                fin_space();
                uint32_t n = 8 * (1 + block % 8);       /* words: whole frames of either size */
                for (uint32_t i = 0; i < n; i++) {
                    seed = seed * 1664525u + 1013904223u;
                    w[i] = fb == 4 ? seed : seed & 0xffffff00u;
                }
                if (block & 1)
                    fin_write(w, n);
                else
                    for (uint32_t i = 0; i < n; i++)
                        fin_word(w[i]);
            }
            fin_flush();
            line("eq out %u-byte frames, case %u: %u words, %08x", (unsigned)fb, p, (unsigned)eqoh_words,
                 (unsigned)eqoh_hash);
        }
}

#endif
