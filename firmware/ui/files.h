/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#ifndef UI_FILES_H
#define UI_FILES_H

#include <stdint.h>

int files_open_games(void);             /* the games of /ROMS on the card; < 0: no card, no folder */
extern void (*files_on_file)(const char *name, int is_game);   /* a game chosen (is_game: 1) */

#endif
