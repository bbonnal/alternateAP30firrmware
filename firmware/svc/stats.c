/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "stats.h"
#include <stddef.h>
#include <string.h>
#include "wfile.h"

#define PATH  "0:/AP30/STATS.BIN"
#define MAGIC 0x31545453u       /* "STT1" */
#define CHARGED_MV 60u          /* a curve's first look this much above its last point: charged since */

struct stats stats __attribute__((section(".screenram")));
static int usable;                      /* loaded, or no file yet: it may be written */
static uint32_t last_ms, rem[ST_TIMES + 2], acc_mv, acc_n, batt_ms;
static int ticked, look = 1;            /* look: the next points may show a charge (a start, the cable) */

static uint32_t sum(void)
{
    const uint8_t *p = (const uint8_t *)&stats;
    uint32_t a = 1, b = 0;
    for (uint32_t i = 0; i < offsetof(struct stats, sum); i++) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

int stats_load(void)
{
    int r = wf_open(PATH, 0);
    if (!r) {
        r = wf_read(0, &stats, sizeof stats) == (int)sizeof stats ? 0 : -1;
        wf_close();
    }
    if (!r && stats.magic == MAGIC && stats.sum == sum() && stats.log_n <= ST_LOG && stats.log_step) {
        usable = 1;
        return 0;
    }
    memset(&stats, 0, sizeof stats);
    stats.magic = MAGIC;
    stats.log_step = ST_STEP;
    usable = r == -104 || r == -105 || !r;      /* none yet, or a damaged one: from 0 */
    return usable ? 0 : r;
}

int stats_save(void)
{
    if (!usable)
        return -1;
    stats.sum = sum();
    int r = wf_open(PATH, 1);
    if (!r) {
        r = wf_write(0, &stats, sizeof stats);
        int c = wf_close();
        r = r ? r : c;
    }
    return r;
}

void stats_count(int what)
{
    stats.n[what]++;
}

static void add(uint32_t *secs, int i, uint32_t ms)
{
    rem[i] += ms;
    *secs += rem[i] / 1000;
    rem[i] %= 1000;
}

static void new_charge(void)
{
    if (stats.log_n) {
        stats.prev_on = stats.cyc_on;
        stats.prev_play = stats.cyc_play;
        stats.prev_first_mv = stats.log[0];
        stats.prev_last_mv = stats.log[stats.log_n - 1];
        stats.n[SN_CHARGES]++;
    }
    stats.cyc_on = stats.cyc_play = 0;
    stats.log_n = stats.cyc_max_mv = 0;
    stats.log_step = ST_STEP;
    rem[ST_TIMES] = rem[ST_TIMES + 1] = 0;
}

static void point(uint16_t mv)
{
    if (stats.log_n == ST_LOG) {                /* full: half as many points, twice as far apart */
        for (int i = 0; i < ST_LOG / 2; i++)
            stats.log[i] = (uint16_t)((stats.log[2 * i] + stats.log[2 * i + 1]) / 2);
        stats.log_n = ST_LOG / 2;
        stats.log_step *= 2;
    }
    stats.log[stats.log_n++] = mv;
    if (mv > stats.cyc_max_mv)
        stats.cyc_max_mv = mv;
}

void stats_tick(uint32_t flags, unsigned mv, uint32_t now)
{
    uint32_t d = now - last_ms;
    last_ms = now;
    if (!ticked || d > 5000) {                  /* (the first, or after a stall: from now on) */
        ticked = 1;
        return;
    }
    for (int i = 0; i < ST_TIMES; i++)
        if (flags >> i & 1)
            add(&stats.t[i], i, d);
    if (flags & 1u << ST_CABLE) {               /* no curve on the cable; a charge is looked for after it */
        acc_mv = acc_n = batt_ms = 0;
        look = 1;
        return;
    }
    add(&stats.cyc_on, ST_TIMES, d);
    if (flags & 1u << ST_PLAY)
        add(&stats.cyc_play, ST_TIMES + 1, d);
    acc_mv += mv;
    acc_n++;
    batt_ms += d;
    if (look && acc_n >= 20) {                  /* 10 s on the battery: charged since its last point? */
        look = 0;
        if (!stats.log_n || acc_mv / acc_n >= stats.log[stats.log_n - 1] + CHARGED_MV)
            new_charge();
    }
    if (batt_ms >= stats.log_step * 1000u) {
        point((uint16_t)(acc_mv / acc_n));
        acc_mv = acc_n = 0;
        batt_ms = 0;
    }
}
