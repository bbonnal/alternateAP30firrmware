/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "dac.h"

static void nothing(void) {}
static void nothing_u8(uint8_t v) { (void)v; }
static void nothing_int(int v) { (void)v; }

const struct dac_ops dac_none = { "none", 0, nothing, nothing_u8, nothing, nothing_u8, nothing_u8, nothing_int, nothing };
const struct dac_ops *dac = &dac_none;
uint32_t dac_errors;
