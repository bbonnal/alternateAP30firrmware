/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* svc/play.c on the PC, the player and the audio output replaced by stand-ins that only keep
 * count: the order of the queue (shuffle, repeat), skips, the end of the queue, pause, seek,
 * snapshot and restore. Exits 0 when every check holds. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "hifi.h"
#include "library.h"
#include "play.h"
#include "player.h"
#include "svcport.h"

/* ---- stand-ins ---- */
struct audio_state audio;
struct player_heard player_heard;
static int is_open, service_calls, opens, fail_track = -1, end_now;
static uint32_t open_cluster, seek_hint, opened_at, now_us;

uint32_t ticks(void) { return now_us += 1000; }
void svc_log(const char *fmt, ...) { (void)fmt; }
void audio_power_service(void) {}
static int fake_fill;
int audio_fill(void) { return fake_fill; }
void audio_volume(uint8_t v, int fade) { (void)fade; audio.vol = v; }
void audio_pause(int on) { (void)on; }
void audio_flush(void) {}
void audio_stop(void) { audio.on = 0; }
void hifi_sleep(void) {}
void player_drop_tail(void) {}
int player_is_open(void) { return is_open; }
void player_close(int stopped) { (void)stopped; is_open = 0; }
int player_drain_service(void) { return 1; }
void player_seek_hint(uint32_t ms) { seek_hint = ms; }

int lib_track(uint32_t i, struct lib_track *t)
{
    if (i >= 1000)
        return -1;
    memset(t, 0, sizeof *t);
    t->cluster = 100 + i;                       /* the track's number, seen again in player_open() */
    t->size = 5000;
    t->codec = 2;
    return 0;
}

int player_open(const struct fat_file *f, uint32_t codec, int flags)
{
    (void)codec;
    (void)flags;
    if ((int)f->cluster - 100 == fail_track)
        return -51;
    open_cluster = f->cluster;
    opened_at = seek_hint;
    seek_hint = 0;
    is_open = 1;
    opens++;
    audio.on = 1;
    player_heard.time_ms = opened_at;
    player_heard.length_ms = 200000;
    player_heard.gen++;
    return 0;
}

int player_service(void)
{
    service_calls++;
    if (end_now) {
        end_now = 0;
        return 1;
    }
    return 0;
}

/* ---- the checks ---- */
static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); failed = 1; } } while (0)

static uint32_t playing(void) { return open_cluster - 100; }
static void track_ends(void) { end_now = 1; play_service(); }

int main(void)
{
    uint32_t q[600];
    struct play_info i;
    static struct play_snap snap;
    for (uint32_t k = 0; k < 600; k++)
        q[k] = k + 10;

    /* in order, to the end of the queue */
    play_mode(PLAY_NORMAL);
    CHECK(play_start(q, 4, 1) == 0 && playing() == 11);
    CHECK(play_next_track() == 12);
    track_ends();
    CHECK(playing() == 12);
    play_next();
    CHECK(playing() == 13 && play_next_track() == 0xffffffffu);
    track_ends();                               /* at its natural end the queue stops */
    play_service();
    play_get(&i);
    CHECK(i.state == PLAY_STOPPED);

    /* next and previous by hand go round: after the last the first, before the first the last */
    play_start(q, 4, 3);
    play_next();
    CHECK(playing() == 10);
    player_heard.time_ms = 0;
    play_prev();
    CHECK(playing() == 13);

    /* previous: the start of this track after 3 s, else the one before */
    play_start(q, 4, 2);
    play_prev();
    CHECK(playing() == 11);
    player_heard.time_ms = 5000;
    play_prev();
    CHECK(playing() == 11);

    /* a track that does not open is passed over */
    fail_track = 12;
    play_next();
    CHECK(playing() == 13);
    fail_track = -1;

    /* a pause: the player is still serviced (its stall watch must see the pause) */
    play_toggle();
    play_get(&i);
    CHECK(i.state == PLAY_PAUSED);
    int before = service_calls;
    play_service();
    CHECK(service_calls == before + 1);
    play_toggle();
    play_get(&i);
    CHECK(i.state == PLAY_PLAYING);

    /* seek: the same track opened again at the place; never into the last two seconds */
    player_heard.time_ms = 10000;
    play_seek(30000);
    CHECK(playing() == 13 && opened_at == 40000);
    play_get(&i);
    CHECK(i.time_ms == 40000);
    player_heard.time_ms = 199000;
    play_seek(10000);
    CHECK(opened_at == 198000);
    play_seek(-10000);                          /* at once: from where the last one was going */
    CHECK(opened_at == 188000);
    now_us += 2000000;                          /* (a seek at once would start from the last target) */
    player_heard.time_ms = 4000;
    play_seek(-10000);
    CHECK(opened_at <= 1);
    play_stop();

    /* repeat: the queue again, one track again */
    play_mode(PLAY_REPEAT);
    play_start(q, 3, 2);
    CHECK(play_next_track() == 10);
    track_ends();
    CHECK(playing() == 10);
    play_mode(PLAY_REPEAT_ONE);
    CHECK(play_next_track() == 10);
    track_ends();
    CHECK(playing() == 10);
    play_next();                                /* a skip still goes on */
    CHECK(playing() == 11);
    play_stop();

    /* shuffle: the track chosen first, then every other one once */
    play_mode(PLAY_SHUFFLE);
    for (int round = 0; round < 50; round++) {
        uint8_t seen[40] = { 0 };
        play_start(q, 40, 17);
        CHECK(playing() == 27);
        for (int k = 0; k < 40; k++) {
            CHECK(playing() >= 10 && playing() < 50 && !seen[playing() - 10]);
            seen[playing() - 10] = 1;
            play_get(&i);
            CHECK(i.pos == (uint32_t)k && i.count == 40);
            if (k < 39)
                track_ends();
        }
        play_stop();
    }

    /* shuffle switched on and off around what plays */
    play_mode(PLAY_NORMAL);
    play_start(q, 40, 5);
    play_mode(PLAY_SHUFFLE);
    play_get(&i);
    CHECK(playing() == 15 && i.pos == 0 && i.track == 15);
    play_next();
    uint32_t other = playing();
    play_mode(PLAY_NORMAL);
    play_get(&i);
    CHECK(i.pos == other - 10 && playing() == other);
    play_next();
    CHECK(playing() == other + 1 || other == 49);

    /* a long list: a window of 512 that holds the track chosen */
    play_stop();
    play_start(q, 600, 590);
    play_get(&i);
    CHECK(playing() == 600 && i.count == 512);
    play_stop();
    play_start(q, 600, 3);
    play_get(&i);
    CHECK(playing() == 13 && i.count == 512 && i.pos == 3);

    /* snapshot and restore: paused where it was, nothing opened until asked */
    play_mode(PLAY_SHUFFLE);
    play_next();
    play_next();
    player_heard.time_ms = 77000;
    uint32_t was = playing();
    CHECK(play_snapshot(&snap) == 0);
    play_stop();
    int o = opens;
    CHECK(play_restore(&snap) == 0);
    play_get(&i);
    CHECK(i.state == PLAY_PAUSED && i.track == was && i.time_ms == 77000 && opens == o);
    play_service();
    CHECK(opens == o);
    play_seek(-7000);                           /* moves the place, still nothing opened */
    play_get(&i);
    CHECK(i.time_ms == 70000 && opens == o);
    play_toggle();
    play_get(&i);
    CHECK(i.state == PLAY_PLAYING && playing() == was && opened_at == 70000);
    play_stop();

    /* restore with another mode set since: the order is made again around the track */
    play_mode(PLAY_NORMAL);
    CHECK(play_restore(&snap) == 0);
    play_get(&i);
    CHECK(i.track == was && i.pos == was - 10);
    play_toggle();
    play_next();
    CHECK(playing() == was + 1);
    play_stop();

    /* a damaged snapshot is refused */
    snap.ord[3] = snap.ord[4];
    CHECK(play_restore(&snap) == -1);
    snap.n = 9999;
    CHECK(play_restore(&snap) == -1);
    play_get(&i);
    CHECK(i.state == PLAY_STOPPED);

    /* the level: stock's curve, a little louder with a Bluetooth device connected, never past
     * full, and mute stays mute */
    CHECK(play_start(q, 4, 0) == 0);
    audio.vol = 0xff;                           /* (as a start leaves it: muted until some sound is queued) */
    fake_fill = 20000;
    play_service();
    play_volume(50);
    CHECK(audio.vol == 122 - 60);
    play_bluetooth(1);
    CHECK(audio.vol == 122 - 60 - 10);
    play_volume(100);
    CHECK(audio.vol == 0);
    play_volume(20);
    CHECK(audio.vol == 122 - 24);
    play_volume(0);
    CHECK(audio.vol == 0xff);
    play_bluetooth(0);
    play_volume(80);
    CHECK(audio.vol == 122 - 96);
    play_stop();

    printf(failed ? "playtest: FAILED\n" : "playtest: all checks hold\n");
    return failed;
}
