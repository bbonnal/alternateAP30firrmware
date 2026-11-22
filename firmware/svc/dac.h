/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The DAC and output stage behind the I2S, as audio.c drives it. echo-mini-newfw's audio.c had
 * its two CS43131 written in; here a board gives its own (the AP30: one DAC at 0x66, an op-amp
 * stage switched by pins), and "none" lets everything else run with no output stage at all:
 * the I2S and its DMA consume the ring at the right pace, on no pin. */
#ifndef DAC_H
#define DAC_H

#include <stdint.h>

struct dac_ops {
    const char *name;
    int i2s_pins;               /* 1: the I2S pads are given to the I2S controller */
    void (*power_up)(void);     /* supplies and pins, before any register */
    void (*setup)(uint8_t rate_idx);    /* every register, the output muted (volume 0xff) */
    void (*run)(void);          /* the I2S is running: let the sound through */
    void (*rate)(uint8_t rate_idx);     /* the rate index alone (output muted around it) */
    void (*volume)(uint8_t v);  /* attenuation in half dB, 0xff: mute */
    void (*standby)(int on);    /* a long pause: output stage down, or back up */
    void (*stop)(void);         /* the I2S is stopped: output stage off */
};

extern const struct dac_ops *dac;       /* dac_none until a board sets another */
extern const struct dac_ops dac_none;
extern const struct dac_ops dac_ap30;   /* the AP30's own (svc/dac_ap30.c: read its header first) */
extern uint8_t dac_ap30_filter, dac_ap30_gain, dac_ap30_id[3];
extern uint32_t dac_errors;             /* bus errors counted by the DAC in use */

#endif
