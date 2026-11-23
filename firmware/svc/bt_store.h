/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth devices known, in /AP30/BT.TXT on the internal volume: one per line, an address
 * then a name, written by the player and by hand (the module cannot be found by a phone or a PC,
 * nor does its search list them: it calls a device given its address, 2026-11-23). The first is
 * the device connected last, called again when Bluetooth is switched on. */
#ifndef BT_STORE_H
#define BT_STORE_H

#include "bt_link.h"

#define BT_KNOWN_MAX 8

/* The devices read into d; a missing file is made, with how to fill it in. How many, or < 0 */
int bt_store_load(struct bt_dev *d, int max);
int bt_store_save(const struct bt_dev *d, int n);       /* 0, or < 0 */

#endif
