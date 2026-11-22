/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Home (ui/pad.h): a wide Music tile with Games beside it, and under them Bluetooth, the
 * equaliser and Settings. There is nothing to go back to from here, so B is free: the key bar
 * says what A and B do on the tile under the mark. */
#include "home.h"
#include "app.h"
#include "bt_link.h"
#include "btui.h"
#include "eqscreen.h"
#include "pad.h"

enum { T_MUSIC, T_GAMES, T_BT, T_EQ, T_SETTINGS, TILES };
static int sel, small = T_BT;           /* small: the tile under Music the mark was on last */

#define MX 20
#define MY (PAD_TOP + 7)
#define MW (2 * SW + 5)                 /* Music: two of the three columns */
#define MH 84
#define SY (MY + MH + 6)
#define SH 62
#define SW 82
#define SX(i) (MX + (i) * (SW + 5))

static void note(lv_layer_t *l, int x, int y, uint32_t c)       /* 36 x 40 */
{
    pad_line(l, x + 12, y + 6, x + 12, y + 30, 3, c);
    pad_line(l, x + 32, y + 2, x + 32, y + 26, 3, c);
    pad_line(l, x + 12, y + 6, x + 32, y + 2, 4, c);
    pad_fill(l, x + 2, y + 26, 12, 10, c, LV_RADIUS_CIRCLE);
    pad_fill(l, x + 22, y + 22, 12, 10, c, LV_RADIUS_CIRCLE);
}

static void icon(lv_layer_t *l, int t, int cx, int cy, uint32_t c, uint32_t bg)
{
    if (t == T_BT) {
        pad_line(l, cx, cy - 10, cx, cy + 10, 2, c);
        pad_line(l, cx, cy - 10, cx + 6, cy - 5, 2, c);
        pad_line(l, cx + 6, cy - 5, cx - 6, cy + 5, 2, c);
        pad_line(l, cx, cy + 10, cx + 6, cy + 5, 2, c);
        pad_line(l, cx + 6, cy + 5, cx - 6, cy - 5, 2, c);
    } else if (t == T_EQ) {                     /* five bars, a curve's shape */
        static const int8_t tall[5] = { 10, 18, 12, 20, 8 };
        for (int k = 0; k < 5; k++)
            pad_fill(l, cx - 12 + k * 5, cy + 10 - tall[k], 3, tall[k], c, 0);
    } else if (t == T_GAMES) {
        pad_fill(l, cx - 14, cy - 8, 28, 16, c, 8);
        pad_fill(l, cx - 10, cy - 1, 7, 2, bg, 0);
        pad_fill(l, cx - 8, cy - 3, 2, 7, bg, 0);
        pad_fill(l, cx + 4, cy - 3, 3, 3, bg, LV_RADIUS_CIRCLE);
        pad_fill(l, cx + 8, cy + 1, 3, 3, bg, LV_RADIUS_CIRCLE);
    } else {
        for (int k = 0; k < 3; k++) {
            int y = cy - 7 + k * 7, knob = cx - 6 + (k == 1 ? -2 : k == 2 ? 3 : 8);
            pad_fill(l, cx - 12, y, 24, 2, c, 0);
            pad_fill(l, knob - 3, y - 2, 6, 6, c, LV_RADIUS_CIRCLE);
        }
    }
}

static const char *tile_name(int t)
{
    return t == T_BT ? "Bluetooth" : t == T_GAMES ? "Games" : t == T_EQ ? "Equaliser" : "Settings";
}

/* What B does on the Bluetooth tile: the module on or off */
static const char *bt_b(void)
{
    if (!app_bt)
        return 0;
    return bt_get()->state == BT_OFF ? "Switch on" : "Switch off";
}

static void paint(lv_layer_t *l)
{
    char s[48];
    int on = sel == T_MUSIC;
    uint32_t fg = on ? P_ON_ACC : P_TEXT;

    pad_fill(l, MX, MY, MW, MH, on ? P_ACCENT : P_TILE, 12);
    note(l, MX + 14, MY + 22, fg);
    pad_text(l, &ap30_font_20, fg, MX + 62, MY + 20, MW - 68, "Music", LV_TEXT_ALIGN_LEFT);
    lv_snprintf(s, sizeof s, "%u songs", (unsigned)app_song_count());
    pad_text(l, &ap30_font_12, on ? P_ON_ACC : P_DIM, MX + 62, MY + 46, MW - 68, s, LV_TEXT_ALIGN_LEFT);
    for (int t = T_GAMES; t <= T_SETTINGS; t++) {
        int top = t == T_GAMES, x = SX(top ? 2 : t - T_BT), y = top ? MY : SY, h = top ? MH : SH, here = sel == t;
        pad_fill(l, x, y, SW, h, here ? P_ACCENT : P_TILE, 10);
        icon(l, t, x + SW / 2, y + h / 2 - 9, here ? P_ON_ACC : P_TEXT, here ? P_ACCENT : P_TILE);
        pad_text(l, &ap30_font_12, here ? P_ON_ACC : P_TEXT, x, y + h / 2 + 9, SW, tile_name(t), LV_TEXT_ALIGN_CENTER);
    }
}

static void hints(struct pad_hints *h)
{
    if (sel == T_MUSIC) {
        h->a = app_browse_name();
        h->b = "Favourites";
        h->select = PAD_I_SHUFFLE;
    } else {
        h->a = "Open";
        h->b = sel == T_BT ? bt_b() : 0;
    }
}

/* Music lies over the first two columns, Games is the third; under them one tile a column */
static int key(uint32_t k)
{
    switch (k) {
    case LV_KEY_UP:
        if (sel >= T_BT) {
            small = sel;
            sel = sel == T_SETTINGS ? T_GAMES : T_MUSIC;
        }
        break;
    case LV_KEY_DOWN:
        if (sel == T_MUSIC)
            sel = small == T_SETTINGS ? T_BT : small;
        else if (sel == T_GAMES)
            sel = T_SETTINGS;
        break;
    case LV_KEY_LEFT:
        if (sel == T_GAMES)
            sel = T_MUSIC;
        else if (sel > T_BT)
            sel--;
        break;
    case LV_KEY_RIGHT:
        if (sel == T_MUSIC)
            sel = T_GAMES;
        else if (sel >= T_BT && sel < T_SETTINGS)
            sel++;
        break;
    case LV_KEY_ENTER:
        if (sel == T_MUSIC)
            app_open_browse();
        else if (sel == T_BT)
            app_open_bluetooth();
        else if (sel == T_GAMES)
            app_open_games();
        else if (sel == T_SETTINGS)
            app_open_settings();
        else if (app_eq)
            eqs_show();
        else
            pad_message("Not in this build");
        return 1;
    case LV_KEY_ESC:                            /* B: the tile's second job; never "back" here */
        if (sel == T_MUSIC)
            app_open_favourites();
        else if (sel == T_BT && app_bt)
            btui_toggle();
        return 1;
    case LV_KEY_END:
        if (sel == T_MUSIC)
            app_shuffle_all();
        return 1;
    default:
        return 0;
    }
    pad_redraw();
    return 1;
}

static void describe(char *out, uint32_t max)
{
    lv_snprintf(out, max, "mark on %s; Music: %u songs, A=%s B=Favourites", sel == T_MUSIC ? "Music" : tile_name(sel),
                (unsigned)app_song_count(), app_browse_name());
}

static const struct pad_page page = { "home", paint, key, hints, describe, 0 };

void home_push(void)
{
    pad_push(&page);
}
