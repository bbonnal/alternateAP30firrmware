/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Playback as the screens see it: a queue of library tracks, played one after the other
 * without a gap when the format allows, with pause, skip, seek, shuffle, repeat and volume;
 * what plays can be taken as a snapshot and put back later, paused where it was (svc/resume.c). */
#ifndef PLAY_H
#define PLAY_H

#include <stdint.h>

#define PLAY_QUEUE_MAX 512

enum { PLAY_STOPPED, PLAY_PLAYING, PLAY_PAUSED };
enum { PLAY_NORMAL, PLAY_SHUFFLE, PLAY_REPEAT, PLAY_REPEAT_ONE, PLAY_MODES };

struct play_info {
    int state;
    uint32_t track;             /* the library track heard */
    uint32_t pos, count;        /* its place in the order played, the queue's length */
    uint32_t time_ms, length_ms, rate, bps;
    int last_error;             /* of the last track that would not play, 0: none */
};

/* tracks[0..n): library track numbers; playing starts at tracks[at]. 0, or < 0 */
int play_start(const uint32_t *tracks, uint32_t n, uint32_t at);
void play_service(void);        /* call often (every few ms) */
void play_toggle(void);         /* pause / resume */
void play_next(void);
void play_prev(void);
void play_stop(void);
void play_volume(int percent);  /* 0 (mute) to 100, the stock firmware's curve */
void play_bluetooth(int connected);     /* the level is raised a little while a Bluetooth device is connected */
void play_get(struct play_info *out);
void play_seek(int32_t delta_ms);       /* forwards or backwards in the track */
uint32_t play_next_track(void);  /* the library track after this one; 0xffffffff: none */
void play_mode(int mode);       /* PLAY_NORMAL..: for what plays now and what is started later */

/* What plays, to keep across a power-off: the queue, the order, the place */
struct play_snap {
    uint32_t n, pos, time_ms, length_ms;
    uint8_t mode, pad[3];
    uint32_t q[PLAY_QUEUE_MAX];
    uint16_t ord[PLAY_QUEUE_MAX];
};
int play_snapshot(struct play_snap *s);         /* 0, or -1: nothing plays */
/* Puts it back, paused, nothing opened yet: play_toggle() starts it where it was; the mode stays
 * the one set by play_mode() (the order is made again when it differs). 0, or -1 */
int play_restore(const struct play_snap *s);

#endif
