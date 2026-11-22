/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Cover art: the picture inside a music file (a FLAC PICTURE block, an ID3v2 APIC frame,
 * an MP4 'covr' item), decoded
 * to a small square for the play screen. Baseline JPEG goes through TJpgDec (LVGL's copy) and is
 * averaged down; of a progressive JPEG only the first DC scan is read, which gives the picture at
 * one eighth of its size with no memory for coefficients: enough for a thumbnail. PNG: not read. */
#ifndef ART_H
#define ART_H

#include <stdint.h>
#include "fat.h"

#define ART_SIZE 104            /* pixels a side */

enum { ART_ENONE = -1, ART_EREAD = -2, ART_EFORMAT = -3, ART_EBIG = -4, ART_ECANCEL = -5 };

/* Where the picture of f lies: 0 and its place, or ART_ENONE / ART_EREAD */
int art_find(const struct fat_file *f, uint32_t *off, uint32_t *len);
/* The JPEG at off into px (ART_SIZE * ART_SIZE, RGB565), fitted, centred on bg. 0, or ART_E* */
int art_decode(const struct fat_file *f, uint32_t off, uint32_t len, uint16_t *px, uint16_t bg);
/* Both, for a track of the open library */
int art_track(uint32_t track, uint16_t *px, uint16_t bg);
extern int (*art_cancel)(void);  /* asked between reads when set; not 0: art_decode() ends with ART_ECANCEL */
extern void (*art_yield)(void); /* called between reads when set (playback goes on) */

#endif
