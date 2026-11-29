/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Diagnostics: dense on purpose, in the pages' look. Under the top bar a line with the view's
 * name between two accent arrows (Left / Right) and a dot a view, then Settings' tiles of rows:
 * the name dim at the left, the value at the right.
 *  - Time: what svc/stats.h has counted since the first start of a firmware that keeps it;
 *  - Counts: starts, charges, games, songs heard, keys, wheel steps, and two shares;
 *  - Battery: its voltage since it was last found charged against the time the firmware ran on
 *    it (no clock: the hours it was off are not on the curve), the drop per hour, what is left
 *    at that rate, the charge before;
 *  - Hardware: the key ladder, the wheel, the pins the board reports by, the Bluetooth sound's
 *    registers, how this start went. B is one of the keys tested there: held a second, it goes
 *    back. */
#include "diagpage.h"
#include "board_ap30.h"
#include "lcd.h"
#include "pad.h"
#include "stats.h"

LV_FONT_DECLARE(ap30_font_12)
LV_FONT_DECLARE(ap30_font_14)

#define X        20             /* the tiles, as Settings' */
#define W        256
#define ROW      17
#define HEAD_Y   (PAD_TOP + 1)
#define TILE_Y   (PAD_TOP + 21)
#define EMPTY_MV 3300           /* the battery's 0 % and 100 %, as the top bar has them (ui/pad.c) */
#define FULL_MV  4150
#define P_RULE   0x2a2c33
#define P_SHADE  0x463424       /* the accent a fifth over a tile: under the battery's curve */

enum { V_TIME, V_COUNTS, V_BATTERY, V_HARDWARE, VIEWS };
static const char *const view_name[VIEWS] = { "Time", "Counts", "Battery", "Hardware" };

void (*diag_read)(struct diag_in *in);
static struct diag_in in;
static int view;
static lv_timer_t *timer;
static uint32_t b_down;                 /* the hardware view: since when B is held (0: it is not) */
static char val[8][40];

/* ---- numbers as words ---- */
static void dur(char *o, uint32_t s)    /* "12 h 05 min", "5 min 09 s" */
{
    if (s >= 3600)
        lv_snprintf(o, 40, "%u h %02u min", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
    else
        lv_snprintf(o, 40, "%u min %02u s", (unsigned)(s / 60), (unsigned)(s % 60));
}

static const char *hm(uint32_t s)       /* "5 h 20", "12 min" */
{
    static char b[3][16];
    static int k;
    char *o = b[k++ % 3];
    if (s >= 3600)
        lv_snprintf(o, 16, "%u h %02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
    else
        lv_snprintf(o, 16, "%u min", (unsigned)(s / 60));
    return o;
}

static unsigned share(uint32_t part, uint32_t whole)
{
    return whole ? (unsigned)((uint64_t)part * 100 / whole) : 0;
}

static unsigned percent(unsigned mv)
{
    return mv <= EMPTY_MV ? 0 : mv >= FULL_MV ? 100 : (mv - EMPTY_MV) * 100 / (FULL_MV - EMPTY_MV);
}

/* ---- drawing ---- */
static void head(lv_layer_t *l)
{
    int cy = HEAD_Y + 9, x = X + W - 18 - VIEWS * 10;
    pad_line(l, X + 10, cy - 5, X + 5, cy, 2, P_ACCENT);
    pad_line(l, X + 5, cy, X + 10, cy + 5, 2, P_ACCENT);
    pad_line(l, X + W - 10, cy - 5, X + W - 5, cy, 2, P_ACCENT);
    pad_line(l, X + W - 5, cy, X + W - 10, cy + 5, 2, P_ACCENT);
    pad_text(l, &ap30_font_14, P_TEXT, X + 22, HEAD_Y, 140, view_name[view], LV_TEXT_ALIGN_LEFT);
    for (int i = 0; i < VIEWS; i++, x += 10)
        pad_fill(l, x, cy - 2, 5, 5, i == view ? P_ACCENT : P_KEY, LV_RADIUS_CIRCLE);
}

static void rows(lv_layer_t *l, int y, const char *const *name, int n)
{
    pad_fill(l, X, y, W, n * ROW + 6, P_TILE, 9);
    for (int i = 0; i < n; i++) {
        int ry = y + 3 + i * ROW, nw = pad_text_width(&ap30_font_12, name[i]);
        if (i)
            pad_fill(l, X + 12, ry, W - 24, 1, P_RULE, 0);
        pad_text(l, &ap30_font_12, P_DIM, X + 12, ry, W - 24, name[i], LV_TEXT_ALIGN_LEFT);
        pad_text(l, &ap30_font_12, P_TEXT, X + 20 + nw, ry, W - 32 - nw, val[i], LV_TEXT_ALIGN_RIGHT);
    }
}

static void time_view(lv_layer_t *l)
{
    static const char *const name[] = { "Running", "Music playing", "  to Bluetooth", "Bluetooth on", "Bluetooth connected",
                                        "Games", "Screen lit", "Cable, charging" };
    static const uint8_t t[] = { ST_ON, ST_PLAY, ST_PLAY_BT, ST_BT_ON, ST_BT_LINK, ST_EMU, ST_SCREEN };
    for (int i = 0; i < 7; i++)
        dur(val[i], stats.t[t[i]]);
    lv_snprintf(val[7], 40, "%s, %s", hm(stats.t[ST_CABLE]), hm(stats.t[ST_CHARGING]));
    rows(l, TILE_Y, name, 8);
}

static void counts_view(lv_layer_t *l)
{
    static const char *const name[] = { "Starts from off", "Charges", "Games started", "Songs heard (30 s +)", "Keys pressed",
                                        "Wheel steps", "Music / running", "Of it to Bluetooth" };
    static const uint8_t n[] = { SN_STARTS, SN_CHARGES, SN_GAMES, SN_LISTENS, SN_KEYS, SN_WHEEL };
    for (int i = 0; i < 6; i++)
        lv_snprintf(val[i], 40, "%u", (unsigned)stats.n[n[i]]);
    lv_snprintf(val[6], 40, "%u %%", share(stats.t[ST_PLAY], stats.t[ST_ON]));
    lv_snprintf(val[7], 40, "%u %%", share(stats.t[ST_PLAY_BT], stats.t[ST_PLAY]));
    rows(l, TILE_Y, name, 8);
}

/* The curve in its tile: 3.3 V to 4.2 V up, the time run on the battery across. At most 64
 * pieces (a full curve has 240 points: averaged in groups), each a line over a shaded step */
#define G_H    66
#define G_X0   (X + 34)
#define G_X1   (X + W - 12)
#define G_Y0   (TILE_Y + 8)
#define G_Y1   (TILE_Y + 46)
#define G_LO   3300
#define G_HI   4200
#define G_MAX  64

static int g_y(unsigned mv)
{
    mv = mv < G_LO ? G_LO : mv > G_HI ? G_HI : mv;
    return G_Y1 - (int)((mv - G_LO) * (unsigned)(G_Y1 - G_Y0) / (G_HI - G_LO));
}

static unsigned g_point(int k, int m)   /* the average of the k-th of m groups of the curve */
{
    int n = stats.log_n, a = k * n / m, b = (k + 1) * n / m;
    unsigned s = 0;
    if (b <= a)
        b = a + 1;
    for (int i = a; i < b; i++)
        s += stats.log[i];
    return s / (unsigned)(b - a);
}

static void curve(lv_layer_t *l)
{
    char s[24];
    int n = stats.log_n, m = n < G_MAX ? n : G_MAX;
    pad_fill(l, X, TILE_Y, W, G_H, P_TILE, 9);
    pad_text(l, &ap30_font_12, P_DIM, X + 8, G_Y0 - 9, 24, "4.2", LV_TEXT_ALIGN_LEFT);
    pad_text(l, &ap30_font_12, P_DIM, X + 8, G_Y1 - 9, 24, "3.3", LV_TEXT_ALIGN_LEFT);
    pad_fill(l, G_X0, G_Y1, G_X1 - G_X0 + 1, 1, P_KEY, 0);
    if (!n) {
        pad_text(l, &ap30_font_12, P_DIM, G_X0, (G_Y0 + G_Y1) / 2 - 9, G_X1 - G_X0, "No points yet: 2 min on battery",
                 LV_TEXT_ALIGN_CENTER);
        return;
    }
    for (unsigned mv = 3500; mv < G_HI; mv += 200)          /* a dotted line every 0.2 V */
        for (int x = G_X0; x < G_X1; x += 5)
            pad_fill(l, x, g_y(mv), 2, 1, P_KEY, 0);
    int px = G_X0, py = g_y(g_point(0, m));
    for (int k = 1; k < m; k++) {
        int x = G_X0 + k * (G_X1 - G_X0) / (m - 1), y = g_y(g_point(k, m));
        pad_fill(l, px, py > y ? py : y, x - px, G_Y1 - (py > y ? py : y), P_SHADE, 0);
        pad_line(l, px, py, x, y, 2, P_ACCENT);
        px = x;
        py = y;
    }
    if (m == 1)
        pad_fill(l, G_X0 - 2, py - 2, 5, 5, P_ACCENT, LV_RADIUS_CIRCLE);
    pad_text(l, &ap30_font_12, P_DIM, G_X0, G_Y1 + 1, 30, "0", LV_TEXT_ALIGN_LEFT);
    lv_snprintf(s, sizeof s, "max %u mV", (unsigned)stats.cyc_max_mv);
    pad_text(l, &ap30_font_12, P_DIM, G_X0 + 20, G_Y1 + 1, G_X1 - G_X0 - 80, s, LV_TEXT_ALIGN_CENTER);
    pad_text(l, &ap30_font_12, P_DIM, G_X1 - 60, G_Y1 + 1, 60, hm((uint32_t)n * stats.log_step), LV_TEXT_ALIGN_RIGHT);
}

static void battery_view(lv_layer_t *l)
{
    static const char *const name[] = { "Now", "Since charge", "Drop", "Before" };
    uint32_t span = (uint32_t)stats.log_n * stats.log_step, first = stats.log_n ? stats.log[0] : 0;
    uint32_t last = stats.log_n ? stats.log[stats.log_n - 1] : 0;
    curve(l);
    lv_snprintf(val[0], 40, "%u mV, %u %%, %s", in.mv, percent(in.mv), !in.cable ? "on battery" : in.charging ? "charging" : "on the cable");
    lv_snprintf(val[1], 40, "%s, %s music", hm(stats.cyc_on), hm(stats.cyc_play));
    if (stats.log_n >= 2 && span >= 600 && first > last) {
        uint32_t rate = (first - last) * 3600 / span;            /* mV an hour */
        lv_snprintf(val[2], 40, "%u mV/h, %s left", (unsigned)rate, hm(last > EMPTY_MV && rate ? (last - EMPTY_MV) * 3600 / rate : 0));
    } else
        lv_snprintf(val[2], 40, "after 10 min on battery");
    if (stats.prev_on)
        lv_snprintf(val[3], 40, "%s, %u-%u mV", hm(stats.prev_on), (unsigned)stats.prev_first_mv, (unsigned)stats.prev_last_mv);
    else
        lv_snprintf(val[3], 40, "-");
    rows(l, TILE_Y + G_H + 3, name, 4);
}

static void hardware_view(lv_layer_t *l)
{
    static const char *const key[] = { "-", "Right", "Up", "Left", "Down", "Start", "Select", "B", "A", "(between)" };
    static const char *const name[] = { "Key", "Wheel", "Power", "Card", "Jack lines", "GRF +54 +14 +c4", "Core, screen", "Started" };
    lv_snprintf(val[0], 40, "%s  (ADC %u)", key[in.key >= 0 && in.key < 10 ? in.key : 0], in.raw);
    lv_snprintf(val[1], 40, "A%d B%d push %d", in.a, in.b, in.push);
    lv_snprintf(val[2], 40, "%u mV  USB %d  charging %d", in.mv, in.cable, in.charging);
    lv_snprintf(val[3], 40, "slot %d, %s, %u MiB", in.card_slot, in.card_ok ? "ready" : "not read", in.card_mib);
    lv_snprintf(val[4], 40, "%d %d  (1: a plug)", in.jack_a, in.jack_b);
    lv_snprintf(val[5], 40, "%x %x %x", (unsigned)in.grf[0], (unsigned)in.grf[1], (unsigned)in.grf[2]);
    lv_snprintf(val[6], 40, "%u MHz, DMA %u, %u failed", in.mhz, in.dma, in.dma_fails);
    lv_snprintf(val[7], 40, "slot %u, try %u", in.slot, in.tries);
    rows(l, TILE_Y, name, 8);
}

static void paint(lv_layer_t *l)
{
    head(l);
    if (view == V_TIME)
        time_view(l);
    else if (view == V_COUNTS)
        counts_view(l);
    else if (view == V_BATTERY)
        battery_view(l);
    else
        hardware_view(l);
}

/* ---- the page ---- */
static const struct pad_page page;

static void tick(lv_timer_t *t)
{
    static int n;
    if (pad_top() != &page) {                   /* left: the timer goes with it */
        lv_timer_delete(t);
        timer = 0;
        return;
    }
    if (diag_read)
        diag_read(&in);
    if (view == V_HARDWARE && in.key == KEY_B) {
        if (!b_down)
            b_down = lv_tick_get() | 1;
        else if (lv_tick_get() - b_down >= 1000) {
            pad_pop();
            return;
        }
    } else
        b_down = 0;
    if (pad_visible() && (view == V_HARDWARE || ++n % 5 == 0))
        pad_redraw();
}

static int key(uint32_t k)
{
    if (k == LV_KEY_LEFT || k == LV_KEY_RIGHT) {
        view = (view + (k == LV_KEY_RIGHT ? 1 : VIEWS - 1)) % VIEWS;
        pad_redraw();
        return 1;
    }
    return k == LV_KEY_ESC && view == V_HARDWARE;   /* (there: held, by the timer) */
}

static void hints(struct pad_hints *h)
{
    h->b = view == V_HARDWARE ? "Hold: back" : "Back";
}

static void describe(char *out, uint32_t max)
{
    lv_snprintf(out, max, "view %s; first row: %s", view_name[view], val[0]);
}

static const struct pad_page page = { "diagnostics", paint, key, hints, describe, 0 };

void diagpage_open(void)
{
    if (diag_read)
        diag_read(&in);
    b_down = 0;
    if (!timer)
        timer = lv_timer_create(tick, 100, 0);
    pad_push(&page);
}
