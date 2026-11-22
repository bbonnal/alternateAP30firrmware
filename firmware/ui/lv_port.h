/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* LVGL on the AP30: the panel as a display with partial rendering (ADR 0004), the key ladder
 * as a keypad. */
#ifndef LV_PORT_H
#define LV_PORT_H

#include "lvgl.h"

void lv_port_init(void);        /* lv_init, tick, display, keypad with the default group */
extern lv_indev_t *lv_port_keypad;
extern int lv_port_arrows_move_focus;
void lv_port_key_swallow(void);         /* the key now down is not to be reported */
int lv_port_key_down(void);            /* a key is down right now (not debounced; ui/screen.c) */
extern const char *lv_port_script;      /* keys by script (lv_port.c), 0: the real keys */
extern uint32_t lv_port_flush_us, lv_port_flush_count, lv_port_flush_px;   /* time in the flush */

#endif
