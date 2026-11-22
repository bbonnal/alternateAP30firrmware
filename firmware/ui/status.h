/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The battery sign at the right end of a top bar: every screen has one, all show the same. */
#ifndef UI_STATUS_H
#define UI_STATUS_H

#include "lvgl.h"

#define STATUS_W 28                     /* the room it takes in the bar, with its margin */

void status_battery_create(lv_obj_t *bar);
void status_battery(unsigned millivolts, int charging);

#endif
