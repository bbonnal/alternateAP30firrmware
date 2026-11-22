/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* M4 first step: LVGL on the device, no RTOS yet. A list that can be walked with the D-pad,
 * a bar that follows the wheel, frame and flush times in the development log. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "lcd.h"
#include "lv_port.h"
#include "demo.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef LVDEMO_SECONDS
#define LVDEMO_SECONDS 8
#endif

int main(void)
{
    dev_start("AP30 lvgl " BUILD_ID, 1);
    uint32_t t0 = millis();
    lv_port_init();

    ui_demo_create();
    dlog("lvgl: init and first screen built in %u ms", millis() - t0);

    /* the wheel, polled here for this demo: one step per edge of A, debounced by 2 ms */
    int a_prev = gpio_get(PIN_WHEEL_A);
    uint32_t a_time = 0, frames = 0, worst = 0, t_end = millis() + LVDEMO_SECONDS * 1000u, busy = 0;
    uint32_t keys_seen = 0;
    t0 = millis();
    while ((int32_t)(t_end - millis()) > 0) {
        uint32_t f0 = ticks();
        lv_timer_handler();
        uint32_t dt = ticks() - f0;
        busy += dt;
        if (dt > worst)
            worst = dt;
        if (dt > 1000)
            frames++;
        int a = gpio_get(PIN_WHEEL_A);
        if (a != a_prev && millis() - a_time >= 2) {
            a_prev = a;
            a_time = millis();
            ui_demo_wheel(a == gpio_get(PIN_WHEEL_B) ? 1 : -1);
            t_end = millis() + LVDEMO_SECONDS * 1000u;
        }
        if ((uint32_t)(ui_demo_focus_changes + ui_demo_clicks) != keys_seen) {
            keys_seen = (uint32_t)(ui_demo_focus_changes + ui_demo_clicks);
            t_end = millis() + LVDEMO_SECONDS * 1000u;
        }
        wdt_kick();
    }
    uint32_t total = millis() - t0;
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    dlog("lvgl: %u ms run, %u ms inside lv_timer_handler, %u heavy passes, worst pass %u us", total,
         busy / 1000, frames, worst);
    dlog("lvgl: flush: %u calls, %u px, %u ms; %u ns per pixel", lv_port_flush_count, lv_port_flush_px,
         lv_port_flush_us / 1000, lv_port_flush_px ? (lv_port_flush_us * 10 / (lv_port_flush_px / 100)) : 0);
    dlog("lvgl: heap %u total, %u free, %u max used, %u%% fragmented; focus changes %d, clicks %d, wheel %d",
         (unsigned)mon.total_size, (unsigned)mon.free_size, (unsigned)mon.max_used, mon.frag_pct,
         ui_demo_focus_changes, ui_demo_clicks, ui_demo_volume);

    /* a full-screen redraw, timed */
    lv_obj_invalidate(lv_screen_active());
    uint32_t f0 = ticks(), fl0 = lv_port_flush_us;
    lv_refr_now(NULL);
    dlog("lvgl: full redraw %u us, of which flush %u us", ticks() - f0, lv_port_flush_us - fl0);
    dev_end();
}
