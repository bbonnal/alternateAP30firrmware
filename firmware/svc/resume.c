/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "resume.h"
#include <stddef.h>
#include "fat.h"
#include "ff.h"
#include "library.h"
#include "play.h"

#define PATH  "0:/AP30/RESUME.BIN"
#define MAGIC 0x31534552u       /* "RES1" */

/* The queue holds track numbers of the index: they mean something for the index they came from
 * only. The file names that index by its track count and by the file of the track that played. */
static struct file {
    uint32_t magic, lib_tracks, cluster, size;
    struct play_snap snap;
    uint32_t sum;
} f __attribute__((section(".screenram")));
static FATFS fs;
static FIL fp;
static uint32_t on_disk;                /* the checksum of what the file holds (0: unknown) */

static uint32_t sum(void)
{
    const uint8_t *p = (const uint8_t *)&f;
    uint32_t a = 1, b = 0;
    for (uint32_t i = 0; i < offsetof(struct file, sum); i++) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

int resume_save(void)
{
    struct lib_track t;
    UINT n = 0;
    if (play_snapshot(&f.snap) || lib_track(f.snap.q[f.snap.ord[f.snap.pos]], &t))
        return 0;
    f.magic = MAGIC;
    f.lib_tracks = lib_count(LIB_TRACKS);
    f.cluster = t.cluster;
    f.size = t.size;
    f.sum = sum();
    if (f.sum == on_disk)
        return 0;                               /* nothing moved since */
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r) {
        f_mkdir("0:/AP30");
        if (!(r = f_open(&fp, PATH, FA_WRITE | FA_CREATE_ALWAYS))) {
            r = f_write(&fp, &f, sizeof f, &n);
            FRESULT c = f_close(&fp);
            r = r ? r : c;
        }
    }
    f_mount(0, "0:", 0);
    fat_forget();
    if (r || n != sizeof f) {
        on_disk = 0;
        return -100 - (int)r;
    }
    on_disk = f.sum;
    return 0;
}

int resume_load(void)
{
    struct lib_track t;
    UINT n = 0;
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r && !(r = f_open(&fp, PATH, FA_READ))) {
        r = f_read(&fp, &f, sizeof f, &n);
        f_close(&fp);
    }
    f_mount(0, "0:", 0);
    if (r)
        return -100 - (int)r;
    if (n != sizeof f || f.magic != MAGIC || f.sum != sum())
        return -1;
    if (f.snap.n > PLAY_QUEUE_MAX || f.snap.pos >= f.snap.n || f.snap.ord[f.snap.pos] >= f.snap.n)
        return -1;
    if (f.lib_tracks != lib_count(LIB_TRACKS) || lib_track(f.snap.q[f.snap.ord[f.snap.pos]], &t) ||
        t.cluster != f.cluster || t.size != f.size)
        return -2;                              /* another library since */
    if (play_restore(&f.snap))
        return -1;
    on_disk = f.sum;
    return 0;
}
