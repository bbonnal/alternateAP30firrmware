/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/emmc.h (fw_blob) */
/* Blobs of our firmware container on the eMMC (device only): slot k (0: slot 1, 1: slot 2) starts
 * at physical sector 0x2000 + k * 0xF000; the container's header gives {offset, length} of a
 * blob at a fixed place (the codec pack: +0x14c, tools/mkimg.py --pack). */
#ifndef FWBLOB_H
#define FWBLOB_H

#include <stdint.h>
#include "svcport.h"

#define FW_SLOT_SECTOR(k) (0x2000u + (k) * 0xf000u)

static inline int fw_blob(int k, uint32_t slot, uint32_t magic, uint32_t *sec, uint32_t *lba, uint32_t *len)
{
    const uint8_t *b = (const uint8_t *)sec;
    uint32_t img = FW_SLOT_SECTOR((uint32_t)k);
    if (svc_int_read(img, 1, sec) || b[0x1f8] != 'R' || b[0x1ff] != 'W')
        return -1;
    uint32_t off = sec[slot / 4], n = sec[slot / 4 + 1];
    if (!n || off % 512 || svc_int_read(img + off / 512, 1, sec) || sec[0] != magic)
        return -1;
    *lba = img + off / 512;
    *len = n;
    return 0;
}

/* The output stage plays straight from core B's ring (svc/audio.c, when it is there) */
int audio_is_direct(void);

#endif
