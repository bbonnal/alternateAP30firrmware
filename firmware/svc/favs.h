/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Favourite tracks, kept in /AP30/FAVS.BIN by the file they are (volume, first cluster, size),
 * so that they outlive a rebuild of the library; a favourite whose file the library does not
 * know now (its card is out) is kept but not listed. */
#ifndef FAVS_H
#define FAVS_H

#include <stdint.h>

#define FAVS_MAX 256

int favs_load(void);                    /* after the library is open. 0, or < 0: none kept */
int favs_save(void);                    /* 0 (also: nothing changed), or < 0 */
uint32_t favs_count(void);              /* those the library knows */
uint32_t favs_track(uint32_t i);        /* the i-th of them, oldest first; 0xffffffff: none */
int favs_has(uint32_t track);
int favs_toggle(uint32_t track);        /* 1: now a favourite, 0: no longer, -1: the list is full */

#endif
