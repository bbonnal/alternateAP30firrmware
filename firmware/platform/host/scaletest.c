/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* emu/scale.c against its definition, for every width it takes, with guard words after the line */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scale.h"

int main(void)
{
    static uint16_t src[SCALE_SRC], ref[SCALE_MAX];
    static uint32_t dst32[SCALE_MAX / 2 + 2];
    uint16_t *dst = (uint16_t *)dst32;
    int bad = 0;

    if (scale_set(SCALE_SRC - 1) != -1 || scale_set(SCALE_MAX + 1) != -1)
        bad++, printf("a width out of range was taken\n");
    srand(1);
    for (int w = SCALE_SRC; w <= SCALE_MAX; w++) {
        for (int i = 0; i < SCALE_SRC; i++)
            src[i] = (uint16_t)rand();
        scale_ref(ref, src, w);
        int room = (w + 3) & ~3;
        for (int swapped = 0; swapped < 2; swapped++) {
            memset(dst32, 0xa5, sizeof dst32);
            if (scale_set(w))
                bad++, printf("width %d refused\n", w);
            (swapped ? scale_line_swapped : scale_line)(dst, src);
            for (int i = 0; i < w; i++) {
                uint16_t want = swapped ? (uint16_t)(ref[i] << 8 | ref[i] >> 8) : ref[i];
                if (dst[i] != want) {
                    bad++;
                    printf("width %d%s: pixel %d is %04x, not %04x\n", w, swapped ? " swapped" : "", i, dst[i], want);
                    break;
                }
            }
            for (int i = room; i < SCALE_MAX + 4; i++)
                if (dst[i] != 0xa5a5) {
                    bad++;
                    printf("width %d: wrote past its room at %d\n", w, i);
                    break;
                }
        }
    }
    printf("scaletest: %s\n", bad ? "FAILED" : "all widths hold");
    return bad != 0;
}
