/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* What the player has been doing, for Settings > Diagnostics: times in seconds and counts since
 * the first start of a firmware that keeps them, and the battery since it was last charged, in
 * /AP30/STATS.BIN. The player has no clock: a time is the time the firmware itself ran, and the
 * battery's curve is drawn against that, not against the hours of the day.
 *
 * The applications that run for long (the player, the emulator) call stats_tick() every half
 * second or so with what is going on, and stats_save() now and then and before they end. */
#ifndef STATS_H
#define STATS_H

#include <stdint.h>

/* Times: the bits of stats_tick()'s flags, and their places in stats.t[] */
enum {
    ST_ON,              /* the firmware running */
    ST_PLAY,            /* music playing (not paused) */
    ST_PLAY_BT,         /* music playing to Bluetooth */
    ST_BT_ON,           /* the Bluetooth module on */
    ST_BT_LINK,         /* a Bluetooth device connected */
    ST_EMU,             /* a game running */
    ST_SCREEN,          /* the screen lit */
    ST_CABLE,           /* on the USB cable */
    ST_CHARGING,        /* the battery charging */
    ST_TIMES
};
/* Counts: their places in stats.n[] */
enum {
    SN_STARTS,          /* starts from off */
    SN_LISTENS,         /* songs played 30 s or more (svc/plays.h) */
    SN_KEYS,            /* key presses in the player */
    SN_WHEEL,           /* volume steps of the wheel */
    SN_GAMES,           /* games started */
    SN_CHARGES,         /* the battery found charged since the last time it was seen */
    SN_COUNTS
};

#define ST_LOG     240          /* points of the battery's curve */
#define ST_STEP    120          /* seconds of running on battery between two points at first */

struct stats {
    uint32_t magic;
    uint32_t t[16];             /* ST_*: seconds (the places past ST_TIMES are 0, for later) */
    uint32_t n[16];             /* SN_* */
    /* the battery since it was found charged: seconds running on it and playing on it, its
     * voltage every log_step seconds of that (an average; a full curve gives every second point
     * up and doubles the step), the highest of those */
    uint32_t cyc_on, cyc_play;
    uint16_t log_n, log_step, cyc_max_mv, reserved;
    uint16_t log[ST_LOG];
    /* the charge before: its seconds running and playing, its first and last points */
    uint32_t prev_on, prev_play;
    uint16_t prev_first_mv, prev_last_mv;
    uint32_t sum;
};

extern struct stats stats;
int stats_load(void);           /* 0 (also: no file yet, all counts 0); < 0: none kept until a restart */
int stats_save(void);           /* 0, or < 0 */
/* Every half second or so: the ST_* bits of what is going on, the battery in millivolts, the
 * time in milliseconds */
void stats_tick(uint32_t flags, unsigned mv, uint32_t now_ms);
void stats_count(int what);     /* SN_*: one more */

#endif
