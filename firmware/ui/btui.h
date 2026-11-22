/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Bluetooth in the application: the screen (a list: on / off, the device remembered, a search,
 * the devices found, the link), the remote device's keys to the player, "music plays" to the
 * module, the device remembered in a file. The link logic is svc/bt_link.c; the platform gives
 * the module's power and bytes. */
#ifndef UI_BTUI_H
#define UI_BTUI_H

#include <stdint.h>

struct app_bt {
    void (*power)(int on);      /* 1: pins, UART and module on; 0: all off */
    void (*send)(const uint8_t *p, uint32_t n);
};
extern const struct app_bt *app_bt;     /* set by the platform before app_start(); 0: no Bluetooth here */

void btui_init(void);
void btui_open(void);                   /* the Bluetooth list */
void btui_toggle(void);                 /* on, or off */
void btui_rx(const uint8_t *p, uint32_t n);     /* bytes from the module, as they come */
void btui_service(void);                /* every pass of the main loop (every 10 ms or so at least) */
void btui_off(void);                    /* before another application is started */
const char *btui_summary(void);         /* for the home list: "Off", "Searching", the device's name... */

#endif
