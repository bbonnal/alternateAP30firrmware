/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#ifndef UI_APP_H
#define UI_APP_H

#include <stdint.h>

/* The application's screens: the home list and, below it, the library. library_ok: the index
 * is open (svc_library_open() returned 0). */
void app_start(int library_ok);
void app_wheel(int steps);
extern int app_volume;
extern const char *app_build;          /* shown in Settings (the platform sets it) */
/* Set by the platform: leaves this application and starts another one of the container */
extern void (*app_launch)(const char *app, const char *arg);
void app_diagnostics(void);              /* keys, pins, registers: its own application, and back */
void app_usb_disk(void);                /* the player as a USB disk (its own application), and back */
extern void (*app_loader)(void);        /* leave for the loader's USB mode (new firmware); 0: not offered */

/* Playback, given by the platform (the device: svc/play.c; the simulator: a stand-in) */
struct app_player {
    int (*start)(const uint32_t *tracks, uint32_t n, uint32_t at);
    void (*toggle)(void);
    void (*next)(void);
    void (*prev)(void);
    void (*volume)(int percent);
    /* state 0 stopped, 1 playing, 2 paused */
    void (*get)(int *state, uint32_t *track, uint32_t *time_ms, uint32_t *length_ms);
    /* place in the queue (from 0), its length, the sample rate and bits of what plays (0: unknown) */
    void (*info)(uint32_t *pos, uint32_t *count, uint32_t *rate, uint32_t *bps);
    void (*seek)(int32_t delta_ms);
    void (*mode)(int mode);     /* 0 in order, 1 shuffled, 2 the queue again and again, 3 one track */
    uint32_t (*next_track)(void);       /* what plays after this one; 0xffffffff: nothing */
};
extern const struct app_player *app_player;
void app_toggle_favourite(uint32_t track);
void app_settings_changed(void);       /* the settings are written a second after the last change */
void app_set_play_mode(int mode);        /* to the player and into the settings */
void app_battery(unsigned millivolts, int charging);     /* every few seconds, from the platform */
void app_tick(void);            /* twice a second or so: the status line */

/* For the pages of ui/pad.h (ui/home.c, ui/music.c) */
#define APP_IDS 512
uint32_t *app_ids(void);                /* room for a queue of APP_IDS tracks */
void app_play(const uint32_t *ids, uint32_t n, uint32_t at);    /* starts it and shows the play screen, or says why not */
uint32_t app_lib_section(int list, uint32_t param, uint32_t i);  /* the initial an item is sorted under */
uint32_t app_song_count(void);
const char *app_browse_name(void);      /* how the music is browsed (a setting): "Artists", ... */
void app_open_browse(void);
void app_open_favourites(void);
void app_open_bluetooth(void);
void app_open_games(void);
void app_open_settings(void);
void app_shuffle_all(void);
void app_shuffle(const uint32_t *ids, uint32_t n);     /* these songs shuffled, from a song drawn at random */
void app_rebuild_library(void);         /* the index made again: by its own application, on the device */
void app_say(const char *text);         /* a message on whichever screen is shown */
void app_powering_off(int on);          /* "Powering off" over every screen (1), or gone again (0) */

#endif
