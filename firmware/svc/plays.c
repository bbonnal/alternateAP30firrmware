/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "plays.h"
#include "library.h"
#include "stats.h"
#include "wfile.h"

#define PATH    "0:/AP30/PLAYS.BIN"
#define PER     32                      /* entries in a sector */
#define SECTORS (PLAYS_SLOTS / PER)
#define NONE    0xffffffffu

struct ent { uint32_t key, size, secs, listens; };     /* key: volume << 31 | first cluster; 0 0: free */

static struct ent sec[PER] __attribute__((section(".screenram")));
static uint32_t cur = NONE, last_ms, pend_ms, listen_ms;
static int counted, was_playing;

static uint32_t home(uint32_t key, uint32_t size)
{
    uint32_t h = (key ^ size * 0x9e3779b1u) * 0x85ebca6bu;
    return (h >> 16) % SECTORS;
}

int plays_flush(void)
{
    struct lib_track t;
    uint32_t add = pend_ms / 1000, listen = !counted && listen_ms >= 30000;
    int r = -1;
    if (cur == NONE || (!add && !listen))
        return 0;
    if (lib_track(cur, &t) || wf_open(PATH, 1))
        goto lost;
    uint32_t key = t.vol << 31 | t.cluster, s = home(key, t.size);
    for (uint32_t k = 0; k < SECTORS; k++, s = (s + 1) % SECTORS) {
        if (wf_read(s * sizeof sec, sec, sizeof sec) < 0)
            break;
        for (uint32_t i = 0; i < PER; i++) {
            struct ent *e = &sec[i];
            if ((e->key || e->size) && (e->key != key || e->size != t.size))
                continue;
            e->key = key;
            e->size = t.size;
            e->secs += add;
            e->listens += listen;
            r = wf_write(s * sizeof sec + i * sizeof *e, e, sizeof *e);
            k = SECTORS;
            break;
        }
    }
    int c = wf_close();
    if (r || c)
        goto lost;
    pend_ms -= add * 1000;
    if (listen)
        stats_count(SN_LISTENS);
    counted |= listen;
    return 0;
lost:                                           /* (not tried again and again: a read-only volume) */
    pend_ms = 0;
    counted = 1;
    return -1;
}

void plays_tick(uint32_t track, int playing, uint32_t now)
{
    uint32_t d = now - last_ms;
    last_ms = now;
    if (track != cur) {
        plays_flush();
        cur = track;
        pend_ms = listen_ms = 0;
        counted = 0;
        d = 0;
    }
    if (playing && d < 5000) {                  /* (a longer gap: something stalled, not counted) */
        pend_ms += d;
        listen_ms += d;
    }
    if (pend_ms >= 60000 || (was_playing && !playing && pend_ms >= 1000) || (!counted && listen_ms >= 30000))
        plays_flush();
    was_playing = playing;
}

uint32_t plays_top(uint32_t *track, uint32_t *secs, uint32_t max)
{
    uint32_t n = 0;
    plays_flush();
    if (!max || wf_open(PATH, 0))
        return 0;
    for (uint32_t s = 0; s < SECTORS; s++) {
        if (wf_read(s * sizeof sec, sec, sizeof sec) <= 0)
            break;
        for (uint32_t i = 0; i < PER; i++) {
            struct ent *e = &sec[i];
            struct lib_track t;
            uint32_t id, k;
            if (!e->secs || (n == max && e->secs <= secs[n - 1]))
                continue;
            if (lib_find(e->key >> 31, e->key & 0x7fffffffu, &id) || lib_track(id, &t) || t.size != e->size)
                continue;                       /* a file the library does not know now */
            k = n < max ? n++ : n - 1;
            for (; k && secs[k - 1] < e->secs; k--) {
                track[k] = track[k - 1];
                secs[k] = secs[k - 1];
            }
            track[k] = id;
            secs[k] = e->secs;
        }
    }
    wf_close();
    return n;
}
