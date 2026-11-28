/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Settings as a page (ui/pad.h): Up and Down go through the settings, Left and Right change the
 * one under the mark (A does too, forwards: one hand is enough). A setting that is a thing to
 * do (the library rebuilt, the USB disk, the loader's mode for new firmware) is done by A. Select puts the setting under
 * the mark back as it was when the page was opened. */
#include "setpage.h"
#include "app.h"
#include "pad.h"
#include "screen.h"
#include "settings.h"

enum { S_BROWSE, S_ORDER, S_SCREEN, S_LOCKED, S_GAME, S_REBUILD, S_USB, S_DIAG, S_VERSION, S_LOADER, S_COUNT };
#define ROWS 4
#define X    20
#define W    256
#define TALL 46                         /* the row under the mark: its name, and its value between two arrows */
#define ROW  28

static int sel, top;
static struct settings before;

static int count(void)
{
    return app_loader ? S_COUNT : S_COUNT - 1;
}

static const char *name(int i)
{
    static const char *const n[S_COUNT] = { "Browse music by", "Play order", "Screen off after", "Keys when locked", "Game picture",
                                            "Rebuild the library", "USB disk", "Diagnostics", "Version", "Loader mode" };
    return n[i];
}

static const char *value(int i)
{
    static const char *const order[4] = { "In order", "Shuffle", "Repeat", "Repeat one" };
    static const char *const game[3] = { "Fit", "Fill", "1:1" };
    static char s[24];
    switch (i) {
    case S_BROWSE:  return app_browse_name();
    case S_ORDER:   return order[settings.play_mode % 4];
    case S_SCREEN:  return screen_timeout_name();
    case S_LOCKED:  return settings.locked_keys ? "Skip, pause" : "Asleep";
    case S_GAME:    return game[settings.emu_mode % 3];
    case S_REBUILD:
        lv_snprintf(s, sizeof s, "%u songs", (unsigned)app_song_count());
        return s;
    case S_USB:     return "Music, games";
    case S_DIAG:    return "Keys, pins";
    case S_VERSION: return app_build ? app_build : "";
    default:        return "USB";
    }
}

/* 1: Left and Right change it; 0: A does it (or nothing does: the version) */
static int is_value(int i)
{
    return i <= S_GAME;
}

static void change(int i, int dir)
{
    /* the screen's times in the order of their length (their numbers are in the order they came) */
    static const uint8_t by_time[5] = { 4, 0, 1, 2, 3 };
    int k = 0;
    switch (i) {
    case S_BROWSE:
        settings.browse = (uint8_t)((settings.browse + 5 + dir) % 5);
        break;
    case S_ORDER:
        app_set_play_mode((settings.play_mode + 4 + dir) % 4);
        break;
    case S_SCREEN:
        while (k < 4 && by_time[k] != settings.screen_off % 5)
            k++;
        settings.screen_off = by_time[(k + 5 + dir) % 5];
        break;
    case S_LOCKED:
        settings.locked_keys = !settings.locked_keys;
        break;
    case S_GAME:
        settings.emu_mode = (uint8_t)((settings.emu_mode + 3 + dir) % 3);
        break;
    default:
        return;
    }
    app_settings_changed();
}

static void paint(lv_layer_t *l)
{
    int y = PAD_TOP + 7;
    for (int i = top; i < count() && i < top + ROWS; i++) {
        if (i == sel) {
            pad_fill(l, X, y, W, TALL - 2, P_TILE, 9);
            pad_frame(l, X, y, W, TALL - 2, P_ACCENT, 9, 2);
            pad_text(l, &ap30_font_12, P_DIM, X + 12, y + 4, W - 24, name(i), LV_TEXT_ALIGN_LEFT);
            pad_text(l, &ap30_font_14, P_TEXT, X + 30, y + 21, W - 60, value(i), LV_TEXT_ALIGN_CENTER);
            if (is_value(i)) {                  /* two arrows: Left and Right change it */
                pad_line(l, X + 20, y + 26, X + 14, y + 31, 2, P_ACCENT);
                pad_line(l, X + 14, y + 31, X + 20, y + 36, 2, P_ACCENT);
                pad_line(l, X + W - 20, y + 26, X + W - 14, y + 31, 2, P_ACCENT);
                pad_line(l, X + W - 14, y + 31, X + W - 20, y + 36, 2, P_ACCENT);
            }
            y += TALL;
        } else {
            pad_fill(l, X, y, W, ROW - 2, P_TILE, 8);
            pad_text(l, &ap30_font_12, P_TEXT, X + 12, y + 5, 140, name(i), LV_TEXT_ALIGN_LEFT);
            pad_text(l, &ap30_font_12, P_DIM, X + 150, y + 5, W - 162, value(i), LV_TEXT_ALIGN_RIGHT);
            y += ROW;
        }
    }
}

static void hints(struct pad_hints *h)
{
    if (is_value(sel))
        h->select = "As it was";
    else if (sel == S_REBUILD)
        h->a = "Rebuild";
    else if (sel == S_LOADER)
        h->a = "Restart";
    else if (sel == S_USB)
        h->a = "Connect";
    else if (sel == S_DIAG)
        h->a = "Open";
    h->b = "Back";
}

static int key(uint32_t k)
{
    switch (k) {
    case LV_KEY_UP:
    case LV_KEY_DOWN: {
        uint32_t u = (uint32_t)sel;
        pad_step(&u, (uint32_t)count(), k == LV_KEY_UP ? -1 : 1);
        sel = (int)u;
        break;
    }
    case LV_KEY_LEFT:
        change(sel, -1);
        break;
    case LV_KEY_RIGHT:
        change(sel, 1);
        break;
    case LV_KEY_ENTER:
        if (is_value(sel))
            change(sel, 1);
        else if (sel == S_REBUILD)
            app_rebuild_library();
        else if (sel == S_LOADER && app_loader)
            app_loader();
        else if (sel == S_USB)
            app_usb_disk();
        else if (sel == S_DIAG)
            app_diagnostics();
        break;
    case LV_KEY_END:                            /* Select: as it was when the page was opened */
        if (sel == S_BROWSE)
            settings.browse = before.browse;
        else if (sel == S_ORDER)
            app_set_play_mode(before.play_mode);
        else if (sel == S_SCREEN)
            settings.screen_off = before.screen_off;
        else if (sel == S_LOCKED)
            settings.locked_keys = before.locked_keys;
        else if (sel == S_GAME)
            settings.emu_mode = before.emu_mode;
        else
            return 1;
        app_settings_changed();
        break;
    default:
        return 0;
    }
    if (sel < top)
        top = sel;
    if (sel >= top + ROWS)
        top = sel - ROWS + 1;
    pad_redraw();
    return 1;
}

static void describe(char *out, uint32_t max)
{
    uint32_t n = 0;
    for (int i = 0; i < count() && n < max; i++)
        n += (uint32_t)lv_snprintf(out + n, max - n, i == sel ? "[%s=%s] " : "%s=%s / ", name(i), value(i));
}

static const struct pad_page page = { "settings", paint, key, hints, describe, 0 };

void setpage_open(void)
{
    before = settings;
    sel = top = 0;
    pad_push(&page);
}
