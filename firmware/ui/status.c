/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "status.h"
#include "theme.h"

#define BODY_W 20
#define BODY_H 10
#define MAX_SIGNS 4

static lv_obj_t *fill[MAX_SIGNS];
static int signs, shown = -1;

void status_battery_create(lv_obj_t *bar)
{
    if (signs >= MAX_SIGNS)
        return;
    lv_obj_t *body = lv_obj_create(bar);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, BODY_W, BODY_H);
    lv_obj_set_style_border_width(body, 1, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_radius(body, 2, 0);
    lv_obj_align(body, LV_ALIGN_RIGHT_MID, -BAR_PAD - 3, 0);
    lv_obj_t *nub = lv_obj_create(bar);
    lv_obj_remove_style_all(nub);
    lv_obj_set_size(nub, 2, 4);
    lv_obj_set_style_bg_color(nub, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
    lv_obj_align(nub, LV_ALIGN_RIGHT_MID, -BAR_PAD, 0);
    lv_obj_t *f = lv_obj_create(body);
    lv_obj_remove_style_all(f);
    lv_obj_set_pos(f, 1, 1);
    lv_obj_set_size(f, 0, BODY_H - 4);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    fill[signs++] = f;
    shown = -1;
}

/* A resting lithium cell: millivolts to per cent (while it charges the voltage reads high: the
 * sign turns green and the level is only a hint) */
static int percent(unsigned mv)
{
    static const struct { uint16_t mv; uint8_t pc; } t[] = {
        { 3300, 0 }, { 3400, 3 }, { 3500, 7 }, { 3600, 15 }, { 3700, 30 }, { 3800, 50 }, { 3900, 65 },
        { 4000, 80 }, { 4100, 90 }, { 4200, 100 },
    };
    if (mv <= t[0].mv)
        return 0;
    for (unsigned i = 1; i < sizeof t / sizeof t[0]; i++)
        if (mv < t[i].mv)
            return t[i - 1].pc + (int)((mv - t[i - 1].mv) * (unsigned)(t[i].pc - t[i - 1].pc) / (unsigned)(t[i].mv - t[i - 1].mv));
    return 100;
}

void status_battery(unsigned mv, int charging)
{
    int pc = percent(mv), key = pc / 5 * 2 + (charging ? 1 : 0);
    if (key == shown)
        return;
    shown = key;
    uint32_t colour = charging ? 0x4cc36a : pc < 15 ? 0xe0503c : C_TEXT;
    int w = (BODY_W - 4) * pc / 100;
    for (int i = 0; i < signs; i++) {
        lv_obj_set_width(fill[i], w < 2 ? 2 : w);
        lv_obj_set_style_bg_color(fill[i], lv_color_hex(colour), 0);
    }
}
