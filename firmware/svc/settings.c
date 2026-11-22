/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "settings.h"
#include <stddef.h>
#include <string.h>
#include "fat.h"
#include "ff.h"

#define PATH  "0:/AP30/SETTINGS.BIN"
#define MAGIC 0x31544553u       /* "SET1" */

struct file {
    uint32_t magic;
    struct settings s;
    uint32_t sum;
};

struct settings settings = { .volume = 20 };
static struct settings saved;
static int have_saved;
static FATFS fs;
static FIL fp;

static uint32_t sum(const struct file *f)
{
    const uint8_t *p = (const uint8_t *)f;
    uint32_t a = 1, b = 0;                      /* Adler-32 without the modulus: the file is short */
    for (uint32_t i = 0; i < offsetof(struct file, sum); i++) {
        a += p[i];
        b += a;
    }
    return b << 16 | (a & 0xffff);
}

int settings_load(void)
{
    struct file f;
    UINT n = 0;
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r && !(r = f_open(&fp, PATH, FA_READ))) {
        r = f_read(&fp, &f, sizeof f, &n);
        f_close(&fp);
    }
    f_mount(0, "0:", 0);
    if (r)
        return -100 - (int)r;
    if (n != sizeof f || f.magic != MAGIC || f.sum != sum(&f))
        return -1;
    if (f.s.volume > 100)
        f.s.volume = 100;
    if (f.s.emu_mode > 2)
        f.s.emu_mode = 0;
    if (f.s.play_mode > 3)
        f.s.play_mode = 0;
    if (f.s.screen_off > 4)
        f.s.screen_off = 0;
    if (f.s.browse > 4)
        f.s.browse = 0;
    settings = saved = f.s;
    have_saved = 1;
    return 0;
}

int settings_save(void)
{
    struct file f;
    UINT n = 0;
    if (have_saved && !memcmp(&saved, &settings, sizeof saved))
        return 0;
    memset(&f, 0, sizeof f);
    f.magic = MAGIC;
    f.s = settings;
    f.sum = sum(&f);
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
    fat_forget();                               /* the read-only reader's cached sectors */
    if (r || n != sizeof f)
        return -100 - (int)r;
    saved = settings;
    have_saved = 1;
    return 0;
}
