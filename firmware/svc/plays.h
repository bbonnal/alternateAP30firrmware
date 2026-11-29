/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* How long each song has been listened to, in /AP30/PLAYS.BIN by the file it is (volume, first
 * cluster, size, as the favourites), so that it outlives a rebuild of the library. The file is
 * a table of PLAYS_SLOTS entries spread by a hash of that key, 32 to a sector: one sector is
 * read and written when the time of a song is added, and only a list of the most played reads
 * it all. Seconds are counted while the song plays (not paused); a "listen" is counted once a
 * song has played 30 s since it started. */
#ifndef PLAYS_H
#define PLAYS_H

#include <stdint.h>

#define PLAYS_SLOTS 8192        /* 256 sectors: 128 KiB on the internal volume */
#define PLAYS_TOP   100         /* the longest list of the most played */

/* What plays now, every half second or so: track (0xffffffff: nothing), playing (0: paused),
 * the time in milliseconds. The time counted is written when the song changes, when it is
 * paused, and every minute */
void plays_tick(uint32_t track, int playing, uint32_t now_ms);
int plays_flush(void);                  /* the time counted so far written now: 0, or < 0 */
/* The most played songs the library knows, longest first: their tracks and seconds (up to max);
 * how many */
uint32_t plays_top(uint32_t *track, uint32_t *secs, uint32_t max);

#endif
