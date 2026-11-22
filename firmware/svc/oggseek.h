/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/player.c */
#ifndef OGGSEEK_H
#define OGGSEEK_H

#include <stdint.h>
#include "fat.h"

/* Granule position of the last page (the stream's length), 0 when none is found in the last
 * 64 KiB */
uint64_t ogg_end_granule(const struct fat_file *f);
/* The granule rate (48 kHz for Opus, the Vorbis header's rate), 0 when unknown */
uint32_t ogg_rate(const struct fat_file *f);
/* For a seek: offset of the last page whose granule is <= target, 0 when none is found
 * (oggseek.c for the rest) */
uint32_t ogg_page_before(const struct fat_file *f, uint64_t target, uint64_t end, uint32_t start, uint32_t *reads);
/* Opus: the decoder wants this much of the stream (80 ms) before the first frame played, so
 * the page is looked for that far before the target */
#define OPUS_PREROLL 3840u

#endif
