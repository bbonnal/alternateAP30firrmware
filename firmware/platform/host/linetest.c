/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The emulator's line drawing (emu/gbline.h) against the core's own on random video states.
 *   ap30-linetest [ROUNDS] [SEED] */
#include <stdio.h>
#include <stdlib.h>
#include "gbe.h"

int main(int argc, char **argv)
{
    unsigned rounds = argc > 1 ? (unsigned)strtoul(argv[1], 0, 0) : 200000, seed = argc > 2 ? (unsigned)strtoul(argv[2], 0, 0) : 1;
    int bad = gbe_linetest(rounds, seed);

    printf("linetest: %u random lines, seed %u: %s (%d differ)\n", rounds, seed, bad ? "FAILED" : "all the same", bad);
    return bad != 0;
}
