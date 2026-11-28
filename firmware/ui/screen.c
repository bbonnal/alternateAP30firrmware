/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "screen.h"
#include "board_ap30.h"
#include "lv_port.h"
#include "settings.h"

/* settings.screen_off: 0 must be a sound default, so the order is not the order of the times */
static const uint16_t secs[] = { 30, 60, 300, 0, 15 };
static const char *const names[] = { "30 s", "1 min", "5 min", "Never", "15 s" };
#define CHOICES (sizeof secs / sizeof secs[0])
#define WAKE_MS 30              /* a key must be down this long to bring the light back */

void (*screen_light)(int on);
void (*screen_locked_key)(uint32_t key);
static int lit = 1, locked;
static uint32_t last, down_since, polled;
static int was_down;

const char *screen_timeout_name(void)
{
    return names[settings.screen_off % CHOICES];
}

void screen_timeout_next(void)
{
    settings.screen_off = (uint8_t)((settings.screen_off + 1) % CHOICES);
}

int screen_locked(void)
{
    return !lit && locked;
}

int screen_lit(void)
{
    return lit;
}

void screen_activity(void)
{
    last = lv_tick_get();
}

uint32_t screen_idle_ms(void)
{
    return lv_tick_get() - last;
}

void screen_set(int on)
{
    on = !!on;
    last = lv_tick_get();
    locked = 0;
    if (on == lit)
        return;
    lit = on;
    if (on)                                     /* the key that woke it is not a command */
        lv_port_key_swallow();
    if (screen_light)
        screen_light(on);
}

void screen_push(void)
{
    int lock = lit;
    screen_set(!lit);
    locked = lock;
}

/* Locked: a key read the same three times in a row (30 ms) counts, once, and only after the
 * keys were free (two keys at once read as another key on the ladder: never a press) */
static void locked_keys(void)
{
    static int cand = KEY_NONE, n, cur = KEY_NONE;
    int k = lv_port_key_now();
    if (k != cand) {
        cand = k;
        n = 0;
        return;
    }
    if (++n != 3)
        return;
    int was = cur;
    cur = k;
    if (was != KEY_NONE || k == KEY_NONE || !settings.locked_keys || !screen_locked_key)
        return;
    if (k == KEY_LEFT)
        screen_locked_key(LV_KEY_LEFT);
    else if (k == KEY_RIGHT)
        screen_locked_key(LV_KEY_RIGHT);
    else if (k == KEY_A)
        screen_locked_key(LV_KEY_ENTER);
}

int screen_service(void)
{
    uint32_t now = lv_tick_get();
    if (now - polled < 10)                      /* the keys are read 100 times a second at most */
        return lit;
    polled = now;
    int down = lv_port_key_down();
    if (down && !was_down)
        down_since = now;
    was_down = down;
    if (lit) {
        uint32_t t = secs[settings.screen_off % CHOICES] * 1000u;
        if (down)
            last = now;
        else if (t && now - last >= t)
            screen_set(0);
    } else if (!locked && down && now - down_since >= WAKE_MS)
        screen_set(1);
    else if (locked)
        locked_keys();
    return lit;
}
