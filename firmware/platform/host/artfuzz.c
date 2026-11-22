/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The cover reader (ui/art.c) against damaged files, under the sanitizers: each file named is
 * taken as a music file held in memory, its picture looked for and decoded. Whatever the bytes,
 * the answer must be a result code. usage: ap30-artfuzz FILE... (prints a count of each result) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "art.h"
#include "library.h"

static uint8_t *data;
static uint32_t size;

int fat_pread(const struct fat_file *f, struct fat_cursor *c, uint32_t pos, void *buf, uint32_t n)
{
    (void)f;
    (void)c;
    if (pos > size || n > size - pos)
        return -1;
    memcpy(buf, data + pos, n);
    return (int)n;
}

int lib_track(uint32_t i, struct lib_track *t)
{
    (void)i;
    (void)t;
    return -1;
}

int main(int argc, char **argv)
{
    static uint16_t px[ART_SIZE * ART_SIZE];
    unsigned count[5] = { 0 }, none = 0;
    for (int i = 1; i < argc; i++) {
        FILE *in = fopen(argv[i], "rb");
        if (!in) {
            perror(argv[i]);
            return 2;
        }
        fseek(in, 0, SEEK_END);
        size = (uint32_t)ftell(in);
        rewind(in);
        data = malloc(size ? size : 1);         /* exactly its size: a read past the end is seen */
        if (fread(data, 1, size, in) != size)
            return 2;
        fclose(in);
        struct fat_file f = { .size = size };
        uint32_t off = 0, len = 0;
        int r = art_find(&f, &off, &len);
        if (r)
            none++;
        else
            r = art_decode(&f, off, len, px, 0);
        if (r > 0 || r < ART_EBIG) {
            fprintf(stderr, "%s: result %d\n", argv[i], r);
            return 1;
        }
        count[-r]++;
        free(data);
    }
    printf("%d files: %u decoded, %u none, %u read, %u format, %u too large (%u without a picture found)\n", argc - 1,
           count[0], count[1], count[2], count[3], count[4], none);
    return 0;
}
