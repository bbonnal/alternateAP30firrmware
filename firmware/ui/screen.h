/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The screen goes dark after a time without a key (a setting) and comes back on any key; that
 * key does nothing else. While it is dark nothing is drawn: the caller leaves lv_timer_handler()
 * out, and what changed meanwhile is drawn when the light returns (the panel keeps its picture). */
#ifndef UI_SCREEN_H
#define UI_SCREEN_H

#include <stdint.h>

extern void (*screen_light)(int on);    /* the platform's backlight; called on each change */
int screen_service(void);               /* every pass of the main loop; 1: lit, draw */
int screen_lit(void);
void screen_set(int on);
void screen_push(void);                 /* the wheel pushed briefly: dark and locked (no key brings the light
                                         * back, only the next push), or lit again */
/* While locked, with settings.locked_keys on: Left, Right and A (as LV_KEY_LEFT, _RIGHT, _ENTER)
 * are given here once per press, debounced, and the screen stays dark (the car, the pocket) */
extern void (*screen_locked_key)(uint32_t key);
int screen_locked(void);
void screen_activity(void);             /* something was used (the wheel): the time starts again */
uint32_t screen_idle_ms(void);          /* since the last key or screen_activity() */
const char *screen_timeout_name(void);  /* the setting, for the Settings list */
void screen_timeout_next(void);         /* the setting's next value */

#endif
