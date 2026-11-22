/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth link (plan 7.4): what the module is doing, as far as its frames tell, and what
 * we ask of it. No hardware here: power and bytes go through struct bt_io, time comes in as
 * milliseconds, so the whole of it runs on the PC against a scripted module (ap30-bttest).
 *
 * Unlike the stock firmware: every frame of a burst is read; a connection attempt is not cut
 * after 30 s nor retried after 5 s (a car may show a prompt for longer; the limit is a setting);
 * a link the other side starts is followed; a frame we do not know is reported, never dropped. */
#ifndef BT_LINK_H
#define BT_LINK_H

#include "bt_proto.h"

enum bt_state { BT_OFF, BT_STARTING, BT_IDLE, BT_SCANNING, BT_CONNECTING, BT_CONNECTED };
enum bt_error {
    BT_OK,
    BT_E_NO_MODULE,             /* no ready frame after power-on */
    BT_E_SILENT,                /* the module stopped answering */
    BT_E_SCAN,                  /* the module reported a search error */
    BT_E_REFUSED,               /* the connection attempt ended without a link */
    BT_E_TIMEOUT,               /* our own limit on a connection attempt */
    BT_E_LOST,                  /* a link that was there is gone, not by our doing */
};
enum bt_event {
    BT_EV_STATE,                /* the state, the error or the device changed: look at bt_get() */
    BT_EV_FOUND,                /* the list of devices found grew */
    BT_EV_PLAY, BT_EV_PAUSE, BT_EV_NEXT, BT_EV_PREV,    /* keys of the remote device */
    BT_EV_UNKNOWN,              /* a frame with no known meaning (its struct bt_frame is given) */
};

struct bt_dev {
    uint8_t addr[6];
    char name[BT_NAME_MAX + 1];
};

struct bt_cfg {                 /* milliseconds; 0 = no limit */
    uint32_t ready_ms;          /* wait for the ready frame after power-on (8,000) */
    uint32_t poll_ms;           /* state poll (3,000) */
    uint32_t scan_ms;           /* a search is stopped after this (30,000) */
    uint32_t connect_ms;        /* a connection attempt is given up after this (120,000) */
    uint32_t idle_off_ms;       /* powered and unconnected this long: off (300,000) */
    uint32_t connect_tries;     /* a refused attempt is made again, this many in all (1; the screen: 4) */
};
extern const struct bt_cfg bt_cfg_default;

struct bt_io {
    void (*power)(int on);      /* 1: pins, UART, module power on (off first: a fresh start); 0: all off;
                                 * 2: pins and UART to a module that may still be on, its power not cut */
    void (*send)(const uint8_t *p, uint32_t n);
    void (*event)(enum bt_event ev, const struct bt_frame *f);     /* f: the frame behind it, or 0 */
};

#define BT_FOUND_MAX 8
struct bt_status {
    enum bt_state state;
    enum bt_error error;        /* why the last attempt or link ended; BT_OK after a success */
    int streaming;              /* the module was told that music plays */
    int incoming;               /* connecting: the other side started it */
    int attempt;                /* connecting: which try this is, from 1 */
    struct bt_dev found[BT_FOUND_MAX];
    int nfound;
    struct bt_dev peer;         /* connecting to, or connected to */
    int have_peer;
    char version[8];            /* what followed "CV" */
    uint32_t unknown;           /* frames with no known meaning, since power-on */
};

void bt_init(const struct bt_io *io, const struct bt_cfg *cfg);
/* Power on. With 'last' (the device remembered) a connection to it is tried once the module is
 * ready, which the stock firmware does not do at power-on. */
void bt_on(uint32_t now, const struct bt_dev *last);
/* The same after a restart of ours: the module may have stayed powered, with its link. It is
 * asked first; a link it still has is taken as it is (the music never stopped there), and only
 * a module that does not answer is started afresh. */
void bt_resume(uint32_t now, const struct bt_dev *last);
void bt_off(void);
void bt_scan(uint32_t now);
void bt_scan_stop(uint32_t now);
void bt_connect(const struct bt_dev *dev, uint32_t now);
void bt_disconnect(uint32_t now);       /* also gives up an attempt */
void bt_playing(int on);                /* the player plays or not: the module is told while connected */
void bt_rx(const uint8_t *p, uint32_t n, uint32_t now);
void bt_tick(uint32_t now);             /* often (10 ms or so) */
const struct bt_status *bt_get(void);
const char *bt_state_name(enum bt_state s);
const char *bt_error_text(enum bt_error e);

#endif
