/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* A line of the Game Boy's picture (160 pixels) widened to the panel: nearest neighbour, output
 * pixel i shows source pixel i * 160 / width. */
#ifndef EMU_SCALE_H
#define EMU_SCALE_H

#include <stdint.h>

#define SCALE_SRC 160
#define SCALE_MAX 320                           /* widest output: each source pixel once or twice */

int scale_set(int width);                       /* SCALE_SRC..SCALE_MAX; -1: not one of them */
/* dst: 4-byte aligned, room for the width rounded up to 4 pixels */
void scale_line(uint16_t *dst, const uint16_t *src);        /* pixels as they are */
void scale_line_swapped(uint16_t *dst, const uint16_t *src); /* each pixel's two bytes swapped */
void scale_ref(uint16_t *dst, const uint16_t *src, int width); /* the definition, for the tests */

#endif
