/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's place in core B's output (hifi/eqo.c) and core A's feed (svc/eq_feed.c), on
 * the PC: a made-up ring whose room comes and goes, a made-up decoder that keeps the runtime's
 * contract (ask for room, write whole frames into it, by words or by blocks), and the two
 * fields of the control block between the feed and the layer. What comes out is compared with
 * the filter run over the whole stream at once.
 *   ap30-eqotest [seed] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "eq.h"
#include "eq_feed.h"

static int checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; printf("FAILED (line %d): ", __LINE__); \
                                                 printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the made-up ring and control block ---- */
#define MAXW (1 << 20)
static uint32_t *ring;                  /* every word that reached the ring */
static uint32_t ring_n;
static uint32_t room;                   /* bytes */
static int over;                        /* a write without room */
static uint32_t waits;

static uint32_t ctl_seq;
static struct eq_coefs ctl_k;
static int tear;                        /* the next copy is cut by a write of core A's */

static uint32_t rnd_state = 1;
static uint32_t rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

static uint32_t eqo_raw_space(void) { return room; }
static void eqo_raw_word(uint32_t w)
{
    if (room < 4 || ring_n >= MAXW) {
        over++;
        return;
    }
    room -= 4;
    ring[ring_n++] = w;
}
static void eqo_raw_write(const uint32_t *w, uint32_t words)
{
    while (words--)
        eqo_raw_word(*w++);
}
static void eqo_wait(void)
{
    waits++;
    room += 64;
}
static uint32_t eqo_ctl_seq(void) { return ctl_seq; }
static void eqo_ctl_copy(struct eq_coefs *k)
{
    *k = ctl_k;
    if (tear) {
        tear = 0;
        k->s[0].b0 ^= 0x55555555;       /* half old, half new */
        ctl_seq += 2;
    }
}

#include "../../hifi/eqo.c"

/* ---- the reference ---- */
static uint32_t ref_rnd;
static uint32_t ref_rand16(void)
{
    ref_rnd = ref_rnd * 1664525u + 1013904223u;
    return ref_rnd >> 16;
}

static uint32_t ref_to16(int32_t y)
{
    int64_t a = ref_rand16(), b = ref_rand16();
    int64_t v = (int64_t)y + a - b + 32768;
    v = v >= 0 ? v / 65536 : -((-v + 65535) / 65536);
    return (uint32_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v) & 0xffff;
}

/* 'frames' frames of ring words through chain k (0 or n = 0: untouched), state kept in st */
static void ref_run(const struct eq_coefs *k, struct eq_state *st, uint32_t fb, const uint32_t *in, uint32_t frames,
                    uint32_t *out)
{
    static int32_t pcm[2];
    for (uint32_t i = 0; i < frames; i++) {
        if (!k || !k->n) {
            memcpy(out, in, fb);
        } else if (fb == 4) {
            pcm[0] = (int32_t)(in[0] << 16);
            pcm[1] = (int32_t)(in[0] & 0xffff0000u);
            eq_run(k, st, pcm, 1);
            uint32_t l = ref_to16(pcm[0]);
            out[0] = l | ref_to16(pcm[1]) << 16;
        } else {
            pcm[0] = (int32_t)in[0];
            pcm[1] = (int32_t)in[1];
            eq_run(k, st, pcm, 1);
            out[0] = (uint32_t)pcm[0];
            out[1] = (uint32_t)pcm[1];
        }
        in += fb / 4;
        out += fb / 4;
    }
}

/* ---- the made-up decoder ---- */
static uint32_t *src;                   /* the stream, as ring words */
static uint32_t src_frames;

static void make_stream(uint32_t fb, uint32_t frames, int loud)
{
    src_frames = frames;
    double ph = 0;
    for (uint32_t i = 0; i < frames; i++) {
        /* noise and a slow sawtooth: every bit moves */
        int32_t l = (int32_t)((rnd() << 8) ^ rnd()) / (loud ? 1 : 4);
        int32_t r = (int32_t)(ph * 2e9) - 1000000000 + (int32_t)(rnd() & 0xffff);
        ph += 0.0007;
        if (ph >= 1)
            ph -= 1;
        if (fb == 4)
            src[i] = ((uint32_t)l >> 16) | ((uint32_t)r & 0xffff0000u);
        else {
            src[2 * i] = (uint32_t)l & 0xffffff00u;
            src[2 * i + 1] = (uint32_t)r & 0xffffff00u;
        }
    }
}

static void fresh(uint32_t fb)
{
    memset(&eqo, 0, sizeof eqo);        /* as core B's BSS at the start of a track */
    ring_n = room = 0;
    over = 0;
    ref_rnd = 0;
    eqo_start(fb);
}

/* Plays frames [from, to) as a decoder would. at_poll() is called after each look for room
 * with the number of frames written so far. */
static void play(uint32_t fb, uint32_t from, uint32_t to, void (*at_poll)(uint32_t done))
{
    uint32_t wpf = fb / 4, done = from;
    while (done < to) {
        room += (rnd() % 5 == 0) ? rnd() % 700 : 0;     /* the DMA read on */
        uint32_t s = fin_space();
        if (at_poll)
            at_poll(done);
        uint32_t n = s / fb;
        if (n > to - done)
            n = to - done;
        if (n > 1)
            n = 1 + rnd() % n;
        if (!n) {
            room += 4 * (1 + rnd() % 64);
            continue;
        }
        if (rnd() & 1)
            fin_write(src + done * wpf, n * wpf);
        else
            for (uint32_t i = 0; i < n * wpf; i++)
                fin_word(src[done * wpf + i]);
        done += n;
    }
}

static const struct eq_curve *preset(const char *name)
{
    for (unsigned i = 0; i < eq_preset_count; i++)
        if (!strcmp(eq_presets[i].name, name))
            return &eq_presets[i].curve;
    printf("no preset %s\n", name);
    exit(2);
}

static uint32_t differ(const uint32_t *a, const uint32_t *b, uint32_t words)
{
    for (uint32_t i = 0; i < words; i++)
        if (a[i] != b[i])
            return i + 1;
    return 0;
}

static int same_chain(const struct eq_coefs *a, const struct eq_coefs *b)
{
    return a->n == b->n && a->pre == b->pre && !memcmp(a->s, b->s, a->n * sizeof a->s[0]);
}

/* ---- a chain taken while the music plays ---- */
static uint32_t sw_at[4], sw_n, sw_seq;
static void note_switch(uint32_t done)
{
    if (eqo.seq != sw_seq && sw_n < 4) {
        sw_seq = eqo.seq;
        sw_at[sw_n++] = done;
    }
}

static const struct eq_curve no_curve;
static uint32_t give_at;                /* the frame at which core A gives the next curve */
static const struct eq_curve *give_what;
static void give_then_note(uint32_t done)
{
    /* (the look for room that has just happened did not see it: the next one will) */
    note_switch(done);
    if (give_what && done >= give_at) {
        eqf_curve(give_what);
        give_what = 0;
    }
}

int main(int argc, char **argv)
{
    rnd_state = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 0) : 1;
    ring = malloc(MAXW * 4);
    src = malloc(MAXW * 4);
    uint32_t *want = malloc(MAXW * 4);
    static struct eq_state st;
    static struct eq_coefs k1, k2;
    eqf_target(&ctl_seq, &ctl_k);

    /* 1. Nothing asked: every word as it came, at once */
    for (uint32_t fb = 4; fb <= 8; fb += 4) {
        eqf_curve(0);
        eqf_track(44100);
        fresh(fb);
        make_stream(fb, 20000, 1);
        play(fb, 0, src_frames, 0);
        CHECK(eqf_state() == EQF_OFF && !eqo.on, "%u-byte frames: off expected", fb);
        CHECK(ring_n == src_frames * fb / 4 && !differ(ring, src, ring_n) && !over && !eqo_pending(),
              "%u-byte frames, no chain: %u words of %u, first difference %u", fb, ring_n, src_frames * fb / 4,
              differ(ring, src, ring_n));
    }

    /* 2. A chain from the start: the same as the filter over the whole stream; the room kept */
    static const struct { const char *name; uint32_t rate; } runs[] = {
        { "More bass", 44100 }, { "Treble", 48000 }, { "Voice", 96000 }, { "Car", 22050 }, { "Soft", 8000 },
    };
    for (unsigned r = 0; r < sizeof runs / sizeof *runs; r++)
        for (uint32_t fb = 4; fb <= 8; fb += 4) {
            ctl_seq = 0;                        /* the control block cleared for the track */
            memset(&ctl_k, 0, sizeof ctl_k);
            eqf_curve(preset(runs[r].name));
            eqf_track(runs[r].rate);
            int n = eq_design(preset(runs[r].name), runs[r].rate, EQ_MAX_BANDS, &k1);
            CHECK(n > 0 && eqf_state() == EQF_ON && ctl_k.n == (uint32_t)n && !(ctl_seq & 1) && ctl_seq,
                  "%s at %u: the feed gave %u filters (state %d, seq %u), the design %d", runs[r].name, runs[r].rate,
                  ctl_k.n, eqf_state(), ctl_seq, n);
            fresh(fb);
            make_stream(fb, 30000 + rnd() % 1000, r & 1);
            play(fb, 0, src_frames, 0);
            uint32_t before = ring_n;
            CHECK(src_frames * fb / 4 - before == eqo_pending() / 4, "%s: %u words waiting, %u counted", runs[r].name,
                  src_frames * fb / 4 - before, eqo_pending() / 4);
            room = 0;
            waits = 0;
            fin_flush();
            CHECK(eqo_pending() == 0 && (before == src_frames * fb / 4 || waits), "the end: waited %u times", waits);
            eq_reset(&st);
            ref_run(&k1, &st, fb, src, src_frames, want);
            CHECK(eqo.on && ring_n == src_frames * fb / 4 && !differ(ring, want, ring_n) && !over,
                  "%s at %u, %u-byte frames: %u words of %u, first difference %u, %d writes without room",
                  runs[r].name, runs[r].rate, fb, ring_n, src_frames * fb / 4, differ(ring, want, ring_n), over);
            CHECK(differ(ring, src, ring_n), "%s: the chain changed nothing", runs[r].name);
        }

    /* 3. Curves given while the music plays: off, on, another, off again. Each is taken
     * between two frames, what waited went out through the old one, the filters' memories
     * are kept from one chain to the next and start from silence after a pause */
    for (uint32_t fb = 4; fb <= 8; fb += 4) {
        ctl_seq = 0;
        memset(&ctl_k, 0, sizeof ctl_k);
        eqf_curve(0);
        eqf_track(44100);
        fresh(fb);
        make_stream(fb, 40000, 0);
        fin_space();                            /* the empty chain of the track's start is taken */
        sw_n = 0;
        sw_seq = eqo.seq;
        static const char *const order[] = { "Bass", "Voice", 0, "Car" };
        for (unsigned i = 0; i < 4; i++) {
            give_what = order[i] ? preset(order[i]) : &no_curve;
            give_at = 5000 + 8000 * i;
            play(fb, 8000 * i, 8000 * (i + 1), give_then_note);
        }
        play(fb, 32000, src_frames, give_then_note);
        room += 4096;
        fin_flush();
        CHECK(sw_n == 4 && sw_at[0] >= 5000 && sw_at[0] < 7000 && sw_at[3] >= 29000 && sw_at[3] < 31000,
              "%u chains taken, at %u %u %u %u", sw_n, sw_at[0], sw_at[1], sw_at[2], sw_at[3]);
        eq_design(preset("Bass"), 44100, EQ_MAX_BANDS, &k1);
        eq_design(preset("Voice"), 44100, EQ_MAX_BANDS, &k2);
        uint32_t wpf = fb / 4;
        eq_reset(&st);
        ref_run(0, &st, fb, src, sw_at[0], want);
        ref_run(&k1, &st, fb, src + sw_at[0] * wpf, sw_at[1] - sw_at[0], want + sw_at[0] * wpf);
        ref_run(&k2, &st, fb, src + sw_at[1] * wpf, sw_at[2] - sw_at[1], want + sw_at[1] * wpf);
        ref_run(0, &st, fb, src + sw_at[2] * wpf, sw_at[3] - sw_at[2], want + sw_at[2] * wpf);
        eq_design(preset("Car"), 44100, EQ_MAX_BANDS, &k1);
        eq_reset(&st);
        ref_run(&k1, &st, fb, src + sw_at[3] * wpf, src_frames - sw_at[3], want + sw_at[3] * wpf);
        CHECK(ring_n == src_frames * wpf && !differ(ring, want, ring_n) && !over,
              "%u-byte frames, four curves in turn: %u words of %u, first difference at word %u (chains at frames %u %u "
              "%u %u)", fb, ring_n, src_frames * wpf, differ(ring, want, ring_n), sw_at[0], sw_at[1], sw_at[2], sw_at[3]);
    }

    /* 4. Core A caught in the middle of a write: an odd counter is not a chain; a copy during
     * which the counter moved is thrown away; garbage in the count is no chain */
    ctl_seq = 0;
    eqf_curve(preset("Bass"));
    eqf_track(44100);
    fresh(4);
    uint32_t good = ctl_seq;
    ctl_seq = good + 1;
    room = 1000;
    fin_space();
    CHECK(!eqo.on && eqo.seq == 0, "a chain was taken while core A wrote it");
    ctl_seq = good;
    tear = 1;
    fin_space();
    CHECK(!eqo.on && eqo.seq == 0 && !tear, "a torn copy was taken");
    fin_space();
    CHECK(eqo.on && eqo.seq == good + 2 && eqo.k.s[0].b0 == ctl_k.s[0].b0, "the chain was not taken afterwards");
    ctl_k.n = 4000;
    ctl_seq += 2;
    fin_space();
    CHECK(!eqo.on, "4,000 filters taken as a chain");

    /* 5. Half a frame in hand (the caller broke its word): the chain waits for the other half */
    eqf_curve(preset("Treble"));
    fresh(8);
    room = 1000;
    fin_space();
    CHECK(eqo.on, "no chain");
    eqf_curve(0);
    fin_word(0x12345600);
    CHECK(fin_space() == 1000 - 4 && eqo.on && eqo_pending() == 4, "the chain left with half a frame in hand");
    fin_word(0x65432100);
    CHECK(fin_space() == 1000 - 8 && !eqo.on && ring_n == 2 && !eqo_pending(), "the chain stayed (%u words out)", ring_n);

    /* 6. Back to 16 bits: rounded to the nearest step, a step each way of dither at most,
     * nothing lost or added on average, the ends held */
    {
        static const int32_t level[] = { 0, 0x4000, 0x8000, 0xc000, -0x4000, 12345678, -87654321 };
        for (unsigned i = 0; i < sizeof level / sizeof *level; i++) {
            double sum = 0;
            int32_t lo = 1 << 30, hi = -(1 << 30);
            for (int j = 0; j < 400000; j++) {
                int32_t o = (int16_t)eqo_to16(level[i]);
                sum += o;
                lo = o < lo ? o : lo;
                hi = o > hi ? o : hi;
            }
            double mean = sum / 400000, exact = level[i] / 65536.0;
            CHECK(mean > exact - 0.01 && mean < exact + 0.01 && lo >= exact - 1.5 && hi <= exact + 1.5 && hi > lo,
                  "level %d: mean %.4f for %.4f, from %d to %d", level[i], mean, exact, lo, hi);
        }
        int ok = 1;
        for (int j = 0; j < 1000; j++)
            ok &= eqo_to16(2147483647) == 0x7fff && eqo_to16(-2147483647 - 1) >= 0x8000 &&
                  eqo_to16(-2147483647 - 1) <= 0x8001;  /* (the dither can lift the lowest value a step) */
        CHECK(ok, "the ends of the scale are not held");
    }

    /* 7. The feed: what core B can afford, the design made once a rate, the block written
     * again for each track, the state for the screen */
    {
        struct eq_curve five;               /* (six of the ten bands at work) */
        static const int8_t g[EQ_CUSTOM_BANDS] = { 6, -3, 2, -4, 5, 3 };
        eq_custom_curve(g, &five);
        CHECK(eqf_budget(8000) == 10 && eqf_budget(44100) == 10 && eqf_budget(48000) == 10 && eqf_budget(88200) == 5 &&
              eqf_budget(96000) == 5 && eqf_budget(176400) == 0 && eqf_budget(192000) == 0, "the budget");
        eqf_track(0);
        eqf_curve(&five);
        CHECK(eqf_state() == EQF_OFF, "a state without a track");
        ctl_seq = 0;
        memset(&ctl_k, 0, sizeof ctl_k);
        eqf_track(48000);
        uint32_t s1 = ctl_seq;
        k1 = ctl_k;
        CHECK(eqf_state() == EQF_ON && ctl_k.n == 6 && s1 && !(s1 & 1), "six bands at 48 kHz: state %d, %u filters",
              eqf_state(), ctl_k.n);
        ctl_seq = 0;                            /* the next track: the block cleared */
        memset(&ctl_k, 0, sizeof ctl_k);
        eqf_track(48000);
        CHECK(ctl_seq > s1 && !(ctl_seq & 1) && same_chain(&k1, &ctl_k), "the same rate again: seq %u after %u",
              ctl_seq, s1);
        eqf_track(96000);
        CHECK(eqf_state() == EQF_TOO_FAST && ctl_k.n == 0 && ctl_seq > s1 + 2, "six bands at 96 kHz: state %d, %u filters",
              eqf_state(), ctl_k.n);
        eqf_curve(preset("Bass"));
        eq_design(preset("Bass"), 96000, EQ_MAX_BANDS, &k2);
        CHECK(eqf_state() == EQF_ON && ctl_k.n == 2 && same_chain(&k2, &ctl_k), "two bands at 96 kHz: state %d",
              eqf_state());
        eqf_track(192000);
        CHECK(eqf_state() == EQF_TOO_FAST && ctl_k.n == 0, "two bands at 192 kHz: state %d", eqf_state());
        eqf_curve(0);
        CHECK(eqf_state() == EQF_OFF && ctl_k.n == 0, "nothing asked at 192 kHz: state %d", eqf_state());
        eqf_track(0);
    }

    free(ring);
    free(src);
    free(want);
    printf("eqotest: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
