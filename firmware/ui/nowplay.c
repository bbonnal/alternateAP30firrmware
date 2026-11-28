/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "nowplay.h"
#include "pad.h"
#include "lv_port.h"
#include "app.h"
#include "art.h"
#include "favs.h"
#include "hifi_proto.h"
#include "library.h"
#include "settings.h"
#include "status.h"
#include "lvgl.h"
#include "theme.h"
#include "vlist.h"

#define ART_X   12
#define ART_Y   (PAD_TOP + 4)
#define TEXT_X  (ART_X + ART_SIZE + 10)
#define TEXT_W  (SCR_W - TEXT_X - 8)
#define PROG_Y  (ART_Y + ART_SIZE + 6)
#define HINT    "A: pause    SELECT: favourite"
static int from_pad;                    /* shown from one of ui/pad.h's pages: B goes back there */
#define SEEK_MS 10000

static lv_obj_t *scr, *keys, *bar_title, *bar_right, *img, *initial, *title, *artist, *album, *line1, *line2, *prog,
                *t_now, *t_len, *state_l, *foot, *next_l, *seek_obj;
static lv_timer_t *msg_timer;
static uint16_t art_px[ART_SIZE * ART_SIZE] __attribute__((section(".screenram")));
static lv_image_dsc_t art_dsc;
static uint32_t shown_track = 0xffffffffu, art_album = 0xffffffffu;
static int art_ok, art_pending, shown_state = -1, shown_mode = -1, visible;
static uint32_t art_due;
#define ART_WAIT_MS 350
static uint32_t shown_next = 0xfffffffeu;
static const char *const mode_name[] = { "", "Shuffle", "Repeat", "Repeat one" };
int np_art_result = 1;                  /* of the last cover read (art.h; 1: none tried) */
uint32_t np_art_ms;                     /* and how long it took */

/* The two bars are ui/pad.h's: the same as on every page, with the place in the queue on the
 * left of the top one and this screen's keys in the bottom one */
static char np_msg[48], np_pos[24];
static lv_obj_t *top_obj, *keys_obj;

static void bars(void)
{
    if (visible && top_obj) {
        lv_obj_invalidate(top_obj);
        lv_obj_invalidate(keys_obj);
    }
}

static void paint_top(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    pad_paint_top(l, np_pos);
    if (shown_track != 0xffffffffu && favs_has(shown_track))     /* a favourite: a heart beside the place */
        pad_icon(l, PAD_I_HEART_ON[0], lcd_corner_inset(13) + 14 + pad_text_width(&ap30_font_12, np_pos) + 8, 21, P_ACCENT);
}

static void paint_keys(lv_event_t *e)
{
    static const char *const order[4] = { PAD_I_ORDER, PAD_I_SHUFFLE, PAD_I_REPEAT, PAD_I_REPEAT1 };
    struct pad_hints h = { shown_state == 2 ? PAD_I_PLAY : PAD_I_PAUSE, 0,
                           shown_track != 0xffffffffu && favs_has(shown_track) ? PAD_I_HEART_ON : PAD_I_HEART,
                           order[settings.play_mode % 4] };
    pad_paint_keys(lv_event_get_layer(e), &h, np_msg);
}

/* Beside the time played: an arrow up and one down, in the colour of the arrows the pages have
 * for the cross. Up and Down move the time (10 s a press). Set dot by dot: 9 wide, 13 high. */
static void paint_seek(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    for (int r = 0; r < 5; r++) {
        pad_fill(l, a.x1 + 4 - r, a.y1 + r, 2 * r + 1, 1, P_ACCENT, 0);
        pad_fill(l, a.x1 + 4 - r, a.y1 + 12 - r, 2 * r + 1, 1, P_ACCENT, 0);
    }
}

/* The progress: a track and what is played of it, painted (no widget for it) */
static int prog_pm;                     /* thousandths */

static void paint_prog(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    int w = a.x2 - a.x1 + 1, on = w * prog_pm / 1000;
    pad_fill(l, a.x1, a.y1, w, 6, P_BAR, 3);
    if (on >= 6)
        pad_fill(l, a.x1, a.y1, on, 6, P_ACCENT, 3);
}

static void prog_set(int pm)
{
    if (pm != prog_pm) {
        prog_pm = pm;
        lv_obj_invalidate(prog);
    }
}

static uint16_t c565(uint32_t c)
{
    return (uint16_t)((c >> 19) << 11 | (c >> 10 & 63) << 5 | (c >> 3 & 31));
}

static const char *codec_name(uint32_t c)
{
    static const char *const n[] = { "", "WAV", "FLAC", "MP3", "Vorbis", "Opus", "AIFF", "AAC", "ALAC", "Musepack",
                                     "WavPack" };
    return c < sizeof n / sizeof n[0] ? n[c] : "";
}

static void str(uint32_t ref, const char *unknown, char *out, uint32_t max)
{
    if (lib_str(ref, out, max) <= 0)
        lv_snprintf(out, max, "%s", unknown);
}

static void set_time(lv_obj_t *l, uint32_t ms)
{
    lv_label_set_text_fmt(l, "%u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60));
}

static void show_line1(const struct lib_track *t)
{
    const char *fav = "";                       /* (a favourite has its heart in the top bar: no word here) */
    if (t->track && t->year)
        lv_label_set_text_fmt(line1, "Track %u  -  %u%s", (unsigned)t->track, (unsigned)t->year, fav);
    else if (t->track)
        lv_label_set_text_fmt(line1, "Track %u%s", (unsigned)t->track, fav);
    else if (t->year)
        lv_label_set_text_fmt(line1, "%u%s", (unsigned)t->year, fav);
    else
        lv_label_set_text(line1, fav[0] ? "Favourite" : "");
}

/* The track changed: its texts, and its cover when the album is another one */
static void show_track(uint32_t track)
{
    static char s[VL_TEXT_MAX], al[VL_TEXT_MAX];
    struct lib_track t;
    struct lib_album a;
    uint32_t pos = 0, count = 0, rate = 0, bps = 0;

    shown_track = track;
    if (lib_track(track, &t))
        return;
    if (lib_str(t.title, s, sizeof s) <= 0)
        lib_str(t.file, s, sizeof s);
    lv_label_set_text(title, s);
    str(t.artist, "Unknown artist", s, sizeof s);
    lv_label_set_text(artist, s);
    al[0] = 0;
    if (!lib_album(t.album, &a))
        str(a.name, "", al, sizeof al);
    lv_label_set_text(album, al);
    show_line1(&t);
    if (app_player->info)
        app_player->info(&pos, &count, &rate, &bps);
    if (rate && bps)
        lv_label_set_text_fmt(line2, "%s  %u.%u kHz  %u bit", codec_name(t.codec), (unsigned)(rate / 1000),
                              (unsigned)(rate % 1000 / 100), (unsigned)bps);
    else if (rate)
        lv_label_set_text_fmt(line2, "%s  %u.%u kHz", codec_name(t.codec), (unsigned)(rate / 1000),
                              (unsigned)(rate % 1000 / 100));
    else
        lv_label_set_text(line2, codec_name(t.codec));
    if (count) {
        lv_label_set_text_fmt(bar_right, "%u/%u", (unsigned)(pos + 1), (unsigned)count);
        lv_snprintf(np_pos, sizeof np_pos, "%u of %u", (unsigned)(pos + 1), (unsigned)count);
    } else {
        lv_label_set_text(bar_right, "");
        np_pos[0] = 0;
    }
    bars();

    if (t.album != art_album || !art_ok) {
        /* Another album: its first letter on the tile now, its cover once the track has stayed
         * for a moment (the decode takes up to 0.7 s: not for each track skipped over) */
        char one[8] = "?";
        uint32_t i = 0;
        const char *src = al[0] ? al : s;
        if (src[0]) {
            uint8_t c = (uint8_t)src[0];   /* one UTF-8 character */
            uint32_t n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
            for (; i < n && src[i] && i < sizeof one - 1; i++)
                one[i] = src[i];
            one[i] = 0;
        }
        lv_label_set_text(initial, one);
        lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(initial, LV_OBJ_FLAG_HIDDEN);
        art_album = t.album;
        art_ok = 0;
        art_pending = 1;
        art_due = lv_tick_get() + ART_WAIT_MS;
        np_art_result = 1;
    }
}

/* A key down while the cover is decoded: the decode is given up and tried again once the keys
 * have rested, so that a key never waits for a picture */
int (*np_busy)(void);
uint32_t np_art_cancels;

static int art_stop(void)
{
    static uint32_t polled;
    static int down;
    if (np_busy && np_busy())
        return 1;
    if (lv_tick_get() - polled >= 10) {
        polled = lv_tick_get();
        down = lv_port_key_down();
    }
    return down;
}

static void art_service(void)
{
    if (!art_pending || (int32_t)(lv_tick_get() - art_due) < 0 || shown_track == 0xffffffffu)
        return;
    art_pending = 0;
    uint32_t t0 = lv_tick_get();
    art_cancel = art_stop;
    np_art_result = art_track(shown_track, art_px, c565(C_BAR));
    np_art_ms = lv_tick_elaps(t0);
    if (np_art_result == ART_ECANCEL) {
        np_art_cancels++;
        art_pending = 1;
        art_due = lv_tick_get() + ART_WAIT_MS;
        return;
    }
    art_ok = !np_art_result;
    if (art_ok) {
        lv_image_set_src(img, &art_dsc);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(initial, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(img);
    }
}

void np_tick(void)
{
    int state = 0;
    uint32_t track = 0, ms = 0, len = 0;

    if (!visible || !app_player)
        return;
    app_player->get(&state, &track, &ms, &len);
    if (!state) {
        if (shown_state) {
            shown_state = 0;
            shown_track = 0xffffffffu;
            lv_label_set_text(title, "Nothing playing");
            lv_label_set_text(artist, "Choose a track in the lists");
            lv_label_set_text(album, "");
            lv_label_set_text(line1, "");
            lv_label_set_text(line2, "");
            lv_label_set_text(bar_right, "");
            lv_label_set_text(t_now, "");
            lv_label_set_text(t_len, "");
            lv_label_set_text(state_l, "");
            lv_label_set_text(next_l, "");
            shown_next = 0xfffffffeu;
            prog_set(0);
            lv_obj_add_flag(seek_obj, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_obj_remove_flag(seek_obj, LV_OBJ_FLAG_HIDDEN);
    if (track != shown_track)
        show_track(track);
    art_service();
    if (state != shown_state || settings.play_mode != shown_mode) {
        shown_state = state;
        bars();
        shown_mode = settings.play_mode;
        if (state == 2 && shown_mode)
            lv_label_set_text_fmt(state_l, "Paused - %s", mode_name[shown_mode & 3]);
        else
            lv_label_set_text(state_l, state == 2 ? "Paused" : mode_name[shown_mode & 3]);
    }
    uint32_t nx = app_player->next_track ? app_player->next_track() : 0xffffffffu;
    if (nx != shown_next) {                     /* what comes after */
        static char s[VL_TEXT_MAX];
        struct lib_track t;
        shown_next = nx;
        s[0] = 0;
        if (nx != 0xffffffffu && !lib_track(nx, &t) && lib_str(t.title, s, sizeof s) <= 0)
            lib_str(t.file, s, sizeof s);
        if (s[0])
            lv_label_set_text_fmt(next_l, "Next: %s", s);
        else
            lv_label_set_text(next_l, nx == 0xffffffffu ? "Last track of the queue" : "");
    }
    set_time(t_now, ms);
    if (len) {
        set_time(t_len, len);
        prog_set((int)((uint64_t)(ms > len ? len : ms) * 1000 / len));
    } else {
        lv_label_set_text(t_len, "");
        prog_set(0);
    }
}

static void msg_done(lv_timer_t *t)
{
    (void)t;
    msg_timer = NULL;
    np_msg[0] = 0;
    lv_label_set_text(foot, HINT);
    bars();
}

void np_message(const char *text)
{
    lv_label_set_text(foot, text);
    lv_snprintf(np_msg, sizeof np_msg, "%s", text);
    bars();
    if (msg_timer)
        lv_timer_delete(msg_timer);
    msg_timer = lv_timer_create(msg_done, 1500, NULL);
    lv_timer_set_repeat_count(msg_timer, 1);
}

static void on_key(lv_event_t *e)
{
    switch (lv_event_get_key(e)) {
    case LV_KEY_LEFT:                           /* a song a press: held, the queue does not race round */
        if (!lv_port_key_repeat())
            app_player->prev();
        break;
    case LV_KEY_RIGHT:
        if (!lv_port_key_repeat())
            app_player->next();
        break;
    case LV_KEY_UP:
        if (app_player->seek)
            app_player->seek(SEEK_MS);
        break;
    case LV_KEY_DOWN:
        if (app_player->seek)
            app_player->seek(-SEEK_MS);
        break;
    case LV_KEY_HOME:                           /* Start brings one here from everywhere; here it steps
                                                 * the order played (its picture is in the key bar) */
        app_set_play_mode((settings.play_mode + 1) % 4);
        lv_label_set_text(foot, settings.play_mode ? mode_name[settings.play_mode] : "In order");   /* (as text, unseen) */
        bars();
        break;
    case LV_KEY_END: {                          /* Select: a favourite or not */
        struct lib_track t;
        if (shown_track != 0xffffffffu && !lib_track(shown_track, &t)) {
            app_toggle_favourite(shown_track);
            show_line1(&t);
            bars();
        }
        break;
    }
    case LV_KEY_ENTER:                          /* A: pause, or on again (the two small keys are
                                                 * for what is used less) */
        app_player->toggle();
        break;
    case LV_KEY_ESC:                            /* back to where one came from */
        visible = 0;
        if (from_pad)
            pad_show();
        else
            vl_focus();
        app_tick();
        return;
    default:
        return;
    }
    np_tick();
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t colour, int mode)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_long_mode(l, mode);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *band(lv_obj_t *parent, int y, int h)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, SCR_W, h);
    lv_obj_set_pos(b, 0, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    return b;
}

void np_init(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = band(scr, 0, PAD_BAR);
    lv_obj_add_event_cb(bar, paint_top, LV_EVENT_DRAW_MAIN, NULL);
    top_obj = bar;
    bar_title = lv_label_create(bar);
    lv_obj_set_style_text_color(bar_title, lv_color_hex(C_TEXT), 0);
    lv_label_set_text(bar_title, "Now playing");
    lv_obj_align(bar_title, LV_ALIGN_LEFT_MID, BAR_PAD, 0);
    bar_right = lv_label_create(bar);
    lv_obj_set_style_text_color(bar_right, lv_color_hex(C_DIM), 0);
    lv_label_set_text(bar_right, "");
    lv_obj_align(bar_right, LV_ALIGN_RIGHT_MID, -BAR_PAD - STATUS_W, 0);
    /* (the bar is painted; these two, drawn in no colour, say it as text: the simulator's tests) */
    lv_obj_set_style_text_opa(bar_title, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_opa(bar_right, LV_OPA_TRANSP, 0);

    /* the cover, or a tile with a letter */
    lv_obj_t *tile = lv_obj_create(scr);
    lv_obj_remove_style_all(tile);
    lv_obj_set_pos(tile, ART_X, ART_Y);
    lv_obj_set_size(tile, ART_SIZE, ART_SIZE);
    lv_obj_set_style_bg_color(tile, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    initial = lv_label_create(tile);
    lv_obj_set_style_text_font(initial, &ap30_font_20, 0);
    lv_obj_set_style_text_color(initial, lv_color_hex(C_DIM), 0);
    lv_label_set_text(initial, "");
    lv_obj_center(initial);
    art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    art_dsc.header.w = ART_SIZE;
    art_dsc.header.h = ART_SIZE;
    art_dsc.header.stride = ART_SIZE * 2;
    art_dsc.data = (const uint8_t *)art_px;
    art_dsc.data_size = sizeof art_px;
    img = lv_image_create(tile);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);

    title = label(scr, TEXT_X, ART_Y, TEXT_W, &ap30_font_20, C_TEXT, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    artist = label(scr, TEXT_X, ART_Y + 30, TEXT_W, &ap30_font_14, C_TEXT, LV_LABEL_LONG_MODE_DOTS);
    album = label(scr, TEXT_X, ART_Y + 50, TEXT_W, &ap30_font_14, C_DIM, LV_LABEL_LONG_MODE_DOTS);
    line1 = label(scr, TEXT_X, ART_Y + 74, TEXT_W, &ap30_font_12, C_DIM, LV_LABEL_LONG_MODE_CLIP);
    line2 = label(scr, TEXT_X, ART_Y + 90, TEXT_W, &ap30_font_12, C_DIM, LV_LABEL_LONG_MODE_CLIP);

    prog = lv_obj_create(scr);
    lv_obj_remove_style_all(prog);
    lv_obj_set_pos(prog, ART_X, PROG_Y);
    lv_obj_set_size(prog, SCR_W - 2 * ART_X, 6);
    lv_obj_add_event_cb(prog, paint_prog, LV_EVENT_DRAW_MAIN, NULL);
    seek_obj = lv_obj_create(scr);
    lv_obj_remove_style_all(seek_obj);
    lv_obj_set_pos(seek_obj, ART_X, PROG_Y + 10);
    lv_obj_set_size(seek_obj, 9, 13);
    lv_obj_add_event_cb(seek_obj, paint_seek, LV_EVENT_DRAW_MAIN, NULL);
    t_now = label(scr, ART_X + 14, PROG_Y + 8, 70, &ap30_font_14, C_TEXT, LV_LABEL_LONG_MODE_CLIP);
    t_len = label(scr, SCR_W - ART_X - 70, PROG_Y + 8, 70, &ap30_font_14, C_DIM, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(t_len, LV_TEXT_ALIGN_RIGHT, 0);
    state_l = label(scr, ART_X + 70, PROG_Y + 8, SCR_W - 2 * ART_X - 140, &ap30_font_14, C_SEL, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(state_l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(state_l, LV_OPA_TRANSP, 0);       /* (the key bar's pictures say it: paused, the order) */

    next_l = label(scr, ART_X, PROG_Y + 29, SCR_W - 2 * ART_X, &ap30_font_12, C_DIM, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *fb = band(scr, PAD_BOTTOM, PAD_BAR);
    lv_obj_add_event_cb(fb, paint_keys, LV_EVENT_DRAW_MAIN, NULL);
    keys_obj = fb;
    pad_on_change(bars);
    foot = lv_label_create(fb);
    lv_obj_set_style_text_color(foot, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_text_font(foot, &ap30_font_12, 0);
    lv_obj_set_width(foot, SCR_W - 2 * BAR_PAD);
    lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(foot, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(foot, lv_font_get_line_height(&ap30_font_12));   /* one line, whatever the text */
    lv_label_set_text(foot, HINT);
    lv_obj_align(foot, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_text_opa(foot, LV_OPA_TRANSP, 0);

    keys = lv_obj_create(scr);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, 0, 0);
    lv_obj_add_event_cb(keys, on_key, LV_EVENT_KEY, NULL);
    lv_group_add_obj(lv_group_get_default(), keys);
}

void np_show(void)
{
    if (!scr || !app_player)
        return;
    if (!visible)
        from_pad = pad_visible();
    visible = 1;
    shown_state = -1;
    lv_screen_load(scr);
    lv_group_focus_obj(keys);
    np_tick();
}

int np_visible(void)
{
    return visible;
}
