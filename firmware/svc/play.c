/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "play.h"
#include "audio.h"
#include "fat.h"
#include "hifi.h"
#include "library.h"
#include "player.h"
#include "svcport.h"
#include "volume.h"

/* q: the queue as it was given; ord: the order played (positions in q), which shuffling changes;
 * q_pos: the place in ord of what plays */
static uint32_t q[PLAY_QUEUE_MAX], q_n, q_pos;
static uint16_t ord[PLAY_QUEUE_MAX];
static int state, draining, fresh, last_error, level = 0xff, mode;
static uint32_t cur_track;
static int parked;                      /* put back by play_restore(): paused, not opened yet */
static uint32_t park_ms, park_len;
static uint32_t rnd;
/* After a seek, until the audio heard is there (1.5 s at most), the time shown is where it
 * will start: the player counts from 0 for a moment */
static uint32_t pend_ms, pend_t;
static int pend;

static uint32_t rand32(void)
{
    if (!rnd)
        rnd = ticks() | 1;
    rnd ^= rnd << 13;
    rnd ^= rnd >> 17;
    rnd ^= rnd << 5;
    return rnd;
}

/* The order: as given, or shuffled with the track at q[first] played first */
static void order(int shuffled, uint32_t first)
{
    for (uint32_t i = 0; i < q_n; i++)
        ord[i] = (uint16_t)i;
    if (!shuffled || q_n < 2)
        return;
    ord[0] = (uint16_t)first;
    ord[first] = 0;
    for (uint32_t i = q_n - 1; i > 1; i--) {
        uint32_t j = 1 + rand32() % i;
        uint16_t t = ord[i];
        ord[i] = ord[j];
        ord[j] = t;
    }
}

static int open_at(uint32_t pos)
{
    struct lib_track t;
    parked = 0;
    for (; pos < q_n; pos++) {                  /* the first one that opens */
        uint32_t id = q[ord[pos]];
        if (lib_track(id, &t))
            continue;
        struct fat_file f = { .vol = (uint8_t)t.vol, .contig = (uint8_t)t.contig, .cluster = t.cluster, .size = t.size };
        int was_on = audio.on;
        int r = player_open(&f, t.codec, PLAY_CHAIN);
        if (!r) {
            q_pos = pos;
            cur_track = id;
            if (!was_on || audio.vol == 0xff)
                fresh = 1;
            return 0;
        }
        last_error = r;
        log_printf("play: track %u would not open (%d)", id, r);
    }
    return -1;
}

static void all_off(void)
{
    if (player_is_open())
        player_close(1);
    audio_stop();
    hifi_sleep();
    state = PLAY_STOPPED;
    draining = 0;
}

int play_start(const uint32_t *tracks, uint32_t n, uint32_t at)
{
    if (!n || at >= n)
        return -1;
    if (state != PLAY_STOPPED && !parked) {     /* whatever plays is dropped */
        player_drop_tail();
        if (player_is_open())
            player_close(0);
        audio_pause(0);
        audio_flush();
    }
    uint32_t first = 0;
    if (n > PLAY_QUEUE_MAX) {                   /* a long list: a full window around the track, */
        first = at > PLAY_QUEUE_MAX / 8 ? at - PLAY_QUEUE_MAX / 8 : 0;     /* a little before it */
        if (first + PLAY_QUEUE_MAX > n)
            first = n - PLAY_QUEUE_MAX;
    }
    q_n = n - first < PLAY_QUEUE_MAX ? n - first : PLAY_QUEUE_MAX;
    for (uint32_t i = 0; i < q_n; i++)
        q[i] = tracks[first + i];
    draining = 0;
    last_error = 0;
    at -= first;
    order(mode == PLAY_SHUFFLE, at);
    if (mode == PLAY_SHUFFLE)
        at = 0;
    if (open_at(at)) {
        all_off();
        return -2;
    }
    state = PLAY_PLAYING;
    return 0;
}

void play_service(void)
{
    if (state == PLAY_STOPPED || parked)
        return;
    audio_power_service();
    /* (in a pause too: the player's stall watch must see the pause, or it takes the silence for
     * a stuck core B when the music starts again) */
    if (fresh && audio.on && audio.vol == 0xff && audio_fill() > 16384) {
        fresh = 0;
        audio_volume((uint8_t)level, 1);        /* fade in once a little audio is queued */
    }
    if (draining) {                             /* the end of the queue, heard to its last frame */
        if (player_drain_service())
            all_off();
        return;
    }
    int r = player_service();
    if (r == 0)
        return;
    if (r < 0)
        last_error = r;
    player_close(0);
    if (mode == PLAY_REPEAT_ONE && r > 0 && !open_at(q_pos))
        return;
    if (q_pos + 1 < q_n && !open_at(q_pos + 1))
        return;                                 /* the next one, without a gap when it can */
    if (mode == PLAY_REPEAT && r > 0 && !open_at(0))
        return;                                 /* (r > 0: not round and round a queue of errors) */
    draining = 1;
}

static void jump(uint32_t pos, uint32_t ms);

void play_toggle(void)
{
    if (parked) {
        jump(q_pos, park_ms);
        return;
    }
    if (state == PLAY_PLAYING) {
        audio_pause(1);
        state = PLAY_PAUSED;
    } else if (state == PLAY_PAUSED) {
        audio_pause(0);
        state = PLAY_PLAYING;
    }
}

static void jump(uint32_t pos, uint32_t ms)
{
    if (state == PLAY_STOPPED || pos >= q_n)
        return;
    if (!parked) {
        player_drop_tail();
        if (player_is_open())
            player_close(0);
        audio_pause(0);
        audio_flush();
    }
    draining = 0;
    pend = ms > 1;
    pend_ms = ms;
    pend_t = ticks();
    if (ms)
        player_seek_hint(ms);
    if (open_at(pos))
        all_off();
    else
        state = PLAY_PLAYING;
}

/* Next and previous by hand go round the queue (after the last song, the first; before the
 * first, the last), whatever the order; at its natural end the queue stops unless it repeats */
void play_next(void)
{
    jump(q_pos + 1 < q_n ? q_pos + 1 : 0, 0);
}

uint32_t play_next_track(void)
{
    if (state == PLAY_STOPPED)
        return 0xffffffffu;
    if (mode == PLAY_REPEAT_ONE)
        return cur_track;
    if (q_pos + 1 < q_n)
        return q[ord[q_pos + 1]];
    return mode == PLAY_REPEAT ? q[ord[0]] : 0xffffffffu;
}

void play_seek(int32_t delta_ms)
{
    struct play_info i;
    if (state == PLAY_STOPPED)
        return;
    play_get(&i);
    if (!i.length_ms)
        return;
    int32_t to = (int32_t)i.time_ms + delta_ms;
    if (to < 0)
        to = 0;
    if ((uint32_t)to + 2000 > i.length_ms)      /* not into the last two seconds */
        to = i.length_ms > 2000 ? (int32_t)(i.length_ms - 2000) : 0;
    if (parked) {
        park_ms = (uint32_t)to;
        return;
    }
    jump(q_pos, (uint32_t)to ? (uint32_t)to : 1);
}

void play_mode(int m)
{
    if (m < 0 || m >= PLAY_MODES || m == mode)
        return;
    int was = mode == PLAY_SHUFFLE;
    mode = m;
    if (state == PLAY_STOPPED || was == (m == PLAY_SHUFFLE))
        return;
    uint32_t cur = ord[q_pos];                  /* the order changes around what plays */
    order(!was, cur);
    q_pos = was ? cur : 0;
}

int play_snapshot(struct play_snap *s)
{
    struct play_info i;
    if (state == PLAY_STOPPED)
        return -1;
    play_get(&i);
    s->n = q_n;
    s->pos = q_pos;
    s->time_ms = i.time_ms;
    s->length_ms = i.length_ms;
    s->mode = (uint8_t)mode;
    s->pad[0] = s->pad[1] = s->pad[2] = 0;
    for (uint32_t k = 0; k < PLAY_QUEUE_MAX; k++) {
        s->q[k] = k < q_n ? q[k] : 0;
        s->ord[k] = k < q_n ? ord[k] : 0;
    }
    return 0;
}

int play_restore(const struct play_snap *s)
{
    static uint8_t seen[PLAY_QUEUE_MAX / 8];
    if (state != PLAY_STOPPED || !s->n || s->n > PLAY_QUEUE_MAX || s->pos >= s->n || s->mode >= PLAY_MODES)
        return -1;
    for (uint32_t k = 0; k < sizeof seen; k++)
        seen[k] = 0;
    for (uint32_t k = 0; k < s->n; k++) {       /* the order must name every place once */
        uint32_t o = s->ord[k];
        if (o >= s->n || (seen[o / 8] >> (o % 8) & 1))
            return -1;
        seen[o / 8] |= (uint8_t)(1 << (o % 8));
    }
    q_n = s->n;
    for (uint32_t k = 0; k < q_n; k++) {
        q[k] = s->q[k];
        ord[k] = s->ord[k];
    }
    q_pos = s->pos;
    if ((s->mode == PLAY_SHUFFLE) != (mode == PLAY_SHUFFLE)) {  /* the settings say otherwise since */
        uint32_t cur = ord[q_pos];
        order(mode == PLAY_SHUFFLE, cur);
        q_pos = mode == PLAY_SHUFFLE ? 0 : cur;
    }
    cur_track = q[ord[q_pos]];
    park_ms = s->time_ms;
    park_len = s->length_ms;
    parked = 1;
    draining = 0;
    last_error = 0;
    state = PLAY_PAUSED;
    return 0;
}

void play_prev(void)
{
    /* the start of this track when it has played a little, else the one before */
    jump(player_heard.time_ms > 3000 ? q_pos : q_pos ? q_pos - 1 : q_n - 1, 0);
}

void play_stop(void)
{
    if (state == PLAY_STOPPED)
        return;
    if (parked) {
        parked = 0;
        state = PLAY_STOPPED;
        return;
    }
    player_drop_tail();
    audio_pause(0);
    all_off();
}

/* With a Bluetooth device connected the DAC is a little louder, as in the stock firmware
 * (SetVolume, 0x03062568: 7.5 dB above a volume of 70, 5 dB above 40, 2.5 dB above 20): the
 * module takes its sound from the DAC's output */
static int vol_percent = -1, bt_linked;

void play_bluetooth(int connected)
{
    bt_linked = connected;
    if (vol_percent >= 0)
        play_volume(vol_percent);
}

void play_volume(int percent)
{
    vol_percent = percent;
    level = volume_att(percent);
    if (bt_linked && level != 0xff) {
        level -= percent > 70 ? 15 : percent > 40 ? 10 : percent > 20 ? 5 : 0;
        if (level < 0)
            level = 0;
    }
    if (audio.on && !fresh)
        audio_volume((uint8_t)level, 0);
}

void play_get(struct play_info *o)
{
    o->state = state;
    o->track = cur_track;
    o->pos = q_pos;
    o->count = q_n;
    if (pend && (player_heard.time_ms >= pend_ms || ticks() - pend_t > 1500000u))
        pend = 0;
    o->time_ms = parked ? park_ms : pend ? pend_ms : player_heard.time_ms;
    o->length_ms = parked ? park_len : player_heard.length_ms;
    o->rate = parked ? 0 : player_heard.rate;
    o->bps = parked ? 0 : player_heard.bps;
    o->last_error = last_error;
}
