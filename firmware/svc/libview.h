/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/libview.h */
/* The library's views (ETUDE §127, docs/LIBRARY.md): the lists the screens show, from the index
 * opened by library.c, without what cannot be played: the tracks of a card that is not in, and
 * a track on both volumes shown once (the internal memory's). */
#ifndef LIBVIEW_H
#define LIBVIEW_H

#include <stdint.h>

/* (Renamed from lv_ to lbv_ in this port: LVGL owns the lv_ prefix.)
 * The lists; param: the artist, the year, the genre or the album of the list */
enum {
    LBV_ARTISTS = 1,     /* artists: their index */
    LBV_ARTIST_ALBUMS,   /* the albums of artist param */
    LBV_ALBUMS,          /* all the albums */
    LBV_YEARS,           /* the years of the albums (the year itself; 0, no year, last) */
    LBV_YEAR_ALBUMS,     /* the albums of year param */
    LBV_GENRES,          /* genres */
    LBV_GENRE_ALBUMS,    /* the albums of genre param */
    LBV_TRACKS,          /* the tracks of album param */
    LBV_SONGS,           /* all the tracks, by title */
};

/* After lib_open(): what can be shown worked out. card_in: the card whose tracks the index
 * holds is in (lbv_card_serial() tells which). 0, or -1 (a read failed, or more of something
 * than the tables hold) */
int lbv_setup(int card_in);
void lbv_reset(void);                    /* the index closed or changed: lbv_setup() again */
int lbv_ready(void);
uint32_t lbv_card_serial(void);          /* the card of the index (0: no track on a card) */
uint32_t lbv_count(int list, uint32_t param);
int lbv_item(int list, uint32_t param, uint32_t i, uint32_t *id);       /* 0, or -1 */
extern void (*lbv_yield)(void);          /* called while lbv_setup() reads the index, when set */

#endif
