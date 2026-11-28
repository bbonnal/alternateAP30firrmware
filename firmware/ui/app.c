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
#include "screen.h"
#include "setpage.h"
#include "settings.h"
#include "status.h"
#include "vlist.h"

int app_volume = 20;
const char *app_build = "";
static int favs_changed;
static uint32_t save_at;                /* settings changed: written at this time (0: nothing to write) */
void (*app_launch)(const char *app, const char *arg);
void (*app_loader)(void);
const struct app_player *app_player;
static int have_library;

/* ---- the library's lists (svc/libview.h): a = the list, b = its parameter ---- */
static uint32_t lib_count_(const struct vl_source *s)
{
    return lbv_count((int)s->a, s->b);
}

static void str(uint32_t ref, const char *unknown, char *out)
{
    if (lib_str(ref, out, VL_TEXT_MAX) <= 0)
        lv_snprintf(out, VL_TEXT_MAX, "%s", unknown);
}

static void lib_open_(const struct vl_source *s, uint32_t i);
static void to_playing(void);
/* settings.browse: what Home's Music tile opens */
enum { BROWSE_ARTISTS, BROWSE_ALBUMS, BROWSE_SONGS, BROWSE_GENRES, BROWSE_FOLDERS, BROWSES };
static uint32_t ids_buf[APP_IDS];       /* a queue being made: one for every screen */

/* The initial of an item of the three long lists, as the index sorts them: artists by name
 * ("The " skipped), albums by their artist, songs by title */
static uint32_t lib_section(const struct vl_source *s, uint32_t i)
{
    static char name[VL_TEXT_MAX];
    struct lib_artist a;
    struct lib_album al;
    struct lib_track t;
    uint32_t id, ref = 0;
    uint16_t k = 0xffff;
    int artist = s->a != LBV_SONGS;

    if (lbv_item((int)s->a, s->b, i, &id))
        return 0xffff;
    if (s->a == LBV_ARTISTS && !lib_artist(id, &a))
        ref = a.name;
    else if (s->a == LBV_ALBUMS && !lib_album(id, &al) && !lib_artist(al.artist, &a))
        ref = a.name;
    else if (s->a == LBV_SONGS && !lib_track(id, &t))
        ref = t.title;
    name[0] = 0;
    if (lib_str(ref, name, sizeof name) <= 0 && s->a == LBV_SONGS)
        lib_str(t.file, name, sizeof name);
    lib_key(name, artist, &k, 1, 0);
    return k < 'a' ? 0 : k;                     /* digits and signs: one section before the letters */
}

static void lib_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    uint32_t id;
    if (lbv_item((int)s->a, s->b, i, &id))
        return;
    switch (s->a) {
    case LBV_ARTISTS: {
        struct lib_artist a;
        if (!lib_artist(id, &a))
            str(a.name, "Unknown artist", main_);
        break;
    }
    case LBV_ARTIST_ALBUMS:
    case LBV_ALBUMS:
    case LBV_YEAR_ALBUMS:
    case LBV_GENRE_ALBUMS: {
        struct lib_album al;
        struct lib_artist a;
        if (lib_album(id, &al))
            break;
        str(al.name, "Unknown album", main_);
        if (s->a == LBV_ARTIST_ALBUMS) {
            if (al.year)
                lv_snprintf(sub, VL_TEXT_MAX, "%u", (unsigned)al.year);
        } else if (!lib_artist(al.artist, &a)) {
            str(a.name, "", sub);
            if (lv_strlen(sub) > 18)            /* keep room for the album's name */
                lv_strcpy(sub + 16, "..");
        }
        break;
    }
    case LBV_YEARS:
        if (id)
            lv_snprintf(main_, VL_TEXT_MAX, "%u", (unsigned)id);
        else
            lv_snprintf(main_, VL_TEXT_MAX, "No year");
        break;
    case LBV_GENRES: {
        struct lib_genre g;
        if (!lib_genre(id, &g))
            str(g.name, "No genre", main_);
        break;
    }
    case LBV_TRACKS:
    case LBV_SONGS: {
        struct lib_track t;
        char title[VL_TEXT_MAX];
        if (lib_track(id, &t))
            break;
        if (lib_str(t.title, title, sizeof title) <= 0)
            lib_str(t.file, title, sizeof title);
        if (s->a == LBV_TRACKS && t.track)
            lv_snprintf(main_, VL_TEXT_MAX, "%u  %s", (unsigned)t.track, title);
        else
            lv_snprintf(main_, VL_TEXT_MAX, "%s", title);
        if (s->a == LBV_SONGS) {
            str(t.artist, "", sub);
            if (lv_strlen(sub) > 18)
                lv_strcpy(sub + 16, "..");
        }
        break;
    }
    }
}

static void lib_open_(const struct vl_source *s, uint32_t i)
{
    static char title[VL_TEXT_MAX], sub[VL_TEXT_MAX];
    struct vl_source next = { 0, lib_count_, lib_item, lib_open_, 0, 0, 0 };
    uint32_t id;

    if (lbv_item((int)s->a, s->b, i, &id))
        return;
    title[0] = sub[0] = 0;
    lib_item(s, i, title, sub);
    switch (s->a) {
    case LBV_ARTISTS:
        next.a = LBV_ARTIST_ALBUMS;
        break;
    case LBV_YEARS:
        next.a = LBV_YEAR_ALBUMS;
        break;
    case LBV_GENRES:
        next.a = LBV_GENRE_ALBUMS;
        break;
    case LBV_ARTIST_ALBUMS:
    case LBV_ALBUMS:
    case LBV_YEAR_ALBUMS:
    case LBV_GENRE_ALBUMS:
        next.a = LBV_TRACKS;
        break;
    default: {                          /* a track: the list it is in becomes the queue */
        uint32_t *ids = ids_buf;
        uint32_t n = lbv_count((int)s->a, s->b), first = 0, k = 0;
        if (!app_player) {
            vl_message("No player on this build");
            return;
        }
        if (n > 512) {                  /* a long list (all the songs): from the one chosen on */
            first = i;
            n = n - i > 512 ? 512 : n - i;
        }
        for (uint32_t j = 0; j < n; j++)
            if (!lbv_item((int)s->a, s->b, first + j, &ids[k]))
                k++;
        if (app_player->start(ids, k, i - first))
            vl_message("This track cannot be played");
        else
            np_show();
        app_tick();
        return;
    }
    }
    next.b = id;
    vl_push(&next, title);
}

/* ---- settings ---- */
static const char *const emu_modes[] = { "Fit", "Fill", "1:1" };

static uint32_t set_count(const struct vl_source *s)
{
    (void)s;
    return app_eq ? 7 : 6;              /* (the equaliser comes last: the others keep their places) */
}

static void set_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    (void)s;
    switch (i) {
    case 0:
        lv_snprintf(main_, VL_TEXT_MAX, "Rebuild the library");
        if (have_library)
            lv_snprintf(sub, VL_TEXT_MAX, "%u tracks", (unsigned)lib_count(LIB_TRACKS));
        break;
    case 1:
        lv_snprintf(main_, VL_TEXT_MAX, "Game picture");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", emu_modes[settings.emu_mode % 3]);
        break;
    case 2:
        lv_snprintf(main_, VL_TEXT_MAX, "Screen off after");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", screen_timeout_name());
        break;
    case 3:
        lv_snprintf(main_, VL_TEXT_MAX, "Version");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", app_build);
        break;
    case 4:
        lv_snprintf(main_, VL_TEXT_MAX, "Browse music by");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", app_browse_name());
        break;
    case 5: {
        static const char *const order[4] = { "In order", "Shuffle", "Repeat", "Repeat one" };
        lv_snprintf(main_, VL_TEXT_MAX, "Play order");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", order[settings.play_mode % 4]);
        break;
    }
    case 6:
        lv_snprintf(main_, VL_TEXT_MAX, "Equaliser");
        lv_snprintf(sub, VL_TEXT_MAX, "%s", eqs_name());
        break;
    }
}

static void set_open(const struct vl_source *s, uint32_t i)
{
    (void)s;
    if (i == 0) {
        if (app_launch) {
            app_launch("libscan", "back");
        }      /* its own application: it needs the player's RAM */
        else
            vl_message("On the device only");
    } else if (i == 1) {
        settings.emu_mode = (uint8_t)((settings.emu_mode + 1) % 3);
        save_at = lv_tick_get() + 1000;
        vl_refresh();
    } else if (i == 2) {
        screen_timeout_next();
        save_at = lv_tick_get() + 1000;
        vl_refresh();
    } else if (i == 4) {
        settings.browse = (uint8_t)((settings.browse + 1) % BROWSES);
        save_at = lv_tick_get() + 1000;
        vl_refresh();
    } else if (i == 5) {
        app_set_play_mode((settings.play_mode + 1) % 4);
        vl_refresh();
    } else if (i == 6) {
        eqs_show();
    }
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

/* ---- home ---- */
enum { H_LIST, H_FAVS, H_FOLDERS, H_PLAYING, H_BT, H_GAMES, H_SETTINGS };
static const struct { const char *name; uint8_t what; uint32_t list; } home[] = {
    { "Artists", H_LIST, LBV_ARTISTS }, { "Albums", H_LIST, LBV_ALBUMS }, { "Songs", H_LIST, LBV_SONGS },
    { "Genres", H_LIST, LBV_GENRES }, { "Years", H_LIST, LBV_YEARS }, { "Favourites", H_FAVS, 0 },
    { "Folders", H_FOLDERS, 0 }, { "Now playing", H_PLAYING, 0 }, { "Bluetooth", H_BT, 0 }, { "Games", H_GAMES, 0 },
    { "Settings", H_SETTINGS, 0 },
};

static uint32_t home_count(const struct vl_source *s)
{
    (void)s;
    return sizeof home / sizeof home[0];
}

static void home_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    (void)s;
    lv_snprintf(main_, VL_TEXT_MAX, "%s", home[i].name);
    if (home[i].what == H_LIST && have_library)
        lv_snprintf(sub, VL_TEXT_MAX, "%u", (unsigned)lbv_count((int)home[i].list, 0));
    else if (home[i].what == H_FAVS && have_library)
        lv_snprintf(sub, VL_TEXT_MAX, "%u", (unsigned)favs_count());
    else if (home[i].what == H_BT) {
        lv_snprintf(sub, VL_TEXT_MAX, "%s", btui_summary());
        if (lv_strlen(sub) > 18)
            lv_strcpy(sub + 16, "..");
    }
}

static void home_open(const struct vl_source *s, uint32_t i)
{
    (void)s;
    switch (home[i].what) {
    case H_FOLDERS:
        files_open_volumes();
        return;
    case H_PLAYING:
        if (app_player)
            np_show();
        return;
    case H_BT:                                  /* without the link on this build: the logging tool */
        if (app_bt)
            btui_open();
        else if (app_launch)
            app_launch("btlog", 0);
        else
            vl_message("On the device only");
        return;
    case H_GAMES: {
        int r = files_open_games();
        if (r)
            vl_message(r == -1 ? "No card" : "No /ROMS folder on the card");
        return;
    }
    case H_SETTINGS: {
        static const struct vl_source set = { "Settings", set_count, set_item, set_open, 0, 0, 0 };
        vl_push(&set, "Settings");
        return;
    }
    }
    if (!have_library) {
        vl_message("No library: build it in Settings");
        return;
    }
    if (home[i].what == H_FAVS) {
        static const struct vl_source fav = { "Favourites", fav_count, fav_item, fav_open, 0, 0, 0 };
        vl_push(&fav, "Favourites");
        return;
    }
    struct vl_source next = { 0, lib_count_, lib_item, lib_open_, home[i].list, 0, 0 };
    if (home[i].list == LBV_ARTISTS || home[i].list == LBV_ALBUMS || home[i].list == LBV_SONGS)
        next.section = lib_section;
    vl_push(&next, home[i].name);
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

static void on_tracks(const uint32_t *ids, uint32_t n, uint32_t at)
{
    if (!app_player)
        vl_message("No player on this build");
    else if (app_player->start(ids, n, at))
        vl_message("This track cannot be played");
    else
        np_show();
    app_tick();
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
    files_on_tracks = on_tracks;
    vl_on_key = on_key;
    static const struct vl_source src = { "AP30", home_count, home_item, home_open, 0, 0, 0 };
    have_library = library_ok;
    if (library_ok)
        favs_load();
    app_volume = settings.volume;
    if (app_player && app_player->mode)
        app_player->mode(settings.play_mode);
    vl_init();
    np_init();
    btui_init();
    eqs_apply();
    vl_push(&src, "AP30");                      /* (under the pages now: its entries are opened from them) */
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
    if (key == LV_KEY_HOME)
        to_playing();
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

uint32_t app_lib_section(int list, uint32_t param, uint32_t i)
{
    struct vl_source s = { 0, 0, 0, 0, (uint32_t)list, param, 0 };
    return lib_section(&s, i);
}

uint32_t app_song_count(void)
{
    return have_library ? lib_count(LIB_TRACKS) : 0;
}

static const char *const browse_names[BROWSES] = { "Artists", "Albums", "Songs", "Genres", "Folders" };

const char *app_browse_name(void)
{
    return browse_names[settings.browse % BROWSES];
}

/* One of the lists that are still ui/vlist.c's, from a page: entry 'entry' of the old home list */
static void open_list(uint32_t entry)
{
    vl_focus();
    home_open(0, entry);
    if (vl_depth() == 1)                        /* nothing was opened */
        pad_show();
}

void app_open_browse(void)
{
    static const uint8_t entry[BROWSES] = { 0, 1, 2, 3, 6 };
    if (!have_library && settings.browse % BROWSES != BROWSE_FOLDERS)
        app_say("No library: build it in Settings");
    else if (settings.browse % BROWSES == BROWSE_ARTISTS)
        music_open_artists();
    else
        open_list(entry[settings.browse % BROWSES]);
}

void app_open_favourites(void)
{
    if (!have_library)
        app_say("No library: build it in Settings");
    else
        open_list(5);
}

void app_open_bluetooth(void)
{
    if (app_bt || app_launch)
        open_list(8);
    else
        app_say("On the device only");
}

void app_open_games(void)
{
    int r;
    vl_focus();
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

void app_diagnostics(void)
{
    if (app_launch)
        app_launch("diag", "back");
    else
        pad_message("Not in this build");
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

    if (save_at && (int32_t)(lv_tick_get() - save_at) >= 0) {
        save_at = 0;
        settings_save();                        /* (a read-only volume, the simulator: not kept) */
        if (favs_changed) {
            favs_changed = 0;
            favs_save();
        }
    }
    if (!app_player)
        return;
    if (np_visible()) {
        np_tick();
        return;
    }
    app_player->get(&state, &track, &ms, &len);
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
    status_battery(millivolts, charging);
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
