/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser on the Cortex-M3 (run_eq.sh): its numbers, to compare with the PC's. */
#include "devapp.h"
#include "emmc.h"
#include "../../platform/host/eqhash.h"
#include "../../platform/host/eqohash.h"

int main(void)
{
    dev_start("equaliser", 1);
    eq_hash_lines(dlog);
    eqo_hash_lines(dlog);
    dev_end();
}
