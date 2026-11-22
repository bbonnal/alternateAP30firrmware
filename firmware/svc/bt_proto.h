/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth module's serial protocol (plan 7.1, docs/research/ap30-bluetooth.md, and what
 * the module answered on the device, docs/hardware-log.md): frames that start with 'C' and a
 * type letter, no checksum, no terminator from the module. Bytes in, frames out: no hardware,
 * no time of its own (the caller says when the line has been silent). */
#ifndef BT_PROTO_H
#define BT_PROTO_H

#include <stdint.h>

#define BT_NAME_MAX 40
#define BT_RAW_MAX 64

struct bt_frame {
    char type;                  /* the letter after 'C' */
    char text[8];               /* what follows it, for the short frames: "KK", "OK", "ER", "IOK", "13"... */
    int has_dev;                /* a scan result (type 'S') or a connected state ('Q', text "O") */
    uint8_t addr[6];
    char name[BT_NAME_MAX + 1]; /* as sent (UTF-8), bytes below 0x20 replaced by '?' */
    uint8_t raw[BT_RAW_MAX];    /* the frame as received, for the log */
    uint8_t raw_n;
};

struct bt_decoder {
    uint8_t buf[BT_RAW_MAX];
    uint8_t n, need;            /* need > 0: a frame with a length, complete at this many bytes */
    uint8_t after;              /* a frame with a length just ended: what trails it is its "OK" */
    uint32_t stray;             /* bytes outside any frame */
    void (*frame)(const struct bt_frame *f, void *ctx);
    void *ctx;
};

void bt_dec_init(struct bt_decoder *d, void (*frame)(const struct bt_frame *, void *), void *ctx);
void bt_dec_feed(struct bt_decoder *d, const uint8_t *p, uint32_t n);
/* The line has been silent (30 ms or more): a short frame still open is complete */
void bt_dec_idle(struct bt_decoder *d);

/* Commands. Each returns the number of bytes written to out (at most 10). */
uint32_t bt_cmd(uint8_t *out, char c);                          /* "C" c "00" and a 0 byte */
uint32_t bt_cmd_addr(uint8_t *out, char c, const uint8_t *addr); /* "C" c "06" and six bytes */
uint32_t bt_cmd_stream(uint8_t *out, int on);                   /* "CY0", 0x14 or 0, and a 0 byte */

#endif
