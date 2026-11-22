/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "bt_store.h"
#include <stddef.h>
#include <string.h>
#include "fat.h"
#include "ff.h"

#define PATH  "0:/AP30/BT.BIN"
#define MAGIC 0x31445442u       /* "BTD1" */

struct file {
    uint32_t magic;
    uint8_t have, addr[6];
    char name[BT_NAME_MAX + 1];
    uint32_t sum;
};

static FATFS fs;
static FIL fp;

static uint32_t sum(const struct file *f)
{
    const uint8_t *p = (const uint8_t *)f;
    uint32_t a = 1, b = 0;
    for (uint32_t i = 0; i < offsetof(struct file, sum); i++) {
        a += p[i];
        b += a;
    }
    return b << 16 | (a & 0xffff);
}

int bt_store_load(struct bt_dev *d)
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
    if (n != sizeof f || f.magic != MAGIC || f.sum != sum(&f) || f.have != 1)
        return -1;
    memcpy(d->addr, f.addr, 6);
    memcpy(d->name, f.name, sizeof d->name);
    d->name[BT_NAME_MAX] = 0;
    return 0;
}

int bt_store_save(const struct bt_dev *d)
{
    struct file f;
    UINT n = 0;
    memset(&f, 0, sizeof f);
    f.magic = MAGIC;
    if (d) {
        f.have = 1;
        memcpy(f.addr, d->addr, 6);
        strncpy(f.name, d->name, BT_NAME_MAX);
    }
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
    return r || n != sizeof f ? -100 - (int)r : 0;
}
