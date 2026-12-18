/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "plays.h"
#include "library.h"
#include "stats.h"
#include "svcport.h"
#include "wfile.h"

#define PATH    "0:/AP30/PLAYS.BIN"
#define PER     32                      /* entries in a sector */
#define SECTORS (PLAYS_SLOTS / PER)
#define NONE    0xffffffffu

/* key: volume << 31 | first cluster; 0 0: free. meta: the song's length in seconds << 16 (0: not
 * known yet: files from before 2026-11-29 and songs not played since) | the listens */
struct ent { uint32_t key, size, secs, meta; };
#define LISTENS(e) ((e)->meta & 0xffffu)
#define LENGTH(e)  ((e)->meta >> 16)

static struct ent sec[PER] __attribute__((section(".screenram")));
static uint32_t cur = NONE, cur_len, last_ms, pend_ms, listen_ms;
static int counted, was_playing;

static uint32_t home(uint32_t key, uint32_t size)
{
    uint32_t h = (key ^ size * 0x9e3779b1u) * 0x85ebca6bu;
    return (h >> 16) % SECTORS;
}

/* How many times a song was played, in tenths: the seconds over its length; a song whose length
 * is not known yet counts its listens (30 s heard) */
static uint32_t tenths(const struct ent *e)
{
    uint32_t len = LENGTH(e);
    if (len)
        return (uint32_t)(((uint64_t)e->secs * 10 + len / 2) / len);
    return LISTENS(e) * 10;
}

/* ---- the most played, kept in RAM (read from the file once, at the start; then kept up to
 * date by every write): showing them reads nothing from the card while music plays ---- */
static struct { uint32_t track, tenths, secs; } top[PLAYS_TOP] __attribute__((section(".screenram")));
static uint32_t top_n;
static int top_ready;

static void top_put(uint32_t track, uint32_t t10, uint32_t secs)
{
    uint32_t k = 0;
    while (k < top_n && top[k].track != track)
        k++;
    if (k < top_n) {                            /* in it: taken out, put back in its new place */
        for (; k + 1 < top_n; k++)
            top[k] = top[k + 1];
        top_n--;
    }
    if (!t10 || (top_n == PLAYS_TOP && (t10 < top[top_n - 1].tenths ||
                                        (t10 == top[top_n - 1].tenths && secs <= top[top_n - 1].secs))))
        return;
    k = top_n < PLAYS_TOP ? top_n++ : top_n - 1;
    for (; k && (top[k - 1].tenths < t10 || (top[k - 1].tenths == t10 && top[k - 1].secs < secs)); k--)
        top[k] = top[k - 1];
    top[k].track = track;
    top[k].tenths = t10;
    top[k].secs = secs;
}

/* While music plays nothing is written (a write holds the loop that feeds core B for 0.2 to
 * 0.6 s, and at 192 kHz the rings last 0.2 s): the songs that ended while playing wait here, and
 * go to the file once the music is paused or stopped. A full queue drops the oldest's time. */
#define QUEUE 48
static struct { uint32_t track, secs, listen, len; } queue[QUEUE] __attribute__((section(".screenram")));
static uint32_t queued;
void (*plays_yield)(void);

/* Adds secs and listen to a song's entry, and its length when known (len, seconds): 0, or < 0 */
static int add_to(uint32_t track, uint32_t add, uint32_t listen, uint32_t len)
{
    struct lib_track t;
    int r = -1;
    if (lib_track(track, &t) || wf_open(PATH, 1))
        return -1;
    uint32_t key = t.vol << 31 | t.cluster, s = home(key, t.size);
    for (uint32_t k = 0; k < SECTORS; k++, s = (s + 1) % SECTORS) {
        if (wf_read(s * sizeof sec, sec, sizeof sec) < 0)
            break;
        for (uint32_t i = 0; i < PER; i++) {
            struct ent *e = &sec[i];
            if ((e->key || e->size) && (e->key != key || e->size != t.size))
                continue;
            uint32_t l = LISTENS(e) + listen;
            e->key = key;
            e->size = t.size;
            e->secs += add;
            e->meta = (len ? len : LENGTH(e)) << 16 | (l > 0xffffu ? 0xffffu : l);
            r = wf_write(s * sizeof sec + i * sizeof *e, e, sizeof *e);
            if (!r && top_ready)
                top_put(track, tenths(e), e->secs);
            k = SECTORS;
            break;
        }
    }
    int c = wf_close();
    return r || c ? -1 : 0;
}

/* The current song's count taken out (to the file, or to the queue) */
static uint32_t take(uint32_t *add)
{
    uint32_t listen = !counted && listen_ms >= 30000;
    *add = pend_ms / 1000;
    pend_ms -= *add * 1000;
    if (listen)
        stats_count(SN_LISTENS);
    counted |= listen;
    return listen;
}

int plays_flush(void)
{
    int r = 0;
    for (uint32_t i = 0; i < queued; i++)
        if (add_to(queue[i].track, queue[i].secs, queue[i].listen, queue[i].len))
            r = -1;                             /* (not tried again: a read-only volume) */
    queued = 0;
    uint32_t add, listen = !counted && listen_ms >= 30000;
    if (cur == NONE || (pend_ms < 1000 && !listen))
        return r;
    listen = take(&add);
    if (add_to(cur, add, listen, cur_len))
        r = -1;
    return r;
}

/* The song that was playing goes to the queue (music goes on: no write) */
static void defer(void)
{
    uint32_t add, listen = !counted && listen_ms >= 30000;
    if (cur == NONE || (pend_ms < 1000 && !listen))
        return;
    listen = take(&add);
    if (queued == QUEUE) {
        for (uint32_t i = 1; i < QUEUE; i++)
            queue[i - 1] = queue[i];
        queued--;
    }
    queue[queued].track = cur;
    queue[queued].secs = add;
    queue[queued].listen = listen;
    queue[queued].len = cur_len;
    queued++;
}

void plays_tick(uint32_t track, int playing, uint32_t now, uint32_t length_ms)
{
    uint32_t d = now - last_ms;
    last_ms = now;
    if (track != cur) {
        if (playing)
            defer();
        else
            plays_flush();
        cur = track;
        cur_len = 0;
        pend_ms = listen_ms = 0;
        counted = 0;
        d = 0;
    }
    if (length_ms) {                            /* whole seconds, 1 at least, 18 h at most */
        uint32_t l = (length_ms + 500) / 1000;
        cur_len = l < 1 ? 1 : l > 0xffffu ? 0xffffu : l;
    }
    if (playing && d < 5000) {                  /* (a longer gap: something stalled, not counted) */
        pend_ms += d;
        listen_ms += d;
    }
    if (!playing && (queued || (was_playing && pend_ms >= 1000)))
        plays_flush();
    was_playing = playing;
}

void plays_load(void)
{
    uint32_t t0 = ticks(), entries = 0;
    top_n = 0;
    top_ready = 1;
    if (wf_open(PATH, 0))
        return;                                 /* none yet: an empty list */
    for (uint32_t s = 0; s < SECTORS; s++) {
        if (plays_yield)
            plays_yield();                      /* (music playing: fed between sectors) */
        if (wf_read(s * sizeof sec, sec, sizeof sec) <= 0)
            break;
        for (uint32_t i = 0; i < PER; i++) {
            struct ent *e = &sec[i];
            struct lib_track t;
            uint32_t id, t10 = tenths(e);
            entries += e->key || e->size;
            if (!t10 || (top_n == PLAYS_TOP && t10 < top[top_n - 1].tenths))
                continue;
            if (lib_find(e->key >> 31, e->key & 0x7fffffffu, &id) || lib_track(id, &t) || t.size != e->size)
                continue;                       /* a file the library does not know now */
            top_put(id, t10, e->secs);
        }
    }
    wf_close();
    log_printf("plays: %u songs in the file, the %u most played in %u ms", entries, top_n, (ticks() - t0) / 1000);
}

uint32_t plays_top(uint32_t *track, uint32_t *tenths_, uint32_t max)
{
    if (!was_playing)                           /* (playing: the counts wait for a pause) */
        plays_flush();
    if (!top_ready)
        plays_load();
    uint32_t n = top_n < max ? top_n : max;
    for (uint32_t i = 0; i < n; i++) {
        track[i] = top[i].track;
        tenths_[i] = top[i].tenths;
    }
    return n;
}
