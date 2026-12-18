/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* How long each song has been listened to, in /AP30/PLAYS.BIN by the file it is (volume, first
 * cluster, size, as the favourites), so that it outlives a rebuild of the library. The file is
 * a table of PLAYS_SLOTS entries spread by a hash of that key, 32 to a sector: one sector is
 * read and written when the time of a song is added, and only a list of the most played reads
 * it all. Seconds are counted while the song plays (not paused); a "listen" is counted once a
 * song has played 30 s since it started. The song's length is kept beside them: the number of
 * plays is the seconds over the length. */
#ifndef PLAYS_H
#define PLAYS_H

#include <stdint.h>

#define PLAYS_SLOTS 8192        /* 256 sectors: 128 KiB on the internal volume */
#define PLAYS_TOP   100         /* the longest list of the most played */

/* What plays now, every half second or so: track (0xffffffff: nothing), playing (0: paused),
 * the time in milliseconds, the song's length in milliseconds (0: not known). Nothing is written
 * while music plays (it would starve the audio): the time counted goes to the file when the music
 * is paused or stopped, or by plays_flush() */
void plays_tick(uint32_t track, int playing, uint32_t now_ms, uint32_t length_ms);
int plays_flush(void);                  /* the time counted so far written now: 0, or < 0 */
extern void (*plays_yield)(void);       /* called between the sectors plays_load() reads */
/* The most played are kept in RAM: read from the file here (at the start, before music plays;
 * again after the library changed), then kept up to date by every write */
void plays_load(void);
/* The most played songs the library knows, most played first: their tracks and how many times
 * each was played, in tenths (the seconds heard over the song's length); how many. Reads
 * nothing from the card once plays_load() ran (only writes what waited, when nothing plays) */
uint32_t plays_top(uint32_t *track, uint32_t *tenths, uint32_t max);

#endif
