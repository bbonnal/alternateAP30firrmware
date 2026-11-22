/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#ifndef UI_FILES_H
#define UI_FILES_H

#include <stdint.h>

void files_open_volumes(void);          /* "Folders": the volumes, then their folders */
int files_open_games(void);             /* the games of /ROMS on the card; < 0: no card, no folder */
/* A file was chosen in one of those lists */
extern void (*files_on_file)(const char *name, int is_game);   /* a game chosen */
/* a music file chosen: the tracks of its folder that the library knows, and its place among them */
extern void (*files_on_tracks)(const uint32_t *tracks, uint32_t n, uint32_t at);

#endif
