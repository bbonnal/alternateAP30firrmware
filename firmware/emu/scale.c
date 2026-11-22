/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "scale.h"

static int out_w = SCALE_SRC;
static uint8_t twice[SCALE_SRC];                /* 1: this source pixel is shown twice */

int scale_set(int width)
{
    if (width < SCALE_SRC || width > SCALE_MAX)
        return -1;
    out_w = width;
    /* source pixel x is shown by the outputs i with i * 160 / width == x */
    for (int x = 0; x < SCALE_SRC; x++)
        twice[x] = (uint8_t)(((x + 1) * width + SCALE_SRC - 1) / SCALE_SRC - (x * width + SCALE_SRC - 1) / SCALE_SRC - 1);
    return 0;
}

void scale_ref(uint16_t *dst, const uint16_t *src, int width)
{
    for (int i = 0; i < width; i++)
        dst[i] = src[i * SCALE_SRC / width];
}

#define SW(p) (swap ? (uint32_t)__builtin_bswap16((uint16_t)(p)) : (uint32_t)(p))

static inline __attribute__((always_inline)) void line(uint16_t *dst, const uint16_t *src, const int swap)
{
    uint32_t *d = (uint32_t *)(void *)dst;

    if (out_w == SCALE_SRC * 3 / 2) {           /* a a b  c c d: four pixels in, three words out */
        for (int n = SCALE_SRC / 4; n; n--) {
            uint32_t a = SW(src[0]), b = SW(src[1]), c = SW(src[2]), e = SW(src[3]);
            d[0] = a | a << 16;
            d[1] = b | c << 16;
            d[2] = c | e << 16;
            d += 3;
            src += 4;
        }
        return;
    }
    if (out_w == SCALE_SRC) {
        for (int n = SCALE_SRC / 2; n; n--) {
            *d++ = SW(src[0]) | SW(src[1]) << 16;
            src += 2;
        }
        return;
    }
    const uint8_t *t = twice;
    for (int n = SCALE_SRC; n; n--) {
        uint16_t p = (uint16_t)SW(*src++);
        *dst++ = p;
        if (*t++)
            *dst++ = p;
    }
}

void scale_line(uint16_t *dst, const uint16_t *src)
{
    line(dst, src, 0);
}

void scale_line_swapped(uint16_t *dst, const uint16_t *src)
{
    line(dst, src, 1);
}
