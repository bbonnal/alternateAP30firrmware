/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "eqscreen.h"
#include "pad.h"
#include "eq_feed.h"
#include "app.h"
#include "lvgl.h"
#include "settings.h"
#include "status.h"
#include "theme.h"
#include "vlist.h"

LV_FONT_DECLARE(ap30_font_12)
LV_FONT_DECLARE(ap30_font_20)

void (*app_eq)(const struct eq_curve *c);
int (*app_eq_state)(void);

#define POINTS  65                      /* every 4 pixels */
#define G_X     28
#define G_W     256
#define G_MID   120                     /* 0 dB */
#define NAME_Y  (PAD_TOP + 4)
#define INFO_Y  (G_MID + 12 * G_DB + 17)
#define G_DB    4                       /* pixels a dB */
#define DRAW_HZ 48000                   /* the curve is drawn as it is at this rate */

/* LVGL's memory is nearly all in use by the lists and the play screen: this screen is a few
 * labels and one object that paints the whole graph itself, made when shown and deleted after. */
#define NEEDS   3000                    /* bytes of LVGL's memory asked for before it is built */
static lv_obj_t *scr, *keys, *name, *graph, *info, *foot, *top_bar, *key_bar;
static char info_text[64];
static int8_t curve_y[POINTS];          /* the curve, in pixels above 0 dB */
static int editing, band;
static lv_timer_t *watch;                 /* while the screen shows: the state follows the tracks */
static int state_shown;

static unsigned which(void)
{
    return settings.eq_preset > eq_preset_count ? 0 : settings.eq_preset;
}

static void curve(struct eq_curve *c)
{
    if (which() == eq_preset_count)
        eq_custom_curve(settings.eq_gain, c);
    else
        *c = eq_presets[which()].curve;
}

const char *eqs_name(void)
{
    return which() == eq_preset_count ? "My own" : eq_presets[which()].name;
}

void eqs_apply(void)
{
    struct eq_curve c;
    curve(&c);
    if (app_eq)
        app_eq(&c);
}

int eqs_visible(void)
{
    return scr != 0;
}

/* 20 Hz at 0, 20 kHz at G_W: three decades */
static int x_of(unsigned hz)
{
    int x = 0;
    unsigned f = 20000;                 /* f = 20 * 1000^(x / G_W), in thousandths of a hertz */
    while (x < G_W && (uint64_t)f * 1027352 / 1000000 <= (uint64_t)hz * 1000) {   /* 1000^(1/256) */
        f = (unsigned)((uint64_t)f * 1027352 / 1000000);
        x++;
    }
    return x;
}

static void draw(void)
{
    static char t[64];
    struct eq_curve c;
    struct eq_coefs k;
    double f = 20.0;
    int custom = which() == eq_preset_count;

    curve(&c);
    eq_design(&c, DRAW_HZ, EQ_MAX_BANDS, &k);
    for (int i = 0; i < POINTS; i++) {
        double db = eq_response_db(&k, DRAW_HZ, f, 0);
        db = db > 12.5 ? 12.5 : db < -12.5 ? -12.5 : db;
        curve_y[i] = (int8_t)(db * G_DB + (db < 0 ? -0.5 : 0.5));
        f *= 1.1139738599948024;        /* 1000^(1/64) */
    }
    lv_obj_invalidate(graph);
    lv_obj_invalidate(key_bar);
    lv_label_set_text_fmt(name, "<  %s  >", eqs_name());
    if (editing) {
        lv_snprintf(t, sizeof t, "%u Hz   %s%d dB", (unsigned)eq_custom_hz[band], settings.eq_gain[band] > 0 ? "+" : "",
                    (int)settings.eq_gain[band]);
        lv_label_set_text(foot, "Left/Right band   Up/Down gain   B done");
    } else {
        /* a boost needs room: the whole is turned down by as much as the largest one */
        int room = 0;
        for (int32_t pre = k.pre; pre < (int32_t)(1 << 30) && room < 400; room++)      /* tenths of a dB */
            pre = (int32_t)((int64_t)pre * 1086160398 >> 30);                          /* 10^(0.1 / 20) */
        state_shown = app_eq_state ? app_eq_state() : EQF_OFF;
        if (!k.n)
            lv_snprintf(t, sizeof t, "%s", which() ? "Flat" : "Nothing is changed");
        else if (state_shown == EQF_TOO_FAST)   /* the sound path left this track alone */
            lv_snprintf(t, sizeof t, "Not used at this track's rate");
        else if (room)
            lv_snprintf(t, sizeof t, "Level -%d.%d dB, to make room", room / 10, room % 10);
        else
            lv_snprintf(t, sizeof t, "Level unchanged");
        lv_label_set_text(foot, custom ? "Left/Right curve   A bands   B back" : "Left/Right curve   B back");
    }
    lv_label_set_text(info, t);
    lv_snprintf(info_text, sizeof info_text, "%s", t);
}

static void watch_cb(lv_timer_t *t)
{
    (void)t;
    if (!editing && app_eq_state && app_eq_state() != state_shown)
        draw();
}

static void changed(void)
{
    eqs_apply();
    app_settings_changed();
    draw();
}

static int from_pad;                    /* opened from a page of ui/pad.h: back there */

static void leave(void)
{
    lv_obj_t *old = scr;
    scr = 0;
    editing = 0;
    if (watch)
        lv_timer_delete(watch);
    watch = 0;
    if (from_pad)                       /* another screen is loaded: ours can go */
        pad_show();
    else
        vl_focus();
    lv_obj_delete(old);
    if (!from_pad)
        vl_refresh();
    app_tick();
}

static void on_key(lv_event_t *e)
{
    uint32_t key = lv_event_get_key(e), n = eq_preset_count + 1;
    if (editing) {
        int8_t *g = &settings.eq_gain[band];
        switch (key) {
        case LV_KEY_LEFT:
            band = band ? band - 1 : EQ_CUSTOM_BANDS - 1;
            draw();
            break;
        case LV_KEY_RIGHT:
            band = band + 1 < EQ_CUSTOM_BANDS ? band + 1 : 0;
            draw();
            break;
        case LV_KEY_UP:
            if (*g < 12) {
                (*g)++;
                changed();
            }
            break;
        case LV_KEY_DOWN:
            if (*g > -12) {
                (*g)--;
                changed();
            }
            break;
        case LV_KEY_ENTER:
        case LV_KEY_ESC:
            editing = 0;
            draw();
            break;
        default:
            break;
        }
        return;
    }
    switch (key) {
    case LV_KEY_LEFT:
        settings.eq_preset = (uint8_t)((which() + n - 1) % n);
        changed();
        break;
    case LV_KEY_RIGHT:
        settings.eq_preset = (uint8_t)((which() + 1) % n);
        changed();
        break;
    case LV_KEY_ENTER:
        if (which() == eq_preset_count) {
            editing = 1;
            draw();
        }
        break;
    case LV_KEY_ESC:
        leave();
        break;
    case LV_KEY_HOME:                   /* Start: pause, to hear with and without */
        if (app_player)
            app_player->toggle();
        lv_obj_invalidate(key_bar);
        break;
    default:
        break;
    }
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t colour)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(colour), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    return b;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t colour, const char *s,
                      lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text(l, s);
    return l;
}

/* Two arrows in the accent colour, as the pages have them where Left and Right change something */
static void arrows(lv_layer_t *l, int x1, int x2, int cy)
{
    pad_line(l, x1, cy - 6, x1 - 5, cy, 2, P_ACCENT);
    pad_line(l, x1 - 5, cy, x1, cy + 6, 2, P_ACCENT);
    pad_line(l, x2, cy - 6, x2 + 5, cy, 2, P_ACCENT);
    pad_line(l, x2 + 5, cy, x2, cy + 6, 2, P_ACCENT);
}

/* Between the bars: the curve's name between two arrows (Left and Right: the curves), the graph
 * (0 dB, +12 and -12 as thin lines, 100 Hz, 1 kHz and 10 kHz as marks, the curve, on the user's
 * own curve a dot for each band), and a line of words under it. While the bands are set the
 * arrows are at that line (Left and Right: the bands) and the band's dot has one above and one
 * below (Up and Down: its gain). The labels of the same texts are drawn in no colour: the
 * simulator's tests read them. */
static void paint(lv_event_t *e)
{
    static const struct { unsigned hz; const char *t; } ticks[] = { { 100, "100" }, { 1000, "1k" }, { 10000, "10k" } };
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_point_precise_t pts[POINTS];
    lv_draw_line_dsc_t d;
    int w = pad_text_width(&ap30_font_20, eqs_name());

    pad_text(layer, &ap30_font_20, P_TEXT, 0, NAME_Y, SCR_W, eqs_name(), LV_TEXT_ALIGN_CENTER);
    w = pad_text_width(&ap30_font_12, info_text);
    if (editing)
        arrows(layer, SCR_W / 2 - w / 2 - 10, SCR_W / 2 + w / 2 + 10, INFO_Y + 8);
    else {
        w = pad_text_width(&ap30_font_20, eqs_name());
        arrows(layer, SCR_W / 2 - w / 2 - 14, SCR_W / 2 + w / 2 + 14, NAME_Y + 13);
    }
    pad_text(layer, &ap30_font_12, editing ? P_TEXT : P_DIM, 0, INFO_Y, SCR_W, info_text, LV_TEXT_ALIGN_CENTER);

    pad_fill(layer, G_X, G_MID - 12 * G_DB, G_W + 1, 1, P_BAR, 0);
    pad_fill(layer, G_X, G_MID + 12 * G_DB, G_W + 1, 1, P_BAR, 0);
    for (unsigned i = 0; i < 3; i++) {
        pad_fill(layer, G_X + x_of(ticks[i].hz), G_MID - 12 * G_DB, 1, 24 * G_DB + 1, P_BAR, 0);
        pad_text(layer, &ap30_font_12, P_DIM, G_X + x_of(ticks[i].hz) - 20, G_MID + 12 * G_DB + 2, 40, ticks[i].t, LV_TEXT_ALIGN_CENTER);
    }
    pad_fill(layer, G_X, G_MID, G_W + 1, 1, P_DIM, 0);
    pad_text(layer, &ap30_font_12, P_DIM, 0, G_MID - 12 * G_DB - 7, G_X - 2, "+12", LV_TEXT_ALIGN_RIGHT);
    pad_text(layer, &ap30_font_12, P_DIM, 0, G_MID + 12 * G_DB - 7, G_X - 2, "-12", LV_TEXT_ALIGN_RIGHT);
    for (int i = 0; i < POINTS; i++) {
        pts[i].x = G_X + i * (G_W / (POINTS - 1));
        pts[i].y = G_MID - curve_y[i];
    }
    lv_draw_line_dsc_init(&d);
    d.points = pts;
    d.point_cnt = POINTS;
    d.color = lv_color_hex(P_ACCENT);
    d.width = 2;
    d.round_start = d.round_end = 1;
    lv_draw_line(layer, &d);
    if (which() == eq_preset_count)
        for (int i = 0; i < EQ_CUSTOM_BANDS; i++) {
            int sel = editing && i == band, sz = sel ? 9 : 5;
            int x = G_X + x_of(eq_custom_hz[i]), y = G_MID - settings.eq_gain[i] * G_DB;
            pad_fill(layer, x - sz / 2, y - sz / 2, sz, sz, sel ? P_TEXT : P_ACCENT, 2);
            if (sel)
                for (int r = 0; r < 4; r++) {   /* (set dot by dot: 7 wide, 4 high each) */
                    pad_fill(layer, x - r, y - 11 + r, 2 * r + 1, 1, P_ACCENT, 0);
                    pad_fill(layer, x - r, y + 11 - r, 2 * r + 1, 1, P_ACCENT, 0);
                }
        }
}

/* The two bars are the pages' (ui/pad.h) */
static void paint_top(lv_event_t *e)
{
    pad_paint_top(lv_event_get_layer(e), "Equaliser");
}

static void paint_keys(lv_event_t *e)
{
    struct pad_hints h = { 0, "Back", 0, 0 };
    int state = 0;
    uint32_t track, ms, len;
    if (editing)
        h.b = "Done";
    else {
        if (which() == eq_preset_count)
            h.a = "Bands";
        if (app_player) {                       /* Start: pause, to hear with and without */
            app_player->get(&state, &track, &ms, &len);
            h.start = state == 1 ? PAD_I_PAUSE : state == 2 ? PAD_I_PLAY : 0;
        }
    }
    pad_paint_keys(lv_event_get_layer(e), &h, 0);
}

static void bars(void)
{
    if (scr) {
        lv_obj_invalidate(top_bar);
        lv_obj_invalidate(key_bar);
    }
}

/* The screen lives only while it is shown: its objects come from LVGL's memory and go back
 * when B is pressed. */
void eqs_show(void)
{
    lv_mem_monitor_t m;
    if (scr || !app_eq)
        return;
    from_pad = pad_visible();
    lv_mem_monitor(&m);
    if (m.free_biggest_size < NEEDS) {
        vl_message("Not enough memory for this screen");
        return;
    }
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    top_bar = box(scr, 0, 0, SCR_W, PAD_BAR, P_BAR);
    lv_obj_add_event_cb(top_bar, paint_top, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *title = text(top_bar, 0, 0, 100, &ap30_font_12, C_TEXT, "Equaliser", LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_opa(title, LV_OPA_TRANSP, 0);

    name = text(scr, 0, NAME_Y, SCR_W, &ap30_font_20, C_TEXT, "", LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_opa(name, LV_OPA_TRANSP, 0);
    graph = lv_obj_create(scr);
    lv_obj_remove_style_all(graph);
    lv_obj_set_pos(graph, 0, PAD_TOP);
    lv_obj_set_size(graph, SCR_W, PAD_BOTTOM - PAD_TOP);
    lv_obj_add_event_cb(graph, paint, LV_EVENT_DRAW_MAIN, NULL);
    info = text(scr, 0, INFO_Y, SCR_W, &ap30_font_12, C_TEXT, "", LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_opa(info, LV_OPA_TRANSP, 0);

    key_bar = box(scr, 0, PAD_BOTTOM, SCR_W, PAD_BAR, P_BAR);
    lv_obj_add_event_cb(key_bar, paint_keys, LV_EVENT_DRAW_MAIN, NULL);
    foot = text(key_bar, 0, 0, SCR_W, &ap30_font_12, C_DIM, "", LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_opa(foot, LV_OPA_TRANSP, 0);
    pad_on_change(bars);

    keys = lv_obj_create(scr);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, 0, 0);
    lv_obj_add_event_cb(keys, on_key, LV_EVENT_KEY, NULL);
    lv_group_add_obj(lv_group_get_default(), keys);
    editing = band = 0;
    watch = lv_timer_create(watch_cb, 500, NULL);
    draw();
    lv_screen_load(scr);
    lv_group_focus_obj(keys);
}
