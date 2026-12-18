/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "app.h"
#include "btui.h"
#include "eqscreen.h"
#include "favs.h"
#include "home.h"
#include "music.h"
#include "pad.h"
#include "files.h"
#include "library.h"
#include "libview.h"
#include "lvgl.h"
#include "nowplay.h"
#include "plays.h"
#include "screen.h"
#include "setpage.h"
#include "settings.h"
#include "stats.h"
#include "vlist.h"

int app_volume = 20;
const char *app_build = "";
static int favs_changed;
static uint32_t save_at;                /* settings changed: written at this time (0: nothing to write) */
void (*app_launch)(const char *app, const char *arg);
void (*app_loader)(void);
const struct app_player *app_player;
static int have_library;

static void str(uint32_t ref, const char *unknown, char *out)
{
    if (lib_str(ref, out, VL_TEXT_MAX) <= 0)
        lv_snprintf(out, VL_TEXT_MAX, "%s", unknown);
}

static void to_playing(void);
static uint32_t ids_buf[APP_IDS];       /* a queue being made: one for every screen */

/* The initial artist i is sorted under, as the index sorts them (by name, "The " skipped) */
uint32_t app_artist_section(uint32_t i)
{
    static char name[VL_TEXT_MAX];
    struct lib_artist a;
    uint32_t id;
    uint16_t k = 0xffff;
    if (lbv_item(LBV_ARTISTS, 0, i, &id))
        return 0xffff;
    name[0] = 0;
    if (!lib_artist(id, &a))
        lib_str(a.name, name, sizeof name);
    lib_key(name, 1, &k, 1, 0);
    return k < 'a' ? 0 : k;                     /* digits and signs: one section before the letters */
}

/* ---- favourites: a list of tracks; one chosen, the whole list is the queue ---- */
static uint32_t fav_count(const struct vl_source *s)
{
    (void)s;
    return favs_count();
}

static void fav_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    struct lib_track t;
    (void)s;
    if (lib_track(favs_track(i), &t))
        return;
    if (lib_str(t.title, main_, VL_TEXT_MAX) <= 0)
        lib_str(t.file, main_, VL_TEXT_MAX);
    str(t.artist, "", sub);
    if (lv_strlen(sub) > 18)
        lv_strcpy(sub + 16, "..");
}

static void fav_open(const struct vl_source *s, uint32_t i)
{
    static uint32_t ids[FAVS_MAX];
    uint32_t n = favs_count();
    (void)s;
    for (uint32_t k = 0; k < n; k++)
        ids[k] = favs_track(k);
    if (!app_player)
        vl_message("No player on this build");
    else if (app_player->start(ids, n, i))
        vl_message("This track cannot be played");
    else
        np_show();
    app_tick();
}

/* ---- the most played (svc/plays.h): Select on the favourites shows them, and back ---- */
static uint32_t top_id[PLAYS_TOP] __attribute__((section(".screenram")));
static uint32_t top_tenths[PLAYS_TOP] __attribute__((section(".screenram")));
static uint32_t top_n;
static int show_top;                    /* Select switched the favourites to the most played */

static uint32_t top_count(const struct vl_source *s)
{
    (void)s;
    return top_n;
}

static void top_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    struct lib_track t;
    (void)s;
    if (i >= top_n || lib_track(top_id[i], &t))
        return;
    if (lib_str(t.title, main_, VL_TEXT_MAX) <= 0)
        lib_str(t.file, main_, VL_TEXT_MAX);
    unsigned p = (unsigned)top_tenths[i];       /* times played, in tenths: 2.5 plays, 12 plays */
    if (p == 10)
        lv_snprintf(sub, VL_TEXT_MAX, "1 play");
    else if (p >= 100 || p % 10 == 0)
        lv_snprintf(sub, VL_TEXT_MAX, "%u plays", (p + 5) / 10);
    else
        lv_snprintf(sub, VL_TEXT_MAX, "%u.%u plays", p / 10, p % 10);
}

static void top_open(const struct vl_source *s, uint32_t i)
{
    (void)s;
    app_play(top_id, top_n, i);
}

static void push_favourites(void)
{
    static const struct vl_source fav = { "Favourites", fav_count, fav_item, fav_open, 0, 0, 0, "Most played" };
    static const struct vl_source top = { "Most played", top_count, top_item, top_open, 0, 0, 0, "Favourites" };
    if (show_top)
        top_n = plays_top(top_id, top_tenths, PLAYS_TOP);
    vl_push(show_top ? &top : &fav, 0);
}

void app_settings_changed(void)
{
    save_at = lv_tick_get() + 1000;
}

void app_toggle_favourite(uint32_t track)
{
    int r = favs_toggle(track);
    save_at = lv_tick_get() + 1000;
    favs_changed = 1;
    if (np_visible() && r < 0)                  /* (added or removed: the heart says it) */
        np_message("The favourites are full");
}

/* Under the lists that are still ui/vlist.c's (favourites, games, Bluetooth): an empty one, so
 * that B on any of them comes back to the pages */
static uint32_t no_items(const struct vl_source *s)
{
    (void)s;
    return 0;
}

static void on_key(uint32_t key);

static void on_file(const char *name, int game)
{
    if (game && app_launch) {                   /* (Bluetooth stays on: the module keeps its link by itself,
                                                 * the game's sound goes there, and the player takes the
                                                 * link back as it is when the game is left) */
        app_launch("emu", name);
    }
    else if (game)
        vl_message("Games run on the device only");
}

/* The screen locked, settings.locked_keys on: skip and pause without light (ui/screen.h) */
static void locked_key(uint32_t key)
{
    if (!app_player)
        return;
    if (key == LV_KEY_LEFT)
        app_player->prev();
    else if (key == LV_KEY_RIGHT)
        app_player->next();
    else if (key == LV_KEY_ENTER)
        app_player->toggle();
}

void app_start(int library_ok)
{
    screen_locked_key = locked_key;
    files_on_file = on_file;
    vl_on_key = on_key;
    static const struct vl_source src = { "AP30", no_items, 0, 0, 0, 0, 0, 0 };
    have_library = library_ok;
    if (library_ok) {
        favs_load();
        plays_load();                           /* the most played, before any music: kept in RAM */
    }
    app_volume = settings.volume;
    if (app_player && app_player->mode)
        app_player->mode(settings.play_mode);
    vl_init();
    np_init();
    btui_init();
    eqs_apply();
    vl_push(&src, "AP30");
    vl_on_root = pad_show;                      /* B at the top of a list: Home again */
    pad_on_start = to_playing;
    pad_init();
    home_push();
    pad_show();
    vl_status(library_ok ? "Nothing playing" : "No library yet");
}

/* Start, from any screen: to what plays */
static void to_playing(void)
{
    int state = 0;
    uint32_t track = 0, ms = 0, len = 0;
    if (app_player)
        app_player->get(&state, &track, &ms, &len);
    if (state)
        np_show();
    else
        app_say("Nothing is playing");
}

static void on_key(uint32_t key)
{
    const struct vl_source *top = vl_top();
    if (key == LV_KEY_HOME)
        to_playing();
    else if (key == LV_KEY_END && top && (top->count == fav_count || top->count == top_count)) {
        show_top = top->count == fav_count;     /* Select: the favourites or the most played, in their place */
        vl_pop();
        push_favourites();
    }
}

/* "Powering off" over whatever is shown, in an orange frame: the wheel has been held long enough
 * that letting go now still keeps the player on, a moment longer switches it off */
void app_powering_off(int on)
{
    static lv_obj_t *note;
    if (on && !note) {
        note = lv_label_create(lv_layer_top());
        lv_label_set_text(note, "Powering off");
        lv_obj_set_style_text_font(note, &ap30_font_20, 0);
        lv_obj_set_style_text_color(note, lv_color_hex(P_ACCENT), 0);
        lv_obj_set_style_bg_color(note, lv_color_hex(P_BG), 0);
        lv_obj_set_style_bg_opa(note, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(note, lv_color_hex(P_ACCENT), 0);
        lv_obj_set_style_border_width(note, 2, 0);
        lv_obj_set_style_radius(note, 10, 0);
        lv_obj_set_style_pad_hor(note, 18, 0);
        lv_obj_set_style_pad_ver(note, 10, 0);
        lv_obj_center(note);
    } else if (!on && note) {
        lv_obj_delete(note);
        note = 0;
    }
}

void app_say(const char *text)
{
    if (np_visible())
        np_message(text);
    else if (pad_visible())
        pad_message(text);
    else
        vl_message(text);
}

uint32_t *app_ids(void)
{
    return ids_buf;
}

void app_play(const uint32_t *ids, uint32_t n, uint32_t at)
{
    if (!app_player)
        app_say("No player on this build");
    else if (app_player->start(ids, n, at))
        app_say("This track cannot be played");
    else
        np_show();
    app_tick();
}

uint32_t app_song_count(void)
{
    return have_library ? lib_count(LIB_TRACKS) : 0;
}

void app_open_artists(void)
{
    if (!have_library)
        app_say("No library: build it in Settings");
    else
        music_open_artists();
}

/* A list of ui/vlist.c's, from a page: on the empty one, with the keys */
static void lists(void)
{
    vl_focus();
    while (vl_depth() > 1)
        vl_pop();
}

void app_open_favourites(void)
{
    if (!have_library) {
        app_say("No library: build it in Settings");
        return;
    }
    lists();
    push_favourites();
}

void app_open_bluetooth(void)
{
    if (app_bt)
        btui_open();
    else if (app_launch)                        /* without the link on this build: the logging tool */
        app_launch("btlog", 0);
    else
        app_say("On the device only");
}

void app_open_games(void)
{
    int r;
    lists();
    r = files_open_games();
    if (r) {
        pad_show();
        app_say(r == -1 ? "No card" : "No /ROMS folder on the card");
    }
}

void app_open_settings(void)
{
    setpage_open();
}

void app_usb_disk(void)
{
    if (app_launch) {
        btui_off();
        app_launch("usbd", "back");
    } else
        pad_message("Not in this build");
}

void app_rebuild_library(void)
{
    if (app_launch) {
        app_launch("libscan", "back");          /* its own application: it needs the player's RAM */
    } else
        app_say("On the device only");
}

/* Every song, in no order: a queue of up to APP_IDS of them from a place taken by the clock */
void app_shuffle_all(void)
{
    uint32_t n = have_library ? lbv_count(LBV_SONGS, 0) : 0, first, k = 0;
    if (!n) {
        app_say("No songs");
        return;
    }
    first = n > APP_IDS ? lv_tick_get() % (n - APP_IDS + 1) : 0;
    for (uint32_t j = 0; j < n && k < APP_IDS; j++)
        if (!lbv_item(LBV_SONGS, 0, first + j, &ids_buf[k]))
            k++;
    app_shuffle(ids_buf, k);
}

/* Shuffled, the player keeps the song it is started at first and mixes only the others: the
 * start is drawn too, or every shuffle began with the list's first song */
void app_shuffle(const uint32_t *ids, uint32_t n)
{
    static uint32_t r;
    if (!n)
        return;
    r ^= lv_tick_get() * 2654435761u | 1;       /* (when the key was pressed: never the same twice) */
    r ^= r << 13;
    r ^= r >> 17;
    r ^= r << 5;
    app_set_play_mode(1);                       /* (PLAY_SHUFFLE) */
    app_play(ids, n, r % n);
}

/* The bottom bar: what plays and where in it */
void app_tick(void)
{
    static char line[VL_TEXT_MAX + 32], title[VL_TEXT_MAX];
    int state = 0;
    uint32_t track = 0, ms = 0, len = 0;
    struct lib_track t;

    if (app_player)
        app_player->get(&state, &track, &ms, &len);
    /* (not while music plays: a write would starve the audio; it waits for a pause) */
    if (save_at && state != 1 && (int32_t)(lv_tick_get() - save_at) >= 0) {
        save_at = 0;
        settings_save();                        /* (a read-only volume, the simulator: not kept) */
        if (favs_changed) {
            favs_changed = 0;
            favs_save();
        }
    }
    if (!app_player)
        return;
    plays_tick(state ? track : 0xffffffffu, state == 1, lv_tick_get(), len);    /* (1: playing, 2: paused) */
    if (np_visible()) {
        np_tick();
        return;
    }
    if (!state) {
        vl_status(have_library ? "Nothing playing" : "No library yet");
        pad_playing("", 0);
        return;
    }
    title[0] = 0;
    if (!lib_track(track, &t) && lib_str(t.title, title, sizeof title) <= 0)
        lib_str(t.file, title, sizeof title);
    pad_playing(title, state);
    if (len)
        lv_snprintf(line, sizeof line, "%s %u:%02u / %u:%02u  %s", state == 2 ? "||" : ">", (unsigned)(ms / 60000),
                    (unsigned)(ms / 1000 % 60), (unsigned)(len / 60000), (unsigned)(len / 1000 % 60), title);
    else
        lv_snprintf(line, sizeof line, "%s %u:%02u  %s", state == 2 ? "||" : ">", (unsigned)(ms / 60000),
                    (unsigned)(ms / 1000 % 60), title);
    vl_status(line);
}

void app_battery(unsigned millivolts, int charging)
{
    pad_battery(millivolts, charging);
}

void app_set_play_mode(int mode)
{
    settings.play_mode = (uint8_t)mode;
    save_at = lv_tick_get() + 1000;
    if (app_player && app_player->mode)
        app_player->mode(mode);
}

void app_wheel(int steps)
{
    static char m[32];
    screen_activity();                          /* the wheel keeps a lit screen lit; it does not wake a dark one */
    stats.n[SN_WHEEL] += (uint32_t)(steps < 0 ? -steps : steps);
    app_volume += steps;
    app_volume = app_volume < 0 ? 0 : app_volume > 100 ? 100 : app_volume;
    settings.volume = (uint8_t)app_volume;
    save_at = lv_tick_get() + 3000;             /* once the wheel rests */
    lv_snprintf(m, sizeof m, "Volume %d", app_volume);
    if (np_visible())
        np_message(m);
    else if (pad_visible())
        pad_redraw();                           /* (its top bar has the number) */
    else
        vl_message(m);
    if (app_player)
        app_player->volume(app_volume);
}
