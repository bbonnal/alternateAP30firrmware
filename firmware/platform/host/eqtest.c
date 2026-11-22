/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser (svc/eq_design.c, svc/eq_run.c) measured: tones go through the fixed-point
 * filter and what comes out is compared with what each kind of band must do by its definition,
 * with the design's own figure, and with the same chain computed in floating point.
 *   ap30-eqtest [-v] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "eq.h"
#include "eqhash.h"
#include "eqohash.h"

#define PI 3.14159265358979323846
static int fails, checks, verbose;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { checks++; if (!(fabs((a) - (b)) <= (tol))) { fails++; \
    printf("FAILED line %d: %s = %.4f, wanted %.4f +/- %.4f\n", __LINE__, #a, (double)(a), (double)(b), (double)(tol)); } } while (0)

static uint32_t rnd_s = 1;
static uint32_t rnd(void)
{
    rnd_s = rnd_s * 1664525u + 1013904223u;
    return rnd_s >> 8;
}

#define BLOCK 4096
static int32_t buf[2 * BLOCK];
static int saturated;

/* The gain in dB the chain gives a tone (left channel), measured after 1.2 s; amp: of full scale */
static double measure(const struct eq_coefs *k, uint32_t rate, double hz, double amp)
{
    static struct eq_state st;
    uint32_t settle = rate + rate / 5, cycles = (uint32_t)(hz * 0.25) + 1;
    uint32_t n = (uint32_t)(cycles * (double)rate / hz + 0.5), total = settle + n;
    double w = 2.0 * PI * hz / rate, si = 0, co = 0;

    eq_reset(&st);
    for (uint32_t at = 0; at < total;) {
        uint32_t m = total - at > BLOCK ? BLOCK : total - at;
        for (uint32_t i = 0; i < m; i++) {
            buf[2 * i] = (int32_t)(amp * 2147483647.0 * sin(w * (at + i)));
            buf[2 * i + 1] = 0;
        }
        eq_run(k, &st, buf, m);
        for (uint32_t i = 0; i < m; i++) {
            if (buf[2 * i] == 2147483647 || buf[2 * i] == -2147483647 - 1)
                saturated++;
            if (buf[2 * i + 1])
                saturated += 1000000;           /* the silent channel must stay silent */
            if (at + i >= settle) {
                si += buf[2 * i] * sin(w * (at + i));
                co += buf[2 * i] * cos(w * (at + i));
            }
        }
        at += m;
    }
    return 20.0 * log10(2.0 * sqrt(si * si + co * co) / n / (amp * 2147483647.0));
}

static struct eq_curve one_band(int type, unsigned f, unsigned q, int g)
{
    struct eq_curve c = { 1, { { (uint16_t)f, (uint16_t)q, (int16_t)g, (uint8_t)type } } };
    return c;
}

static const uint32_t rates[] = { 44100, 48000, 96000, 192000 };

/* What a band is, whatever the formulas: a peak gives its gain at its frequency and nothing far
 * from it; a shelf gives its gain on its side, half of it (in dB) at its frequency, nothing on
 * the other side. */
static void by_definition(void)
{
    static const int gains[] = { 120, 60, 15, -30, -120 };
    static const unsigned freqs[] = { 31, 125, 1000, 4000, 12000 };
    struct eq_coefs k;
    for (unsigned r = 0; r < 4; r++)
        for (unsigned gi = 0; gi < 5; gi++)
            for (unsigned fi = 0; fi < 5; fi++) {
                uint32_t rate = rates[r];
                unsigned f = freqs[fi];
                double g = gains[gi] / 10.0, pre;
                if ((r == 1 || r == 2) && (gi + fi) % 2)        /* (a part of the grid is enough there) */
                    continue;
                struct eq_curve c = one_band(EQ_PEAK, f, 140, gains[gi]);
                CHECK(eq_design(&c, rate, 10, &k) == 1);
                pre = 20.0 * log10(k.pre / 1073741824.0);
                CHECK(pre <= 0.0 && (g > 0 ? pre < -g && pre > -g - 0.12 : k.pre == 1 << 30));
                if (verbose && !(pre <= 0.0 && (g > 0 ? pre < -g && pre > -g - 0.12 : k.pre == 1 << 30)))
                    printf("  rate %u, %u Hz, %.1f dB: room %.3f dB\n", rate, f, g, pre);
                NEAR(measure(&k, rate, f, 0.9) - pre, g, 0.01);
                if (f >= 125)
                    NEAR(measure(&k, rate, f / 6.0, 0.9) - pre, 0.0, fabs(g) * 0.06);
                if (f * 6.0 < rate * 0.4)
                    NEAR(measure(&k, rate, f * 6.0, 0.9) - pre, 0.0, fabs(g) * 0.06);

                if (f >= 125 && f <= 4000) {
                    c = one_band(EQ_LOW_SHELF, f, 71, gains[gi]);
                    CHECK(eq_design(&c, rate, 10, &k) == 1);
                    pre = 20.0 * log10(k.pre / 1073741824.0);
                    NEAR(measure(&k, rate, f, 0.9) - pre, g / 2, 0.01);
                    NEAR(measure(&k, rate, f / 6.0, 0.9) - pre, g, fabs(g) * 0.03);
                    NEAR(measure(&k, rate, f * 5.0, 0.9) - pre, 0.0, fabs(g) * 0.03);
                    c = one_band(EQ_HIGH_SHELF, f, 71, gains[gi]);
                    CHECK(eq_design(&c, rate, 10, &k) == 1);
                    pre = 20.0 * log10(k.pre / 1073741824.0);
                    NEAR(measure(&k, rate, f, 0.9) - pre, g / 2, 0.01);
                    NEAR(measure(&k, rate, f * 5.0, 0.9) - pre, g, fabs(g) * 0.04);
                    NEAR(measure(&k, rate, f / 6.0, 0.9) - pre, 0.0, fabs(g) * 0.03);
                }
            }
    CHECK(saturated == 0);
}

/* Every preset and a ten-band curve at every rate: the filter does what the design says it
 * does, loud and very quiet, and a full-scale tone at the worst place does not clip. */
static struct eq_curve ten(void)
{
    static const unsigned f[10] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
    static const int g[10] = { 60, 45, -20, 30, -35, 10, 55, -60, 40, 70 };
    struct eq_curve c;
    c.n = 10;
    for (int i = 0; i < 10; i++) {
        struct eq_band b = { (uint16_t)f[i], 140, (int16_t)g[i], EQ_PEAK };
        c.band[i] = b;
    }
    c.band[0].type = EQ_LOW_SHELF;
    c.band[0].q_x100 = 71;
    c.band[9].type = EQ_HIGH_SHELF;
    c.band[9].q_x100 = 71;
    return c;
}

static void as_designed(void)
{
    struct eq_coefs k;
    for (unsigned r = 0; r < 4; r++)
        for (unsigned p = 1; p <= eq_preset_count; p++) {
            uint32_t rate = rates[r];
            struct eq_curve c = p < eq_preset_count ? eq_presets[p].curve : ten();
            int n = eq_design(&c, rate, 10, &k);
            double worst = -100, worst_f = 0;
            CHECK(n == (int)c.n);
            for (double f = 20; f < 20000 && f < rate * 0.45; f *= 1.6) {
                double want = eq_response_db(&k, rate, f, 1);
                NEAR(measure(&k, rate, f, 0.5), want, 0.005);
                if (r == 0 || r == 3)
                    NEAR(measure(&k, rate, f, 0.00003), want, 0.05);    /* -90 dB: 8 steps of a 24-bit sample */
            }
            double top = -100;
            for (double f = 10; f < rate * 0.4999; f *= 1.003) {        /* a finer look than the design's */
                double d = eq_response_db(&k, rate, f, 1);
                top = d > top ? d : top;
                if (d > worst && f < rate * 0.45) {     /* (nearer the top the measure itself is not exact) */
                    worst = d;
                    worst_f = f;
                }
            }
            CHECK(top <= 0.0 && top > -0.12);
            saturated = 0;
            NEAR(measure(&k, rate, worst_f, 1.0), worst, 0.005);
            CHECK(saturated == 0);
            if (verbose)
                printf("%-16s %6u Hz: %d filters, room %.2f dB, loudest %.2f dB at %.0f Hz\n",
                       p < eq_preset_count ? eq_presets[p].name : "ten bands", rate, n,
                       20.0 * log10(k.pre / 1073741824.0), worst, worst_f);
        }
}

/* The same chain in floating point: the fixed-point one may differ by its rounding only */
static void against_floats(void)
{
    struct eq_coefs k;
    static struct eq_state st, st2;
    static int32_t in[2 * 48000], out[2 * 48000], out2[2 * 48000];
    for (unsigned r = 0; r < 4; r += 3)
        for (unsigned which = 0; which < 3; which++) {
            uint32_t rate = rates[r];
            struct eq_curve c = which == 0 ? ten() : which == 1 ? eq_presets[2].curve : one_band(EQ_LOW_SHELF, 30, 71, 120);
            double h[2][EQ_MAX_BANDS][4] = { 0 }, e2 = 0, emax = 0;
            CHECK(eq_design(&c, rate, 10, &k) > 0);
            for (unsigned i = 0; i < 2 * 48000; i++)    /* noise at a quarter of full scale, 24-bit samples */
                in[i] = ((int32_t)(rnd() & 0xffffff) - 0x800000) / 4 * 256;
            memcpy(out, in, sizeof in);
            eq_reset(&st);
            eq_run(&k, &st, out, 48000);
            for (unsigned i = 0; i < 48000; i++)
                for (int ch = 0; ch < 2; ch++) {
                    double x = floor(in[2 * i + ch] * (k.pre / 1073741824.0));
                    for (unsigned b = 0; b < k.n; b++) {
                        const struct eq_biquad *q = &k.s[b];
                        double y = ((q->b0 * x + q->b1 * h[ch][b][0] + q->b2 * h[ch][b][1]) * (1 << q->sh) -
                                    q->a1 * h[ch][b][2] - q->a2 * h[ch][b][3]) / 1073741824.0;
                        h[ch][b][1] = h[ch][b][0];
                        h[ch][b][0] = x;
                        h[ch][b][3] = h[ch][b][2];
                        h[ch][b][2] = y;
                        x = y;
                    }
                    double e = out[2 * i + ch] - x;
                    e2 += e * e;
                    if (fabs(e) > emax)
                        emax = fabs(e);
                }
            double rms_db = 20.0 * log10(sqrt(e2 / 96000) / 2147483648.0 + 1e-30);
            if (verbose)
                printf("against floats, curve %u at %u Hz: error %.1f dB of full scale (largest %.0f of 2^31)\n",
                       which, rate, rms_db, emax);
            CHECK(rms_db < -150.0);             /* a 24-bit sample's own rounding is at -149 dB */
            /* the same samples in pieces of any length: the same result */
            memcpy(out2, in, sizeof in);
            eq_reset(&st2);
            for (uint32_t at = 0; at < 48000;) {
                uint32_t m = rnd() % 700;
                m = m > 48000 - at ? 48000 - at : m;
                eq_run(&k, &st2, out2 + 2 * at, m);
                at += m;
            }
            CHECK(!memcmp(out, out2, sizeof out));
            /* silence after sound: the filters come to rest (no tone of their own) */
            memset(out, 0, sizeof out);
            for (int pass = 0; pass < 6; pass++) {
                memset(out, 0, sizeof out);
                eq_run(&k, &st, out, 48000);
            }
            int32_t rest = 0;
            for (unsigned i = 2 * 47000; i < 2 * 48000; i++)
                rest = llabs((long long)out[i]) > rest ? (int32_t)llabs((long long)out[i]) : rest;
            if (verbose)
                printf("  at rest after silence: %d of 2^31\n", rest);
            CHECK(rest <= 16);                  /* (a 24-bit sample's step is 256) */
        }
}

static void edges(void)
{
    struct eq_coefs k;
    static struct eq_state st;
    static int32_t a[2 * 1000], b[2 * 1000];
    struct eq_curve c = eq_presets[0].curve;

    for (unsigned i = 0; i < 2000; i++)
        a[i] = b[i] = (int32_t)(rnd() << 8 ^ rnd());
    /* off, a curve of 0 dB bands, a band above what the rate carries: not a bit changes */
    CHECK(eq_design(&c, 44100, 10, &k) == 0 && k.n == 0);
    eq_run(&k, &st, a, 1000);
    CHECK(!memcmp(a, b, sizeof a));
    c = ten();
    for (int i = 0; i < 10; i++)
        c.band[i].gain_tdb = 0;
    CHECK(eq_design(&c, 96000, 10, &k) == 0);
    c = one_band(EQ_PEAK, 16000, 100, 60);
    CHECK(eq_design(&c, 32000, 10, &k) == 0 && eq_design(&c, 44100, 10, &k) == 1);
    /* the budget: too many filters for the rate is refused whole, as a bypass */
    c = ten();
    CHECK(eq_design(&c, 192000, 3, &k) == -2 && k.n == 0 && k.pre == 1 << 30);
    eq_run(&k, &st, a, 1000);
    CHECK(!memcmp(a, b, sizeof a));
    CHECK(eq_design(&c, 44100, 10, &k) == 10);
    /* curves that are not curves */
    c = one_band(EQ_PEAK, 10, 100, 30);
    CHECK(eq_design(&c, 44100, 10, &k) == -1 && k.n == 0);
    c = one_band(EQ_PEAK, 1000, 5, 30);
    CHECK(eq_design(&c, 44100, 10, &k) == -1);
    c = one_band(EQ_PEAK, 1000, 100, 121);
    CHECK(eq_design(&c, 44100, 10, &k) == -1);
    c = one_band(3, 1000, 100, 30);
    CHECK(eq_design(&c, 44100, 10, &k) == -1);
    c.n = 11;
    CHECK(eq_design(&c, 44100, 10, &k) == -1);
    c = one_band(EQ_PEAK, 1000, 100, 30);
    CHECK(eq_design(&c, 0, 10, &k) == -1);
    /* a full-scale square wave into the largest bass boost: it may clip, it must not wrap round */
    c = one_band(EQ_LOW_SHELF, 200, 71, 120);
    CHECK(eq_design(&c, 44100, 10, &k) == 1);
    eq_reset(&st);
    int wrapped = 0;
    for (int pass = 0; pass < 40; pass++) {
        for (unsigned i = 0; i < 1000; i++)
            a[2 * i] = a[2 * i + 1] = (pass * 1000 + i) / 441 % 2 ? 2147483647 : -2147483647 - 1;
        eq_run(&k, &st, a, 1000);
        for (unsigned i = 1; i < 1000; i++)             /* a wrap would be a jump of nearly 2^32 inside a half wave */
            if ((pass * 1000 + i) / 441 == (pass * 1000 + i - 1) / 441 &&
                llabs((long long)a[2 * i] - a[2 * i - 2]) > 0x60000000LL)
                wrapped++;
    }
    CHECK(wrapped == 0);
    /* a boost and then a cut at the same place: nothing in all, but the room is there for what
     * passes between the two, and a full-scale tone comes out whole */
    c.n = 2;
    c.band[0] = one_band(EQ_PEAK, 1000, 100, 120).band[0];
    c.band[1] = one_band(EQ_PEAK, 1000, 100, -120).band[0];
    CHECK(eq_design(&c, 44100, 10, &k) == 2);
    double room = 20.0 * log10(k.pre / 1073741824.0);
    CHECK(room < -12.0 && room > -12.12);
    NEAR(measure(&k, 44100, 1000, 1.0), room, 0.005);
    CHECK(sizeof(struct eq_coefs) == 248);              /* (it is to live in the 4 KiB control page) */
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--hash")) {
        eq_hash_lines(say);
        eqo_hash_lines(say);
        return 0;
    }
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    edges();
    by_definition();
    as_designed();
    against_floats();
    printf("eqtest: %d checks, %s\n", checks, fails ? "SOME FAILED" : "all hold");
    return fails != 0;
}
