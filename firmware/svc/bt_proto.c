/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "bt_proto.h"

/* Frames from the module:
 *   "CS" nn addr[6] name      a device found; nn (two decimal digits) counts address and name
 *   "CQO" nn addr[6] name     state: connected to this device
 *   anything else             'C', the type, then a few letters or digits ("CKKK", "CQIOK",
 *                             "CV13", "CLER", "CSEN", or the bare "CP" of a remote key); it ends
 *                             at the next 'C' or when the line falls silent
 * Stock reads the first frame of a burst only; here every frame is given. A type we do not know
 * is given like any other: the caller logs it. */

static int digit(uint8_t c)
{
    return c >= '0' && c <= '9';
}

void bt_dec_init(struct bt_decoder *d, void (*frame)(const struct bt_frame *, void *), void *ctx)
{
    d->n = d->need = d->after = 0;
    d->stray = 0;
    d->frame = frame;
    d->ctx = ctx;
}

static void emit(struct bt_decoder *d)
{
    struct bt_frame f;
    uint32_t n = d->n, at = 0;

    d->n = 0;
    if (n < 2) {                                /* a lone 'C' */
        d->stray += n;
        d->need = 0;
        return;
    }
    f.type = (char)d->buf[1];
    f.has_dev = 0;
    f.name[0] = 0;
    for (int i = 0; i < 6; i++)
        f.addr[i] = 0;
    for (uint32_t i = 0; i < n; i++)
        f.raw[i] = d->buf[i];
    f.raw_n = (uint8_t)n;
    uint32_t t = 0;
    if (d->need) {                              /* "CS" nn ... or "CQO" nn ... */
        at = f.type == 'Q' ? 5 : 4;
        if (f.type == 'Q')
            f.text[t++] = 'O';
        f.has_dev = 1;
        for (int i = 0; i < 6; i++)
            f.addr[i] = d->buf[at + (uint32_t)i];
        uint32_t k = 0;
        for (uint32_t i = at + 6; i < n && k < BT_NAME_MAX; i++)
            f.name[k++] = d->buf[i] >= 0x20 ? (char)d->buf[i] : '?';
        f.name[k] = 0;
    } else {
        for (uint32_t i = 2; i < n && t < sizeof f.text - 1; i++)
            f.text[t++] = d->buf[i] >= 0x20 && d->buf[i] < 0x7f ? (char)d->buf[i] : '?';
    }
    f.text[t] = 0;
    d->after = d->need != 0;
    d->need = 0;
    if (d->frame)
        d->frame(&f, d->ctx);
}

void bt_dec_feed(struct bt_decoder *d, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint8_t b = p[i];
        if (d->n == 0) {
            if (b == 'C') {
                d->buf[d->n++] = b;
                d->after = 0;
            } else if (!d->after)
                d->stray++;
            continue;
        }
        if (d->n == 1) {                        /* the type, whatever it is (a 'C' too: "CC") */
            d->buf[d->n++] = b;
            continue;
        }
        if (d->need) {                          /* inside a frame with a length: every byte is its */
            d->buf[d->n++] = b;
            if (d->n == d->need)
                emit(d);
            continue;
        }
        if (b == 'C') {                         /* the next frame begins */
            emit(d);
            d->buf[d->n++] = b;
            d->after = 0;
            continue;
        }
        d->buf[d->n++] = b;
        /* a length? "CS" d d, or "CQO" d d, of 6 (an address alone) up to what fits here */
        uint32_t head = d->buf[1] == 'S' ? 4 : d->buf[1] == 'Q' && d->buf[2] == 'O' ? 5 : 0;
        if (head && d->n == head && digit(d->buf[head - 2]) && digit(d->buf[head - 1])) {
            uint32_t len = (uint32_t)(d->buf[head - 2] - '0') * 10 + (uint32_t)(d->buf[head - 1] - '0');
            if (len >= 6 && head + len <= BT_RAW_MAX)
                d->need = (uint8_t)(head + len);
        }
        if (!d->need && d->n == 16)             /* a short frame is never this long: give it as it is */
            emit(d);
    }
}

void bt_dec_idle(struct bt_decoder *d)
{
    if (d->n) {
        /* a frame with a length that was cut short: given with what came of the name when its
         * address is whole, counted as stray bytes otherwise */
        if (!d->need || d->n >= (d->buf[1] == 'Q' ? 11u : 10u))
            emit(d);
        else {
            d->stray += d->n;
            d->n = d->need = 0;
        }
    }
    d->after = 0;
}

uint32_t bt_cmd(uint8_t *out, char c)
{
    out[0] = 'C';
    out[1] = (uint8_t)c;
    out[2] = '0';
    out[3] = '0';
    out[4] = 0;
    return 5;
}

uint32_t bt_cmd_addr(uint8_t *out, char c, const uint8_t *addr)
{
    out[0] = 'C';
    out[1] = (uint8_t)c;
    out[2] = '0';
    out[3] = '6';
    for (int i = 0; i < 6; i++)
        out[4 + i] = addr[i];
    return 10;
}

uint32_t bt_cmd_stream(uint8_t *out, int on)
{
    out[0] = 'C';
    out[1] = 'Y';
    out[2] = '0';
    out[3] = on ? 0x14 : 0x00;
    out[4] = 0;
    return 5;
}
