/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The tag reader (svc/tags.c) and the MP4 container reader (svc/mp4.c) against damaged files,
 * under the sanitizers: each file named is held in memory at its exact size and read as every
 * kind of file we play, in both modes of the tag reader, then opened as an MP4 at three places and its packets fed as
 * the player does.
 * Whatever the bytes, each call must come back and leave its strings ended.
 * usage: ap30-tagfuzz FILE... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hifi_proto.h"
#include "mp4.h"
#include "tags.h"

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

/* mp4.c's memcpy. A copy into the device's input ring (mp4_feed) lands in a stand-in here: the
 * place must lie inside the ring, and the source is read, so that the sanitizer sees it */
void *mp4_memcpy(void *d, const void *s, unsigned n)
{
    static uint8_t ring[HP_IN_SIZE];
    uintptr_t a = (uintptr_t)d;
    if (a >= HP_IN_BASE && a <= HP_IN_BASE + HP_IN_SIZE) {
        if (n > HP_IN_BASE + HP_IN_SIZE - a) {
            fprintf(stderr, "mp4: a write of %u bytes at %#lx leaves the input ring\n", n, (unsigned long)a);
            abort();
        }
        memmove(ring + (a - HP_IN_BASE), s, n);
        return d;
    }
    return memmove(d, s, n);
}

void svc_log(const char *fmt, ...)
{
    (void)fmt;
}

static int ended(const char *s, size_t n)
{
    return memchr(s, 0, n) != NULL;
}

int main(int argc, char **argv)
{
    unsigned titles = 0, mp4s = 0;
    unsigned long long fed = 0;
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
        for (int fields = 0; fields < 2; fields++)
            for (uint32_t codec = HP_CODEC_WAV; codec <= HP_CODEC_WAVPACK; codec++) {
                static struct tags t;
                memset(&t, 0x55, sizeof t);     /* nothing may rely on a cleared structure */
                tags_fields_only = fields;
                tags_read(&f, codec, &t);
                if (!ended(t.title, sizeof t.title) || !ended(t.artist, sizeof t.artist) ||
                    !ended(t.album, sizeof t.album) || !ended(t.albumartist, sizeof t.albumartist) ||
                    !ended(t.genre, sizeof t.genre)) {
                    fprintf(stderr, "%s: codec %u: a string without its end\n", argv[i], codec);
                    return 1;
                }
                titles += t.title[0] != 0;
            }
        static const uint32_t at[] = { 0, 1000, 3600000 };
        for (unsigned k = 0; k < 3; k++) {
            struct mp4_track tr;
            int r = mp4_open(&f, at[k], &tr);
            if (r > 0 || r < MP4_EUNSUPPORTED) {
                fprintf(stderr, "%s: mp4_open at %u: result %d\n", argv[i], at[k], r);
                return 1;
            }
            mp4s += r == MP4_OK;
            if (r == MP4_OK) {                  /* its packets, as the player feeds them to core B */
                uint32_t wr = 0, reads, n;
                for (int pass = 0; pass < 400 && !mp4_done(); pass++) {
                    uint32_t room = pass % 3 ? 8192 : 1 + (uint32_t)pass * 37 % 600;
                    n = mp4_feed(wr, room, &reads);
                    if (n > room) {
                        fprintf(stderr, "%s: mp4_feed gave %u bytes for a room of %u\n", argv[i], n, room);
                        return 1;
                    }
                    wr += n;
                    if (!n)
                        break;
                }
                fed += wr;
            }
        }
        free(data);
    }
    printf("%d files: %u titles read, %u MP4 opens, %llu bytes of packets\n", argc - 1, titles, mp4s, fed);
    return 0;
}
