/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Polled keys and wheel for the images that have no LVGL: press events from the ladder and the
 * wheel push, wheel steps from the two phases. */
#include "board_ap30.h"

int key_pressed(void)
{
    static int cand = KEY_NONE, cur = KEY_NONE;
    static uint32_t since, last_poll;
    uint32_t now = millis();

    if (now == last_poll)
        return KEY_NONE;
    last_poll = now;
    int k = gpio_get(PIN_WHEEL_PUSH) ? KEY_PUSH : key_ladder(adc_read(ADC_KEYS));
    if (k == KEY_GAP)
        return KEY_NONE;
    if (k != cand) {
        cand = k;
        since = now;
        return KEY_NONE;
    }
    if (now - since < 30 || k == cur)
        return KEY_NONE;
    cur = k;
    return k;                                   /* KEY_NONE on a release: not an event */
}

int wheel_steps(void)
{
    static int a_prev = -1;
    static uint32_t a_time;
    int a = gpio_get(PIN_WHEEL_A);

    if (a_prev < 0)
        a_prev = a;
    if (a == a_prev || millis() - a_time < 2)   /* contact bounce: seen on the device */
        return 0;
    a_prev = a;
    a_time = millis();
    return a == gpio_get(PIN_WHEEL_B) ? 1 : -1;
}
