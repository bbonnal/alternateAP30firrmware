/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "demo.h"
#include "lvgl.h"

int ui_demo_focus_changes, ui_demo_clicks, ui_demo_volume = 20;
static lv_obj_t *status, *bar;

static void on_focus(lv_event_t *e)
{
    ui_demo_focus_changes++;
    lv_obj_scroll_to_view(lv_event_get_target_obj(e), LV_ANIM_OFF);
}

static void on_click(lv_event_t *e)
{
    ui_demo_clicks++;
    lv_label_set_text_fmt(status, "clicked: %s", lv_label_get_text(lv_obj_get_child(lv_event_get_target_obj(e), 0)));
}

void ui_demo_wheel(int delta)
{
    ui_demo_volume += delta;
    ui_demo_volume = ui_demo_volume < 0 ? 0 : ui_demo_volume > 40 ? 40 : ui_demo_volume;
    lv_bar_set_value(bar, ui_demo_volume, LV_ANIM_OFF);
}

void ui_demo_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(0xffffff), 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(scr, 6, 0);
    lv_obj_set_style_pad_row(scr, 4, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "AP30 alternative firmware");
    status = lv_label_create(scr);
    lv_label_set_text(status, "D-pad: move  A: select  wheel: bar");
    bar = lv_bar_create(scr);
    lv_obj_set_size(bar, 284, 10);
    lv_bar_set_range(bar, 0, 40);
    lv_bar_set_value(bar, ui_demo_volume, LV_ANIM_OFF);

    lv_obj_t *list = lv_obj_create(scr);
    lv_obj_set_size(list, 284, 150);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(list, 4, 0);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x182838), 0);
    static const char *const names[] = { "Artists", "Albums", "Genres", "Folders", "Playlists", "Favourites",
                                         "Now playing", "Bluetooth", "Games", "Settings" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        lv_obj_t *b = lv_button_create(list);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_style_bg_color(b, lv_color_hex(0x244060), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xe08020), LV_STATE_FOCUSED);
        lv_obj_set_style_radius(b, 4, 0);
        lv_label_set_text(lv_label_create(b), names[i]);
        lv_obj_add_event_cb(b, on_click, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(b, on_focus, LV_EVENT_FOCUSED, NULL);
    }
}
