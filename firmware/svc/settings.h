/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* What the user chose, kept in /AP30/SETTINGS.BIN on the internal volume and shared by the
 * applications of the container (the player, the emulator). */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

struct settings {
    uint8_t volume;             /* 0 to 100 */
    uint8_t emu_mode;           /* the emulator's picture: 0 fit, 1 fill, 2 1:1 */
    uint8_t play_mode;          /* play.h: PLAY_NORMAL, PLAY_SHUFFLE, PLAY_REPEAT, PLAY_REPEAT_ONE */
    uint8_t screen_off;         /* ui/screen.c: 0 30 s, 1 1 min, 2 5 min, 3 never, 4 15 s */
    uint8_t eq_preset;          /* svc/eq.h: eq_presets[], 0 off; eq_preset_count: the user's own curve */
    int8_t eq_gain5[5];         /* (the five-band curve of before 2026-11-22: no longer read) */
    uint8_t browse;             /* what Home's Music tile opens: 0 artists, 1 albums, 2 songs, 3 genres, 4 folders */
    uint8_t bt_on;              /* Bluetooth was left switched on: it comes back by itself at the next start */
    int8_t eq_gain[10];         /* the user's own curve: dB for each of its ten bands */
    uint8_t locked_keys;        /* ui/screen.c: 0 the keys sleep while the screen is locked; 1 Left / Right / A
                                 * skip and pause there, the screen staying dark */
    uint8_t reserved[1];        /* 0; new settings take their place (0 must be a sound default) */
};

extern struct settings settings;        /* the defaults until settings_load() */
int settings_load(void);                /* 0; < 0: no file or a damaged one, the defaults stay */
int settings_save(void);                /* 0, or < 0; nothing is written when nothing changed */

#endif
