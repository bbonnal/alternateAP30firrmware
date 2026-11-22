/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/player.c */
/* Core A's three looks into an Ogg file before core B plays it: the length, the rate of its
 * positions, and for a seek the page to start from. (Out of player.c, unchanged, so that the
 * PC's ap30-play runs them too.) */
#include "oggseek.h"
#include "bytes.h"

/* Read buffer of the three Ogg scans below (they run one after the other): 8 KiB, and a page
 * header across the end of the previous read */
static uint8_t ogg_buf[8192 + 27];

/* Ogg: granule position of the last page (the stream length), from the end of the file;
 * 0 when none is found in the last 64 KiB */
uint64_t ogg_end_granule(const struct fat_file *f)
{
    uint8_t *buf = ogg_buf;
    struct fat_cursor c = { 0, 0 };
    uint32_t end = f->size;
    for (int k = 0; k < 8 && end > 27; k++) {
        uint32_t start = end > 8192 ? end - 8192 : 0;
        uint32_t n = end - start + (end < f->size ? 27 : 0);   /* overlap: a header across */
        if (n > f->size - start)
            n = f->size - start;
        if (fat_pread(f, &c, start, buf, n) != (int)n)
            return 0;
        for (int i = (int)n - 27; i >= 0; i--) {
            const uint8_t *h = buf + i;
            if (h[0] != 'O' || h[1] != 'g' || h[2] != 'g' || h[3] != 'S' || h[4])
                continue;
            uint32_t lo = le32(h + 6), hi = le32(h + 10);
            if (lo != 0xffffffffu || hi != 0xffffffffu)
                return lo | (uint64_t)hi << 32;
        }
        end = start;
    }
    return 0;
}

/* Ogg, for a seek: the granule rate (48 kHz for Opus, the rate of the Vorbis identification
 * header), 0 when unknown */
uint32_t ogg_rate(const struct fat_file *f)
{
    uint8_t *b = ogg_buf;
    struct fat_cursor c = { 0, 0 };
    uint32_t n = f->size < 512 ? f->size : 512;
    if (fat_pread(f, &c, 0, b, n) != (int)n || n < 27 || b[0] != 'O' || b[3] != 'S' ||
        27u + b[26] + 16 > n)
        return 0;
    const uint8_t *p = b + 27 + b[26];
    if (!__builtin_memcmp(p, "OpusHead", 8))
        return 48000;
    if (p[0] == 1 && !__builtin_memcmp(p + 1, "vorbis", 6))
        return le32(p + 12);
    return 0;
}

/* Ogg, for a seek: offset of the last page whose granule is <= target (playback starts there,
 * up to a page before the target), 0 when none is found. The range [lo, hi) of the offsets to
 * read from shrinks around it, from 'start' (the page where the comment header ends, past a
 * cover picture: no granule there, 0 when unknown): a guess in proportion to the granules at its
 * ends (end: the last granule of the file, 0 when unknown), the middle whenever a guess did not
 * halve the range; each step reads from there to the first page with a granule. Exact: it stops
 * once the first such page after the best one is past the target. *reads: the reads done. */
uint32_t ogg_page_before(const struct fat_file *f, uint64_t target, uint64_t end,
                                uint32_t start, uint32_t *reads)
{
    uint8_t *b = ogg_buf;
    struct fat_cursor c = { 0, 0 };
    uint32_t lo = start < f->size ? start : 0, hi = f->size, best = 0;
    uint64_t glo = 0, ghi = end;
    int guess = end > 0;
    for (int it = 0; it < 40 && hi > lo; it++) {
        uint32_t mid = lo + (hi - lo) / 2, span = hi - lo;
        if (guess && ghi > glo && target >= glo) {
            uint64_t d = (uint64_t)(hi - lo) * (target - glo) / (ghi - glo);
            d = d > 8192 ? d - 8192 : 0;        /* a little before: the page before the target */
            mid = lo + (uint32_t)d;
            if (mid > hi - 1)
                mid = hi - 1;
        }
        uint32_t at = mid, keep = 0;
        int found = 0;
        /* the first page after mid that ends a packet: pages are up to 64 KiB, read on */
        while (!found && at < f->size && at - mid < 72 * 1024) {
            uint32_t n = f->size - at < 8192 ? f->size - at : 8192;
            if (fat_pread(f, &c, at, b + keep, n) != (int)n)
                return best;
            (*reads)++;
            uint32_t total = keep + n, i;
            for (i = 0; i + 27 <= total; i++) {
                const uint8_t *h = b + i;
                if (h[0] != 'O' || h[1] != 'g' || h[2] != 'g' || h[3] != 'S' || h[4] || h[5] > 7)
                    continue;
                uint32_t lo32 = le32(h + 6), hi32 = le32(h + 10);
                if (lo32 == 0xffffffffu && hi32 == 0xffffffffu)
                    continue;                   /* no packet ends on this page */
                uint32_t page = at - keep + i;
                uint64_t gp = lo32 | (uint64_t)hi32 << 32;
                if (gp <= target) {
                    if (gp)                     /* (position 0: a header page, nothing to start from) */
                        best = page;
                    lo = page + 27;
                    glo = gp;
                } else {
                    hi = mid;
                    ghi = gp;                   /* that of a page after mid: an upper bound */
                }
                found = 1;
                break;
            }
            if (found)
                break;
            keep = total < 26 ? total : 26;     /* a header across two reads */
            for (uint32_t k = 0; k < keep; k++)
                b[k] = b[total - keep + k];
            at += n;
        }
        if (!found)
            hi = mid;
        guess = found && (hi - lo) * 2 <= span;
    }
    return best;
}
