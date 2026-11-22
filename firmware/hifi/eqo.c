/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's place in core B's output (plan 6.5): between what the decoder (or the
 * upsampler) writes and the ring the DMA plays. Included by hifi/rt.c, and by the PC test
 * (platform/host/eqotest.c) with a made-up ring. The file that includes it gives, and "eq.h":
 *     static uint32_t eqo_raw_space(void);                       the ring: room in bytes,
 *     static void eqo_raw_word(uint32_t w);                      a word into it,
 *     static void eqo_raw_write(const uint32_t *w, uint32_t words);    several
 *     static void eqo_wait(void);                                sleep until room may have come
 *     static uint32_t eqo_ctl_seq(void);                         core A's counter of the chain
 *     static void eqo_ctl_copy(struct eq_coefs *k);              a copy of core A's chain
 * and gets fin_space(), fin_word(), fin_write() to use in their place, and fin_flush() for the
 * end of the stream.
 *
 * Words are the ring's: 4-byte frames (left in the low 16 bits, right in the high) or 8-byte
 * frames (a 32-bit word a channel, the sample left-justified). Frames wait here, 32 at most,
 * and go through the chain as a block. The caller keeps the usual contract (ask for room,
 * write whole frames into it) with eqo_pending() taken off the ring's room.
 *
 * Core A's counter is odd while it writes the chain; an even value never seen before is a new
 * chain. It is looked at in eqo_poll() only, which the caller calls between whole frames.
 * With no filter at work (n = 0) the words pass untouched: eqo.on says whether to come here
 * at all. A chain replaced while music plays keeps the filters' memories (they are past
 * samples, good for any chain); one that starts from nothing starts from silence.
 *
 * 16-bit frames come back to 16 bits rounded with a triangular dither of one step each way:
 * the chain's gain puts every sample between two steps, and cutting the rest off would add a
 * distortion that follows the music. */

#define EQO_FRAMES 32

static struct {
    int on;                             /* a chain at work */
    uint32_t seq;                       /* core A's counter when the chain was copied */
    uint32_t fb;                        /* 4 or 8 */
    uint32_t n;                         /* frames waiting */
    uint32_t have, half;                /* 8-byte frames: the left word until the right comes */
    uint32_t rnd;
    struct eq_coefs k;
    struct eq_state st;
    int32_t buf[2 * EQO_FRAMES];
} eqo;

static inline uint32_t eqo_rand16(void)
{
    eqo.rnd = eqo.rnd * 1664525u + 1013904223u;
    return eqo.rnd >> 16;
}

static inline uint32_t eqo_to16(int32_t y)
{
    int64_t v = (int64_t)y + (int32_t)eqo_rand16() - (int32_t)eqo_rand16() + 0x8000;
    v >>= 16;
    return (uint32_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : (int32_t)v) & 0xffff;
}

/* Bytes taken in and not yet in the ring */
static inline uint32_t eqo_pending(void)
{
    return eqo.n * eqo.fb + (eqo.have ? 4 : 0);
}

/* What waits goes to the ring (the caller knows there is room for eqo_pending() bytes) */
static void eqo_flush(void)
{
    uint32_t n = eqo.n;
    if (!n)
        return;
    eqo.n = 0;
    eq_run(&eqo.k, &eqo.st, eqo.buf, n);
    if (eqo.fb == 4) {
        uint32_t *o = (uint32_t *)eqo.buf;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t l = eqo_to16(eqo.buf[2 * i]);
            o[i] = l | eqo_to16(eqo.buf[2 * i + 1]) << 16;
        }
        eqo_raw_write(o, n);
    } else
        eqo_raw_write((const uint32_t *)eqo.buf, 2 * n);
}

static void eqo_word(uint32_t w)
{
    int32_t *p = eqo.buf + 2 * eqo.n;
    if (eqo.fb == 4) {
        p[0] = (int32_t)(w << 16);
        p[1] = (int32_t)(w & 0xffff0000u);
    } else if (!eqo.have) {
        eqo.half = w;
        eqo.have = 1;
        return;
    } else {
        eqo.have = 0;
        p[0] = (int32_t)eqo.half;
        p[1] = (int32_t)w;
    }
    if (++eqo.n == EQO_FRAMES)
        eqo_flush();
}

static void eqo_write(const uint32_t *w, uint32_t words)
{
    while (words--)
        eqo_word(*w++);
}

/* A track begins: its frame size */
static void eqo_start(uint32_t frame_bytes)
{
    eqo.fb = frame_bytes;
    eqo.n = eqo.have = 0;
    eq_reset(&eqo.st);
}

/* Between whole frames, with room in the ring for eqo_pending() bytes: a new chain from core A
 * is taken (what waits goes out through the old one first) */
static void eqo_poll(void)
{
    uint32_t s = eqo_ctl_seq();
    if (s == eqo.seq || (s & 1) || eqo.have)
        return;
    struct eq_coefs k;
    eqo_ctl_copy(&k);
    if (eqo_ctl_seq() != s)             /* core A wrote meanwhile: at the next look */
        return;
    eqo_flush();
    if (k.n > EQ_MAX_BANDS)
        k.n = 0;
    if (!eqo.on)
        eq_reset(&eqo.st);
    eqo.k = k;
    eqo.seq = s;
    eqo.on = k.n != 0;
}

/* ---- what the runtime calls in place of the ring's own three functions ---- */

/* Room for the caller, in bytes; a new chain is looked for here, once a block */
static uint32_t fin_space(void)
{
    uint32_t s = eqo_raw_space(), p = eqo_pending();
    if (s >= p) {
        eqo_poll();
        s -= p - eqo_pending();                 /* what a new chain sent to the ring */
        p = eqo_pending();
    }
    return s > p ? s - p : 0;
}

static void fin_write(const uint32_t *w, uint32_t words)
{
    if (eqo.on)
        eqo_write(w, words);
    else
        eqo_raw_write(w, words);
}

static inline void fin_word(uint32_t w)
{
    if (eqo.on)
        eqo_word(w);
    else
        eqo_raw_word(w);
}

/* The end of the stream: the last frames out */
static void fin_flush(void)
{
    while (eqo_raw_space() < eqo_pending())
        eqo_wait();
    eqo_flush();
}
