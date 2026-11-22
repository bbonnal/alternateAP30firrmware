/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth device connected last, kept in /AP30/BT.BIN on the internal volume: it is tried
 * again when Bluetooth is switched on. */
#ifndef BT_STORE_H
#define BT_STORE_H

#include "bt_link.h"

int bt_store_load(struct bt_dev *d);            /* 0: d filled; < 0: none (no file, a damaged one, forgotten) */
int bt_store_save(const struct bt_dev *d);      /* d = 0: forget it. 0, or < 0 */

#endif
