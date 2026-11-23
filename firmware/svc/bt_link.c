/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "bt_link.h"

const struct bt_cfg bt_cfg_default = { 8000, 3000, 30000, 120000, 300000, 1 };

#define TX_GAP_MS 150           /* between two commands (the module answers after about 100 ms) */
#define TX_GAP_AFTER_STOP_MS 1000
static uint32_t tx_gap = TX_GAP_MS;
#define RX_IDLE_MS 30           /* the line silent this long: a burst is over */
#define GRACE_MS 5000           /* after a command, state polls that still say "idle" are not its result */
#define ADOPT_MS 800            /* a module left powered answers a state poll well within this */
#define SILENT_POLLS 4          /* polls in a row without any frame: the module is gone */

static const struct bt_io *io;
static struct bt_cfg cfg;
static struct bt_status st;
static struct bt_decoder dec;
static uint32_t t_now, t_state, t_rx, t_tx, t_poll, t_cmd;
static int rx_open, silent, playing, want_last, asked_off, adopting;
static struct bt_dev last;
static struct { uint8_t b[10]; uint8_t n; } txq[6];
static int txn;

static void ev(enum bt_event e, const struct bt_frame *f)
{
    if (io->event)
        io->event(e, f);
}

static void set_state(enum bt_state s, enum bt_error e)
{
    st.state = s;
    st.error = e;
    t_state = t_now;
    if (s != BT_CONNECTED)
        st.streaming = 0;
    if (s != BT_CONNECTING)
        st.incoming = 0;
    if (s == BT_IDLE || s == BT_OFF || s == BT_SCANNING)
        st.have_peer = 0;
    ev(BT_EV_STATE, 0);
}

static void queue(const uint8_t *b, uint32_t n)
{
    if (txn == (int)(sizeof txq / sizeof txq[0]))      /* full: the oldest poll or command goes */
        for (int i = 1; i < txn; i++)
            txq[i - 1] = txq[i];
    else
        txn++;
    for (uint32_t i = 0; i < n; i++)
        txq[txn - 1].b[i] = b[i];
    txq[txn - 1].n = (uint8_t)n;
}

static void cmd(char c)
{
    uint8_t b[10];
    queue(b, bt_cmd(b, c));
}

static void power_off(enum bt_error e)
{
    txn = 0;
    io->power(0);
    set_state(BT_OFF, e);
}

static void copy_dev(struct bt_dev *d, const uint8_t *addr, const char *name)
{
    int i = 0;
    for (int k = 0; k < 6; k++)
        d->addr[k] = addr[k];
    for (; name[i] && i < BT_NAME_MAX; i++)
        d->name[i] = name[i];
    d->name[i] = 0;
}

static int same_addr(const uint8_t *a, const uint8_t *b)
{
    for (int k = 0; k < 6; k++)
        if (a[k] != b[k])
            return 0;
    return 1;
}

static void stream_sync(void)
{
    int want = playing && st.state == BT_CONNECTED;
    if (want != st.streaming) {
        uint8_t b[10];
        queue(b, bt_cmd_stream(b, want));
        st.streaming = want;
    }
}

/* An attempt of ours was refused. A car that asks its user for a code refuses when the code is
 * typed late or wrong, and a module with a list of codes may give the next one at the next
 * attempt: so it is made again a few times, 2.5 s apart, before the user is told. */
#define RETRY_MS 2500
static uint32_t t_retry;
static int retry_due;

static void refused(void)
{
    if (!st.incoming && st.have_peer && (uint32_t)st.attempt < cfg.connect_tries) {
        st.attempt++;
        retry_due = 1;
        t_retry = t_now;
        ev(BT_EV_STATE, 0);
        return;
    }
    set_state(BT_IDLE, BT_E_REFUSED);
}

static void connected(const struct bt_frame *f)
{
    retry_due = 0;
    if (st.state == BT_SCANNING)                /* a link the other side made while we searched */
        cmd('P');
    if (f && f->has_dev) {
        if (st.state != BT_CONNECTED || !st.have_peer || !same_addr(st.peer.addr, f->addr) || !st.peer.name[0]) {
            copy_dev(&st.peer, f->addr, f->name);
            st.have_peer = 1;
            if (st.state == BT_CONNECTED)
                ev(BT_EV_STATE, 0);             /* the device's name arrived */
        }
    }
    if (st.state != BT_CONNECTED) {
        int keep = st.have_peer;
        struct bt_dev p = st.peer;
        set_state(BT_CONNECTED, BT_OK);
        st.have_peer = keep;
        st.peer = p;
        uint8_t b[10];
        queue(b, bt_cmd_stream(b, 0));          /* as stock: "not playing" first, whatever was */
        st.streaming = 0;
        stream_sync();
        ev(BT_EV_STATE, 0);
    }
}

static int text_is(const struct bt_frame *f, const char *s)
{
    int i = 0;
    for (; s[i]; i++)
        if (f->text[i] != s[i])
            return 0;
    return 1;                                   /* (a prefix: "OK" also takes "OK" and more) */
}

static void on_frame(const struct bt_frame *f, void *ctx)
{
    (void)ctx;
    int grace = t_now - t_cmd < GRACE_MS;
    silent = 0;
    if (adopting && st.state == BT_STARTING && f->type != 'V') {
        /* the module was still on: it is ready, and what it says next is its state */
        adopting = 0;
        set_state(BT_IDLE, BT_OK);
        if (f->type != 'Q')
            cmd('Q');
        else if (!f->has_dev && f->text[0] == 'I' && want_last) {      /* on, with no link: the device remembered */
            want_last = 0;
            bt_connect(&last, t_now);
            return;
        }
    }
    switch (f->type) {
    case 'V':                                   /* ready (also if the module restarted by itself) */
        for (unsigned i = 0; i < sizeof st.version; i++)
            st.version[i] = f->text[i];
        if (st.state != BT_STARTING && st.state != BT_OFF)
            ev(BT_EV_UNKNOWN, f);
        if (st.state != BT_OFF) {
            adopting = 0;
            set_state(BT_IDLE, st.state == BT_STARTING ? st.error : BT_E_LOST);
            cmd('Q');
            if (want_last) {
                want_last = 0;
                bt_connect(&last, t_now);
            }
        }
        break;
    case 'K':                                   /* a command was taken */
        break;
    case 'S':
        if (f->has_dev) {
            int known = 0;
            for (int i = 0; i < st.nfound; i++)
                if (same_addr(st.found[i].addr, f->addr)) {
                    known = 1;
                    if (!st.found[i].name[0] && f->name[0]) {   /* its name came later */
                        copy_dev(&st.found[i], f->addr, f->name);
                        ev(BT_EV_FOUND, f);
                    }
                }
            if (!known && st.nfound < BT_FOUND_MAX) {
                copy_dev(&st.found[st.nfound++], f->addr, f->name);
                ev(BT_EV_FOUND, f);
            }
        } else if (text_is(f, "EN")) {
            if (st.state == BT_SCANNING)
                set_state(BT_IDLE, BT_OK);
        } else if (text_is(f, "ER")) {
            if (st.state == BT_SCANNING)
                set_state(BT_IDLE, BT_E_SCAN);
        } else
            goto unknown;
        break;
    /* The remote device's pause and play keys come as "CPOK" and "CCOK" (the user's headset,
     * 2026-11-22): with the same "OK" as the answers to our own "stop the search" and "CC00",
     * which are not sent while connected. So the state decides. */
    case 'P':
        if (st.state == BT_CONNECTED)
            ev(BT_EV_PAUSE, f);
        else if (text_is(f, "OK")) {            /* the search was stopped */
            if (st.state == BT_SCANNING)
                set_state(BT_IDLE, BT_OK);
        } else
            goto unknown;
        break;
    case 'C':
        if (st.state == BT_CONNECTED)
            ev(BT_EV_PLAY, f);
        else if (!text_is(f, "OK"))
            goto unknown;
        break;
    case 'A':
    case 'B':
        if (st.state == BT_CONNECTED)
            ev(f->type == 'A' ? BT_EV_PREV : BT_EV_NEXT, f);
        else
            goto unknown;
        break;
    case 'L':                                   /* "OK": the pairing was accepted; the link itself
                                                 * is told by "CH" or a state poll. Seen also as
                                                 * the answer to a disconnect: nothing to do then */
        if (text_is(f, "ER") && st.state == BT_CONNECTING) {
            if (!retry_due)
                refused();
        } else if (!text_is(f, "OK") && !text_is(f, "ER"))
            goto unknown;
        break;
    case 'H':
        if (text_is(f, "ER")) {
            if (st.state == BT_CONNECTING && !retry_due)
                refused();
        } else if (st.state != BT_OFF && st.state != BT_STARTING)
            connected(0);
        break;
    case 'T':
        if (text_is(f, "OK") && (st.state == BT_CONNECTED || st.state == BT_CONNECTING))
            set_state(BT_IDLE, asked_off ? BT_OK : BT_E_LOST);
        break;
    case 'Q':
        if (f->has_dev) {
            if (st.state != BT_OFF && st.state != BT_STARTING)
                connected(f);
        } else if (f->text[0] == 'S') {
            if (st.state == BT_IDLE && !grace)  /* it searches and we did not ask: stop it */
                cmd('P');
        } else if (f->text[0] == 'L') {
            if (st.state == BT_IDLE && !grace) {        /* the other side is connecting to us */
                set_state(BT_CONNECTING, BT_OK);
                st.incoming = 1;
                ev(BT_EV_STATE, 0);
            } else if (st.state == BT_CONNECTED) {      /* the link dropped, the module tries again */
                struct bt_dev p = st.peer;
                int keep = st.have_peer;
                set_state(BT_CONNECTING, BT_E_LOST);
                st.peer = p;
                st.have_peer = keep;
            }
        } else if (f->text[0] == 'I') {
            if (st.state == BT_CONNECTED)
                set_state(BT_IDLE, BT_E_LOST);
            else if (st.state == BT_CONNECTING && !grace && !retry_due)
                refused();
            else if (st.state == BT_SCANNING && !grace)
                set_state(BT_IDLE, BT_OK);
        } else
            goto unknown;
        break;
    default:
    unknown:
        st.unknown++;
        ev(BT_EV_UNKNOWN, f);
    }
}

/* An attempt given up: "CT00" does not stop the module calling a device that does not answer
 * (it still said "CQL" minutes later, 2026-11-23), and nothing else can be done meanwhile.
 * Switched off and on, it forgets the attempt; the error is told once it is ready. */
static void restart(enum bt_error e)
{
    txn = rx_open = silent = want_last = retry_due = 0;
    bt_dec_init(&dec, on_frame, 0);
    io->power(1);
    set_state(BT_STARTING, e);
}

void bt_init(const struct bt_io *io_, const struct bt_cfg *c)
{
    io = io_;
    cfg = c ? *c : bt_cfg_default;
    st.state = BT_OFF;
    st.error = BT_OK;
    st.streaming = st.incoming = st.nfound = st.have_peer = 0;
    st.unknown = 0;
    st.version[0] = 0;
    txn = rx_open = silent = playing = want_last = asked_off = adopting = 0;
    bt_dec_init(&dec, on_frame, 0);
}

void bt_on(uint32_t now, const struct bt_dev *l)
{
    if (st.state != BT_OFF)
        return;
    t_now = t_tx = t_poll = t_rx = t_cmd = now;
    txn = rx_open = silent = asked_off = 0;
    st.nfound = 0;
    st.unknown = 0;
    st.version[0] = 0;
    want_last = l != 0;
    if (l)
        last = *l;
    bt_dec_init(&dec, on_frame, 0);
    adopting = 0;
    io->power(1);
    set_state(BT_STARTING, BT_OK);
}

void bt_resume(uint32_t now, const struct bt_dev *l)
{
    if (st.state != BT_OFF)
        return;
    t_now = t_tx = t_poll = t_rx = t_cmd = now;
    txn = rx_open = silent = asked_off = 0;
    st.nfound = 0;
    st.unknown = 0;
    st.version[0] = 0;
    want_last = l != 0;
    if (l)
        last = *l;
    bt_dec_init(&dec, on_frame, 0);
    adopting = 1;
    io->power(2);
    set_state(BT_STARTING, BT_OK);
    cmd('Q');
}

void bt_off(void)
{
    if (st.state != BT_OFF)
        power_off(BT_OK);
}

void bt_scan(uint32_t now)
{
    t_now = now;
    if (st.state != BT_IDLE)
        return;
    st.nfound = 0;
    cmd('S');
    t_cmd = now;
    set_state(BT_SCANNING, BT_OK);
}

void bt_scan_stop(uint32_t now)
{
    t_now = now;
    if (st.state != BT_SCANNING)
        return;
    cmd('P');
    t_cmd = now;
    set_state(BT_IDLE, BT_OK);
}

void bt_connect(const struct bt_dev *dev, uint32_t now)
{
    uint8_t b[10];
    struct bt_dev d = *dev;                     /* (dev may be one of st.found, or st.peer) */

    t_now = now;
    if (st.state == BT_SCANNING)
        cmd('P');
    else if (st.state != BT_IDLE)
        return;
    queue(b, bt_cmd_addr(b, 'L', d.addr));
    t_cmd = now;
    asked_off = 0;
    st.peer = d;
    st.have_peer = 1;
    set_state(BT_CONNECTING, BT_OK);
    st.attempt = 1;
    retry_due = 0;
}

void bt_disconnect(uint32_t now)
{
    t_now = now;
    if (st.state == BT_CONNECTING) {
        restart(BT_OK);
        return;
    }
    if (st.state != BT_CONNECTED)
        return;
    cmd('T');
    t_cmd = now;
    asked_off = 1;
    set_state(BT_IDLE, BT_OK);
}

void bt_playing(int on)
{
    playing = on != 0;
    stream_sync();
}

void bt_rx(const uint8_t *p, uint32_t n, uint32_t now)
{
    if (st.state == BT_OFF || !n)
        return;
    t_now = t_rx = now;
    rx_open = 1;
    bt_dec_feed(&dec, p, n);
}

void bt_tick(uint32_t now)
{
    t_now = now;
    if (st.state == BT_OFF)
        return;
    if (rx_open && now - t_rx >= RX_IDLE_MS) {
        rx_open = 0;
        bt_dec_idle(&dec);
        if (st.state == BT_OFF)
            return;
    }
    if (st.state == BT_STARTING) {
        if (adopting && txn)                    /* (the question is not out yet: the player's start can
                                                 * take longer than the wait; it counts from the sending) */
            t_state = now;
        else if (adopting && now - t_state >= ADOPT_MS) {       /* no answer: it was off, or is lost. Afresh */
            adopting = 0;
            txn = 0;
            io->power(1);
            t_state = now;
        } else if (!adopting && cfg.ready_ms && now - t_state >= cfg.ready_ms)
            power_off(BT_E_NO_MODULE);
        if (!adopting || st.state == BT_OFF)
            return;                             /* nothing is sent before the module is ready */
    }
    if (st.state == BT_SCANNING && cfg.scan_ms && now - t_state >= cfg.scan_ms)
        bt_scan_stop(now);
    else if (st.state == BT_CONNECTING && cfg.connect_ms && now - t_state >= cfg.connect_ms) {
        restart(BT_E_TIMEOUT);
        return;
    } else if (st.state == BT_IDLE && cfg.idle_off_ms && now - t_state >= cfg.idle_off_ms) {
        power_off(st.error);
        return;
    }
    if (retry_due && st.state != BT_CONNECTING)
        retry_due = 0;
    if (retry_due && now - t_retry >= RETRY_MS) {
        uint8_t b[10];
        retry_due = 0;
        queue(b, bt_cmd_addr(b, 'L', st.peer.addr));
        t_cmd = now;
    }
    if (!txn && now - t_poll >= cfg.poll_ms && now - t_tx >= cfg.poll_ms / 2) {
        /* (not while a connection is being made: a module busy with a pairing that waits for
         * a person at the other end must not be switched off for being quiet) */
        if (st.state != BT_CONNECTING && ++silent > SILENT_POLLS) {
            power_off(BT_E_SILENT);
            return;
        }
        cmd('Q');
        t_poll = now;
    }
    if (txn && now - t_tx >= tx_gap) {
        io->send(txq[0].b, txq[0].n);
        /* the module needs longer after "stop the search": a connection asked for 200 ms
         * after it was accepted and then did not happen (the capture of 2026-11-22) */
        tx_gap = txq[0].n > 1 && txq[0].b[1] == 'P' ? TX_GAP_AFTER_STOP_MS : TX_GAP_MS;
        t_tx = now;
        txn--;
        for (int i = 0; i < txn; i++)
            txq[i] = txq[i + 1];
    }
}

const struct bt_status *bt_get(void)
{
    return &st;
}

const char *bt_state_name(enum bt_state s)
{
    static const char *const n[] = { "Off", "Starting", "Ready", "Searching", "Connecting", "Connected" };
    return n[s];
}

const char *bt_error_text(enum bt_error e)
{
    static const char *const n[] = {
        "", "The Bluetooth module does not answer", "The Bluetooth module stopped answering", "The search failed",
        "The device did not accept the connection", "No connection after the time allowed", "The connection was lost",
    };
    return n[e];
}
