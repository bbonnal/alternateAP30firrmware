/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Settings > Diagnostics: a page of ui/pad.h with four views that Left / Right step through
 * (time, counts, battery, hardware), from svc/stats.h and the readings the platform gives */
#ifndef UI_DIAGPAGE_H
#define UI_DIAGPAGE_H

#include <stdint.h>

struct diag_in {
    unsigned mv;                        /* the battery, a few readings averaged */
    int cable, charging;
    unsigned raw;                       /* the key ladder's ADC value, and its key (KEY_*) */
    int key, a, b, push;                /* the wheel's lines */
    int card_slot, card_ok, jack_a, jack_b;
    unsigned card_mib;
    uint32_t grf[3];                    /* GRF +0x54, +0x14, +0xc4: the Bluetooth sound's registers */
    unsigned mhz, dma, dma_fails, slot, tries;
};

extern void (*diag_read)(struct diag_in *in);   /* set by the platform; 0: all zeros */
void diagpage_open(void);

#endif
