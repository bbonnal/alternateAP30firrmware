/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "btui.h"
#include "pad.h"
#include "app.h"
#include "bt_link.h"
#include "bt_store.h"
#include "settings.h"
#include "lvgl.h"
#include "nowplay.h"
#include "vlist.h"

const struct app_bt *app_bt;

/* The rows of the list depend on the state; they are laid out again at every change */
enum { R_POWER, R_PEER, R_END, R_LAST, R_SCAN, R_ERROR, R_FORGET, R_UNKNOWN, R_FOUND };
static uint8_t rows[8 + BT_KNOWN_MAX + BT_FOUND_MAX];
static uint32_t nrows;
static struct bt_dev known[BT_KNOWN_MAX];       /* BT.TXT: the first one is "Connect"'s, the others listed */
static int nknown, store_read, save_due, my_depth;
static char last_unknown[40];
static enum bt_state shown_state;
static enum bt_error shown_error;

/* (the page further down, and what the code before it needs of it) */
#define FOCUS_NONE 0xff
#define FOCUS_BUG  0xfe             /* the small button that opens the log */
#define IS_DEV(f)  ((f) >= R_FOUND && (f) < FOCUS_BUG)
static uint8_t focus = FOCUS_NONE;      /* the page's mark: a row's kind (R_...), or FOCUS_NONE */
static const struct pad_page bt_page;
static void focus_fix(void);
static void say(const char *text);
static void log_text(const char *text);
static void log_send(const uint8_t *p, uint32_t n);
static void log_open(void);

static uint32_t now(void)
{
    return lv_tick_get();
}

static const char *dev_name(const struct bt_dev *d)
{
    static char hex[20];
    if (d->name[0])
        return d->name;
    /* the module gives the address lowest byte first (given in that order, it paged the laptop) */
    lv_snprintf(hex, sizeof hex, "%02x:%02x:%02x:%02x:%02x:%02x", d->addr[5], d->addr[4], d->addr[3], d->addr[2],
                d->addr[1], d->addr[0]);
    return hex;
}

static void load(void)
{
    nknown = bt_store_load(known, BT_KNOWN_MAX);
    if (nknown < 0)
        nknown = 0;
}

/* The devices listed: the known ones but the first (it has its own "Connect"), then those found */
static int ndevs(void)
{
    return (nknown > 1 ? nknown - 1 : 0) + bt_get()->nfound;
}

static const struct bt_dev *dev_at(int i)
{
    int k = nknown > 1 ? nknown - 1 : 0;
    return i < k ? &known[i + 1] : &bt_get()->found[i - k];
}

/* A device connected goes to the top of the known ones; a name given by hand is kept */
static void remember(const struct bt_dev *d)
{
    struct bt_dev top = *d;
    int j = 0;
    while (j < nknown && lv_memcmp(known[j].addr, d->addr, 6))
        j++;
    if (j < nknown && known[j].name[0])
        lv_memcpy(top.name, known[j].name, sizeof top.name);
    if (j == nknown && nknown < BT_KNOWN_MAX)
        nknown++;
    if (j == nknown)
        j--;                                    /* full: the last one goes */
    lv_memmove(&known[1], &known[0], (uint32_t)j * sizeof known[0]);
    known[0] = top;
    save_due = 1;
}

static void layout(void)
{
    const struct bt_status *s = bt_get();
    nrows = 0;
    rows[nrows++] = R_POWER;
    if (s->state == BT_CONNECTING || s->state == BT_CONNECTED) {
        rows[nrows++] = R_PEER;
        rows[nrows++] = R_END;
    }
    if (s->state == BT_IDLE && nknown)
        rows[nrows++] = R_LAST;
    if (s->state == BT_IDLE || s->state == BT_SCANNING) {
        rows[nrows++] = R_SCAN;
        for (int i = 0; i < ndevs(); i++)
            rows[nrows++] = (uint8_t)(R_FOUND + i);
    }
    if (s->error != BT_OK && (s->state == BT_OFF || s->state == BT_IDLE || s->state == BT_CONNECTING))
        rows[nrows++] = R_ERROR;
    if (s->state == BT_IDLE && nknown)
        rows[nrows++] = R_FORGET;
    if (s->unknown && s->state != BT_OFF)
        rows[nrows++] = R_UNKNOWN;
}

static uint32_t count(const struct vl_source *src)
{
    (void)src;
    layout();
    return nrows;
}

static void item(const struct vl_source *src, uint32_t i, char *main_, char *sub)
{
    const struct bt_status *s = bt_get();
    (void)src;
    layout();
    if (i >= nrows)
        return;
    switch (rows[i]) {
    case R_POWER:
        lv_snprintf(main_, VL_TEXT_MAX, "Bluetooth");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", s->state == BT_OFF ? "Off" : s->state == BT_STARTING ? "Starting" : "On");
        break;
    case R_PEER:
        if (s->have_peer && !s->incoming)
            lv_snprintf(main_, VL_TEXT_MAX, "%s", dev_name(&s->peer));
        else
            lv_snprintf(main_, VL_TEXT_MAX, "A device");
        if (s->state == BT_CONNECTED)
            lv_snprintf(sub, VL_TEXT_MAX, "Connected");
        else if (s->attempt > 1)
            lv_snprintf(sub, VL_TEXT_MAX, "Try %d", s->attempt);
        else
            lv_snprintf(sub, VL_TEXT_MAX, "Connecting");
        break;
    case R_END:
        lv_snprintf(main_, VL_TEXT_MAX, "%s", s->state == BT_CONNECTED ? "Disconnect" : "Cancel");
        break;
    case R_LAST:
        lv_snprintf(main_, VL_TEXT_MAX, "Connect to %s", dev_name(&known[0]));
        break;
    case R_SCAN:
        if (s->state == BT_SCANNING) {
            lv_snprintf(main_, VL_TEXT_MAX, "Searching");
            lv_snprintf(sub, VL_TEXT_MAX, "Stop");
        } else {
            lv_snprintf(main_, VL_TEXT_MAX, "Search for devices");
        }
        break;
    case R_ERROR:
        lv_snprintf(main_, VL_TEXT_MAX, "%s", bt_error_text(s->error));
        break;
    case R_FORGET:
        lv_snprintf(main_, VL_TEXT_MAX, "Forget %s", dev_name(&known[0]));
        break;
    case R_UNKNOWN:                             /* the last one as it came: something to read out, or to
                                                 * photograph, when it happens in a car */
        lv_snprintf(main_, VL_TEXT_MAX, "Not understood: %s", last_unknown);
        lv_snprintf(sub, VL_TEXT_MAX, "%u", (unsigned)s->unknown);
        break;
    default:
        if (rows[i] - R_FOUND < ndevs())
            lv_snprintf(main_, VL_TEXT_MAX, "%s", dev_name(dev_at(rows[i] - R_FOUND)));
        break;
    }
}

/* The user switches Bluetooth on or off: remembered, so that it is the same at the next start
 * (the module switched off for another application, or for being unused, does not change it) */
static void user_power(int on)
{
    settings.bt_on = (uint8_t)on;
    app_settings_changed();
    if (on)
        bt_on(now(), nknown ? &known[0] : 0);
    else
        bt_off();
}

static void open(const struct vl_source *src, uint32_t i)
{
    const struct bt_status *s = bt_get();
    (void)src;
    layout();
    if (i >= nrows)
        return;
    switch (rows[i]) {
    case R_POWER:
        user_power(s->state == BT_OFF);
        break;
    case R_END:
        bt_disconnect(now());
        break;
    case R_LAST:
        bt_connect(&known[0], now());
        break;
    case R_SCAN:
        if (s->state == BT_SCANNING)
            bt_scan_stop(now());
        else
            bt_scan(now());
        break;
    case R_FORGET:
        lv_memmove(&known[0], &known[1], (uint32_t)--nknown * sizeof known[0]);
        if (bt_store_save(known, nknown))
            say("Could not be written");
        pad_redraw();
        break;
    case R_PEER:
    case R_ERROR:
    case R_UNKNOWN:
        break;
    default:
        if (rows[i] - R_FOUND < ndevs())
            bt_connect(dev_at(rows[i] - R_FOUND), now());
        break;
    }
}

static void say(const char *text)
{
    if (np_visible())
        np_message(text);
    else if (pad_visible())
        pad_message(text);
    else
        vl_message(text);
}

static void on_event(enum bt_event e, const struct bt_frame *f)
{
    if (pad_visible())
        pad_redraw();                           /* (the top bar's mark, Home's tile) */
    static char m[VL_TEXT_MAX];
    const struct bt_status *s = bt_get();
    int state = 0;
    uint32_t track, ms, len;
    (void)f;

    if (app_player)
        app_player->get(&state, &track, &ms, &len);
    switch (e) {
    case BT_EV_STATE:
        /* (the name may come one poll after the link) */
        if (s->state == BT_CONNECTED && s->have_peer && s->peer.name[0] &&
            !(nknown && !lv_memcmp(known[0].addr, s->peer.addr, 6) && known[0].name[0]))
            remember(&s->peer);
        if (s->state != shown_state || s->error != shown_error) {
            log_text(s->error != BT_OK && s->error != shown_error ? bt_error_text(s->error) : bt_state_name(s->state));
            if (s->state == BT_CONNECTED && shown_state != BT_CONNECTED) {
                lv_snprintf(m, sizeof m, "Bluetooth: connected");
                say(m);
            } else if (s->error != BT_OK && s->error != shown_error) {
                say(bt_error_text(s->error));
            }
            /* a link begins while our list is shown: its line is selected, not "Cancel" (a second
             * press of A must not end what the first one started) */
            if (s->state == BT_CONNECTING && shown_state != BT_CONNECTING && shown_state != BT_CONNECTED)
                focus = FOCUS_NONE;
            shown_state = s->state;
            shown_error = s->error;
        }
        /* fall through */
    case BT_EV_UNKNOWN:
        if (e == BT_EV_UNKNOWN && f) {          /* text as it is, other bytes as two hex digits */
            uint32_t k = 0;
            for (uint32_t i = 0; i < f->raw_n && k + 4 < sizeof last_unknown; i++)
                if (f->raw[i] >= 0x20 && f->raw[i] < 0x7f)
                    last_unknown[k++] = (char)f->raw[i];
                else
                    k += (uint32_t)lv_snprintf(last_unknown + k, 4, "<%02x", f->raw[i]);
            last_unknown[k] = 0;
        }
        /* fall through */
    case BT_EV_FOUND:
        if (pad_top() == &bt_page)
            focus_fix();
        break;
    case BT_EV_PLAY:
        if (state == 2)
            app_player->toggle();
        break;
    case BT_EV_PAUSE:
        if (state == 1)
            app_player->toggle();
        break;
    case BT_EV_NEXT:
        if (state)
            app_player->next();
        break;
    case BT_EV_PREV:
        if (state)
            app_player->prev();
        break;
    }
    if (e >= BT_EV_PLAY && e <= BT_EV_PREV)
        app_tick();
}

static struct bt_io io;

void btui_init(void)
{
    if (!app_bt)
        return;
    io.power = app_bt->power;
    io.send = log_send;
    io.event = on_event;
    struct bt_cfg c = bt_cfg_default;
    c.connect_tries = 4;                        /* a car's code typed late or wrong: tried again */
    c.idle_off_ms = 600000;                     /* ten minutes on and unconnected: time for a car to find it */
    bt_init(&io, &c);
    shown_state = BT_OFF;
    shown_error = BT_OK;
    my_depth = -1;
    if (settings.bt_on) {                       /* left on: it comes back by itself, with its device */
        store_read = 1;
        load();
        bt_resume(now(), nknown ? &known[0] : 0);
    }
}

/* ---- the log: what the module was sent and what it said, and what the link made of it ----
 * The last lines, kept in RAM, with the seconds since the player started: a page of its own
 * shows them (the bug on the Bluetooth page). State polls and an answer equal to the one
 * before are left out, or nothing else would ever be seen. */
#define LOG_LINES 16
#define LOG_SHOWN 7
static char log_lines[LOG_LINES][38];
static uint32_t log_n, log_top;         /* lines ever written; the first one shown, from the newest back */

static void log_line(char dir, const uint8_t *p, uint32_t n)
{
    char *o = log_lines[log_n % LOG_LINES];
    uint32_t k = (uint32_t)lv_snprintf(o, sizeof log_lines[0], "%u %c ", (unsigned)(now() / 1000), dir);
    for (uint32_t i = 0; i < n && k + 4 < sizeof log_lines[0]; i++)
        if (p[i] >= 0x20 && p[i] < 0x7f)
            o[k++] = (char)p[i];
        else if (p[i] || i + 1 < n)             /* (not the 0 that ends a command) */
            k += (uint32_t)lv_snprintf(o + k, 4, "<%02x", p[i]);
    o[k] = 0;
    log_n++;
    if (pad_top() && !lv_strcmp(pad_top()->name, "bluetooth log"))
        pad_redraw();
}

static void log_text(const char *text)
{
    log_line('=', (const uint8_t *)text, lv_strlen(text));
}

static void log_send(const uint8_t *p, uint32_t n)
{
    if (!(n >= 2 && p[1] == 'Q'))
        log_line('>', p, n);
    app_bt->send(p, n);
}

static void log_rx(const uint8_t *p, uint32_t n)
{
    static uint8_t prev[24];
    static uint32_t prev_n;
    if (n == prev_n && n <= sizeof prev && !lv_memcmp(p, prev, n))
        return;
    prev_n = n;
    lv_memcpy(prev, p, n < sizeof prev ? n : sizeof prev);
    log_line('<', p, n);
}

static void log_paint(lv_layer_t *l)
{
    uint32_t have = log_n < LOG_LINES ? log_n : LOG_LINES;
    pad_text(l, &ap30_font_12, P_DIM, 14, PAD_TOP + 2, 200, "Bluetooth log   > sent   < received", LV_TEXT_ALIGN_LEFT);
    if (!have)
        pad_text(l, &ap30_font_12, P_DIM, 14, PAD_TOP + 60, 260, "Nothing yet: switch Bluetooth on", LV_TEXT_ALIGN_LEFT);
    for (uint32_t r = 0; r < LOG_SHOWN && r + log_top < have; r++) {     /* the newest at the bottom */
        uint32_t i = log_n - 1 - log_top - r;
        pad_text(l, &ap30_font_12, P_TEXT, 14, PAD_BOTTOM - 22 - (int)r * 20, 268, log_lines[i % LOG_LINES], LV_TEXT_ALIGN_LEFT);
    }
}

static int log_key(uint32_t k)
{
    uint32_t have = log_n < LOG_LINES ? log_n : LOG_LINES;
    if (k == LV_KEY_UP && log_top + LOG_SHOWN < have)
        log_top++;
    else if (k == LV_KEY_DOWN && log_top)
        log_top--;
    else if (k != LV_KEY_UP && k != LV_KEY_DOWN)
        return k != LV_KEY_ESC;                 /* (B: back; the other keys do nothing here) */
    pad_redraw();
    return 1;
}

static void log_hints(struct pad_hints *h)
{
    h->b = "Back";
}

static void log_describe(char *out, uint32_t max)
{
    uint32_t have = log_n < LOG_LINES ? log_n : LOG_LINES, n = 0;
    for (uint32_t r = have; r-- > 0 && n < max;)
        n += (uint32_t)lv_snprintf(out + n, max - n, "%s / ", log_lines[(log_n - 1 - r) % LOG_LINES]);
}

static const struct pad_page log_page = { "bluetooth log", log_paint, log_key, log_hints, log_describe, 0 };

static void log_open(void)
{
    log_top = 0;
    pad_push(&log_page);
}

/* ---- the page (ui/pad.h) ----
 * On top the device and what the link does; under it up to three things to do, side by side;
 * under those the devices a search found. The mark is on a thing to do or on a device found;
 * Left and Right go along the things to do, Down into the devices. When a connection begins
 * the mark is on nothing, so that a second A cannot cancel what the first one started.
 * Select switches Bluetooth on or off. */
#define PX    20
#define PW    256
#define TILE_Y (PAD_TOP + 60)
#define TILE_H 40
#define DEV_Y (TILE_Y + TILE_H + 6)
#define DEV_H 20
#define DEVS  3
static uint32_t dev_top;

static int is_tile(uint8_t kind)
{
    return kind == R_END || kind == R_LAST || kind == R_SCAN || kind == R_FORGET;
}

/* The things to do, in their order; the first one switches Bluetooth on when it is off */
static uint32_t tiles(uint8_t *out)
{
    uint32_t n = 0;
    layout();
    if (bt_get()->state == BT_OFF)
        out[n++] = R_POWER;
    for (uint32_t i = 0; i < nrows && n < 3; i++)
        if (is_tile(rows[i]))
            out[n++] = rows[i];
    return n;
}

static const char *tile_word(uint8_t kind)
{
    const struct bt_status *s = bt_get();
    return kind == R_POWER ? "Switch on" : kind == R_END ? s->state == BT_CONNECTED ? "Disconnect" : "Cancel" :
           kind == R_LAST ? "Connect" : kind == R_SCAN ? s->state == BT_SCANNING ? "Stop" : "Search" : "Forget it";
}

/* The mark stays on something that is still there */
static void focus_fix(void)
{
    const struct bt_status *s = bt_get();
    uint8_t t[3];
    uint32_t n = tiles(t);
    if (focus == FOCUS_NONE || focus == FOCUS_BUG)
        return;
    if (IS_DEV(focus) && focus - R_FOUND < ndevs() && (s->state == BT_IDLE || s->state == BT_SCANNING))
        return;
    for (uint32_t i = 0; i < n; i++)
        if (t[i] == focus)
            return;
    focus = n ? t[0] : FOCUS_NONE;
}

static void bt_paint(lv_layer_t *l)
{
    static char name[40];
    const struct bt_status *s = bt_get();
    uint8_t t[3];
    uint32_t n = tiles(t);
    int linked = s->state == BT_CONNECTED, busy = s->state == BT_CONNECTING || linked;
    const char *word = s->state == BT_OFF ? "OFF" : s->state == BT_STARTING ? "STARTING" : s->state == BT_SCANNING ? "SEARCHING" :
                       linked ? "CONNECTED" : busy ? "CONNECTING" : "ON";
    const char *sub = "";
    char tries[16];

    /* the device: a headphone in a disc, its state, its name, a line under it */
    pad_fill(l, PX + 2, PAD_TOP + 8, 44, 44, linked ? P_LINK : P_KEY, LV_RADIUS_CIRCLE);
    pad_frame(l, PX + 13, PAD_TOP + 19, 22, 26, linked ? P_BG : P_DIM, 11, 3);
    pad_fill(l, PX + 12, PAD_TOP + 34, 24, 14, linked ? P_LINK : P_KEY, 0);
    pad_fill(l, PX + 11, PAD_TOP + 30, 6, 11, linked ? P_BG : P_DIM, 2);
    pad_fill(l, PX + 31, PAD_TOP + 30, 6, 11, linked ? P_BG : P_DIM, 2);
    if (s->state == BT_CONNECTING && s->attempt > 1) {
        lv_snprintf(tries, sizeof tries, "TRY %d", s->attempt);
        word = tries;
    }
    pad_text(l, &ap30_font_12, linked ? P_LINK : P_DIM, PX + 56, PAD_TOP + 5, PW - 60, word, LV_TEXT_ALIGN_LEFT);
    if (busy)
        pad_fit(name, sizeof name, s->have_peer && !s->incoming ? dev_name(&s->peer) : "A device", &ap30_font_20, PW - 96);
    else
        pad_fit(name, sizeof name, nknown ? dev_name(&known[0]) : "No device yet", &ap30_font_20, PW - 96);
    pad_text(l, &ap30_font_20, busy || nknown ? P_TEXT : P_DIM, PX + 56, PAD_TOP + 18, PW - 96, name, LV_TEXT_ALIGN_LEFT);
    pad_fill(l, PX + PW - 30, PAD_TOP + 10, 30, 30, focus == FOCUS_BUG ? P_ACCENT : P_TILE, 8);        /* the log */
    pad_icon(l, PAD_I_BUG[0], PX + PW - 22, PAD_TOP + 25, focus == FOCUS_BUG ? P_ON_ACC : P_DIM);
    if (s->error != BT_OK && (s->state == BT_OFF || s->state == BT_IDLE || s->state == BT_CONNECTING))
        sub = bt_error_text(s->error);
    else if (s->unknown && s->state != BT_OFF) {
        lv_snprintf(name, sizeof name, "Not understood: %s", last_unknown);
        sub = name;
    } else if (linked)
        sub = "The music plays there";
    pad_text(l, &ap30_font_12, P_DIM, PX + 56, PAD_TOP + 41, PW - 60, sub, LV_TEXT_ALIGN_LEFT);

    for (uint32_t i = 0; i < n; i++) {          /* the things to do */
        int w = (PW - (int)(n - 1) * 6) / (int)n, x = PX + (int)i * (w + 6), here = focus == t[i];
        pad_fill(l, x, TILE_Y, w, TILE_H, here ? P_ACCENT : P_TILE, 9);
        pad_text(l, &ap30_font_14, here ? P_ON_ACC : P_TEXT, x, TILE_Y + 10, w, tile_word(t[i]), LV_TEXT_ALIGN_CENTER);
    }
    if (s->state == BT_IDLE || s->state == BT_SCANNING)         /* the devices found */
        for (uint32_t r = 0; r < DEVS && dev_top + r < (uint32_t)ndevs(); r++) {
            int y = DEV_Y + (int)r * DEV_H, here = focus == R_FOUND + dev_top + r;
            if (here)
                pad_fill(l, PX, y, PW, DEV_H - 1, P_ACCENT, 6);
            pad_fit(name, sizeof name, dev_name(dev_at(dev_top + r)), &ap30_font_12, PW - 20);
            pad_text(l, &ap30_font_12, here ? P_ON_ACC : P_TEXT, PX + 10, y + 1, PW - 20, name, LV_TEXT_ALIGN_LEFT);
        }
}

static void bt_hints(struct pad_hints *h)
{
    h->a = focus == FOCUS_NONE ? 0 : focus == FOCUS_BUG ? "Log" : IS_DEV(focus) ? "Connect" : "Do it";
    h->b = "Back";
    h->select = bt_get()->state == BT_OFF ? "Bluetooth on" : "Bluetooth off";
}

static void bt_act(uint8_t kind)
{
    layout();
    for (uint32_t i = 0; i < nrows; i++)
        if (rows[i] == kind) {
            open(0, i);
            return;
        }
}

static int bt_key(uint32_t k)
{
    const struct bt_status *s = bt_get();
    uint8_t t[3];
    uint32_t n = tiles(t), at = 0;
    int found = s->state == BT_IDLE || s->state == BT_SCANNING ? ndevs() : 0;

    focus_fix();
    while (at < n && t[at] != focus)
        at++;
    switch (k) {
    case LV_KEY_LEFT:
        if (focus == FOCUS_NONE || focus == FOCUS_BUG || IS_DEV(focus))
            focus = n ? t[0] : FOCUS_NONE;
        else if (at > 0 && at < n)
            focus = t[at - 1];
        break;
    case LV_KEY_RIGHT:
        if (focus == FOCUS_NONE || focus == FOCUS_BUG || IS_DEV(focus))
            focus = n ? t[n - 1] : FOCUS_NONE;
        else if (at + 1 < n)
            focus = t[at + 1];
        break;
    case LV_KEY_DOWN:
        if (IS_DEV(focus)) {
            if (focus - R_FOUND + 1 < found)
                focus++;
        } else if (focus == FOCUS_BUG)
            focus = n ? t[0] : FOCUS_NONE;
        else if (found)
            focus = R_FOUND;
        else if (focus == FOCUS_NONE && n)
            focus = t[0];
        break;
    case LV_KEY_UP:
        if (IS_DEV(focus)) {
            if (focus > R_FOUND)
                focus--;
            else
                focus = n ? t[0] : FOCUS_NONE;
        } else                                  /* up from the things to do: the log's button */
            focus = FOCUS_BUG;
        break;
    case LV_KEY_ENTER:
        if (focus == FOCUS_BUG)
            log_open();
        else if (focus != FOCUS_NONE)
            bt_act(focus);
        break;
    case LV_KEY_END:
        btui_toggle();
        break;
    default:
        return 0;
    }
    if (IS_DEV(focus)) {
        uint32_t i = focus - R_FOUND;
        if (i < dev_top)
            dev_top = i;
        if (i >= dev_top + DEVS)
            dev_top = i - DEVS + 1;
    } else
        dev_top = 0;
    focus_fix();
    pad_redraw();
    return 1;
}

/* What the page shows, as the list it replaced said it: the tests read this */
static void bt_describe(char *out, uint32_t max)
{
    static char a[VL_TEXT_MAX], b[VL_TEXT_MAX];
    uint32_t n = 0;
    layout();
    for (uint32_t i = 0; i < nrows && n < max; i++) {
        a[0] = b[0] = 0;
        item(0, i, a, b);
        n += (uint32_t)lv_snprintf(out + n, max - n, b[0] ? "%s=%s / " : "%s%s / ", a, b);
    }
    if (n < max)
        lv_snprintf(out + n, max - n, "mark=%s", focus == FOCUS_NONE ? "none" : focus == FOCUS_BUG ? "log" : IS_DEV(focus) ? "device" : tile_word(focus));
}

static const struct pad_page bt_page = { "bluetooth", bt_paint, bt_key, bt_hints, bt_describe, 0 };

/* The module on or off, from a page (Home's tile) */
void btui_toggle(void)
{
    if (!app_bt)
        return;
    if (!store_read) {
        store_read = 1;
        load();
    }
    user_power(bt_get()->state == BT_OFF);
    pad_redraw();
}

void btui_open(void)
{
    static const struct vl_source src = { "Bluetooth", count, item, open, 0, 0, 0 };
    if (!app_bt)
        return;
    if (!store_read) {                          /* at the first visit: not a file read at every start */
        store_read = 1;
        load();
    }
    (void)src;
    focus = 0;                                  /* (not a tile: the first thing to do is taken) */
    focus_fix();
    pad_push(&bt_page);
}

void btui_rx(const uint8_t *p, uint32_t n)
{
    if (app_bt) {
        log_rx(p, n);
        bt_rx(p, n, now());
    }
}

void btui_service(void)
{
    static uint32_t t_play;
    if (!app_bt)
        return;
    bt_tick(now());
    if (save_due) {
        save_due = 0;
        bt_store_save(known, nknown);       /* (a read-only volume, the simulator: not kept) */
    }
    if (app_player && now() - t_play >= 250) {
        int state = 0;
        uint32_t track, ms, len;
        t_play = now();
        app_player->get(&state, &track, &ms, &len);
        bt_playing(state == 1);
    }
}

void btui_off(void)
{
    if (app_bt)
        bt_off();
}

const char *btui_summary(void)
{
    const struct bt_status *s;
    if (!app_bt)
        return "";
    s = bt_get();
    if (s->state == BT_CONNECTED && s->have_peer)
        return dev_name(&s->peer);
    return s->state == BT_IDLE ? "On" : bt_state_name(s->state);
}
