/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/msc.h */
/* USB mass storage (bulk only transport, SCSI transparent command set) with two units: the
 * internal user volume and the microSD card, read only or read/write. */
#ifndef MSC_H
#define MSC_H

#include <stdint.h>

struct msc_unit {
    uint32_t count;             /* sectors; 0 = no medium */
    int writable;
    int ejected;                /* START STOP UNIT with eject */
    int (*read)(uint32_t sector, uint32_t n, void *buf);
    int (*write)(uint32_t sector, uint32_t n, const void *buf);
};

struct msc_state {
    struct msc_unit unit[2];
    uint32_t commands, read_sectors, written_sectors, errors;
    uint8_t last_op;
    int reboot_loader;          /* the host asked for the loader's USB mode (vendor FF E0) */
};

extern struct msc_state msc;

void msc_start(int writable);
void msc_poll(void);            /* one step; call in a loop */

#endif
