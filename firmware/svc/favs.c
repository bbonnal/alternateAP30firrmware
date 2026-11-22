/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "favs.h"
#include <stddef.h>
#include "fat.h"
#include "ff.h"
#include "library.h"

#define PATH  "0:/AP30/FAVS.BIN"
#define MAGIC 0x31564146u       /* "FAV1" */
#define NONE  0xffffffffu

static struct file {
    uint32_t magic, n;
    struct { uint32_t key, size; } e[FAVS_MAX];        /* key: volume << 31 | first cluster */
    uint32_t sum;
} f __attribute__((section(".screenram")));
static uint32_t track[FAVS_MAX] __attribute__((section(".screenram")));
static int loaded, dirty;
static FATFS fs;
static FIL fp;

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

static void empty(void)
{
    f.magic = MAGIC;
    f.n = 0;
    for (uint32_t i = 0; i < FAVS_MAX; i++)
        f.e[i].key = f.e[i].size = 0;
    loaded = 1;
}

int favs_load(void)
{
    UINT n = 0;
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r && !(r = f_open(&fp, PATH, FA_READ))) {
        r = f_read(&fp, &f, sizeof f, &n);
        f_close(&fp);
    }
    f_mount(0, "0:", 0);
    dirty = 0;
    if (r || n != sizeof f || f.magic != MAGIC || f.n > FAVS_MAX || f.sum != sum()) {
        empty();
        return r ? -100 - (int)r : -1;
    }
    for (uint32_t i = 0; i < f.n; i++) {        /* which tracks of today's library they are */
        struct lib_track t;
        uint32_t id;
        track[i] = NONE;
        if (!lib_find(f.e[i].key >> 31, f.e[i].key & 0x7fffffffu, &id) && !lib_track(id, &t) && t.size == f.e[i].size)
            track[i] = id;
    }
    loaded = 1;
    return 0;
}

int favs_save(void)
{
    UINT n = 0;
    if (!loaded || !dirty)
        return 0;
    f.sum = sum();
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
    if (r || n != sizeof f)
        return -100 - (int)r;
    dirty = 0;
    return 0;
}

uint32_t favs_count(void)
{
    uint32_t c = 0;
    for (uint32_t i = 0; loaded && i < f.n; i++)
        c += track[i] != NONE;
    return c;
}

uint32_t favs_track(uint32_t k)
{
    for (uint32_t i = 0; loaded && i < f.n; i++)
        if (track[i] != NONE && !k--)
            return track[i];
    return NONE;
}

int favs_has(uint32_t id)
{
    for (uint32_t i = 0; loaded && i < f.n; i++)
        if (track[i] == id)
            return 1;
    return 0;
}

int favs_toggle(uint32_t id)
{
    struct lib_track t;
    if (!loaded)
        empty();
    for (uint32_t i = 0; i < f.n; i++)
        if (track[i] == id) {                   /* out: the ones after it move up */
            for (; i + 1 < f.n; i++) {
                f.e[i] = f.e[i + 1];
                track[i] = track[i + 1];
            }
            f.n--;
            f.e[f.n].key = f.e[f.n].size = 0;
            dirty = 1;
            return 0;
        }
    if (f.n >= FAVS_MAX || lib_track(id, &t))
        return -1;
    f.e[f.n].key = t.vol << 31 | t.cluster;
    f.e[f.n].size = t.size;
    track[f.n++] = id;
    dirty = 1;
    return 1;
}
