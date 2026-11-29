/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The games of /ROMS on the card, for the list screen, sorted by name (up to FILES_MAX). (The
 * folders of both volumes were listed here too until 2026-11-29: the music is shown by artist
 * only now.) */
#include "files.h"
#include "fat.h"
#include "library.h"
#include "lvgl.h"
#include "svcport.h"
#include "vlist.h"

#define FILES_MAX 256
#define POOL      8192          /* the names of the folder, one after the other (32 bytes each on
                                 * average for a full folder; a name alone may be 127) */

static const char *names[FILES_MAX];    /* in the pool */
static char pool[POOL];
static uint32_t pool_n, nents;
static uint16_t order[FILES_MAX];
void (*files_on_file)(const char *name, int is_game);

static int is_game(const char *n)
{
    uint32_t l = lv_strlen(n);
    const char *e3 = l > 3 ? n + l - 3 : "", *e4 = l > 4 ? n + l - 4 : "";
    return ((e3[0] == '.') && (e3[1] | 32) == 'g' && (e3[2] | 32) == 'b') ||
           ((e4[0] == '.') && (e4[1] | 32) == 'g' && (e4[2] | 32) == 'b' && (e4[3] | 32) == 'c');
}

static int add(const struct fat_dirent *e, void *ctx)
{
    (void)ctx;
    if ((e->attr & FAT_ATTR_DIR) || !is_game(e->name))
        return 0;
    uint32_t len = lv_strlen(e->name) + 1;
    if (nents >= FILES_MAX || len > POOL - pool_n)
        return 1;                               /* (a folder larger than that: its start is shown) */
    names[nents++] = pool + pool_n;
    lv_memcpy(pool + pool_n, e->name, len);
    pool_n += len;
    return 0;
}

static void load(const struct fat_dir *d)
{
    nents = 0;
    pool_n = 0;
    fat_list(d, add, 0);
    for (uint32_t i = 0; i < nents; i++) {      /* insertion sort: a folder is small */
        uint32_t j = i;
        for (; j && lib_cmp(names[i], names[order[j - 1]], 0) < 0; j--)
            order[j] = order[j - 1];
        order[j] = (uint16_t)i;
    }
}

static uint32_t f_count(const struct vl_source *s)
{
    (void)s;
    return nents;
}

static void f_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    (void)s;
    (void)sub;
    lv_snprintf(main_, VL_TEXT_MAX, "%s", names[order[i]]);
}

static void f_open(const struct vl_source *s, uint32_t i)
{
    (void)s;
    if (files_on_file)
        files_on_file(names[order[i]], 1);
}

/* /ROMS of the card */
struct find {
    struct fat_dirent e;
    int found;
};

static int find_roms(const struct fat_dirent *e, void *ctx)
{
    struct find *f = ctx;
    if (!(e->attr & FAT_ATTR_DIR) || lib_cmp(e->name, "ROMS", 0))
        return 0;
    f->e = *e;
    f->found = 1;
    return 1;
}

int files_open_games(void)
{
    static const struct vl_source f = { 0, f_count, f_item, f_open, 0, 0, 0, 0 };
    static struct find fd;
    struct fat_dir root, roms;

    if (!svc_sd_ready() || !sdvol.mounted)
        return -1;
    fat_root(FAT_VOL_SD, &root);
    fd.found = 0;
    fat_list(&root, find_roms, &fd);
    if (!fd.found)
        return -2;
    fat_dir_of(&fd.e, &roms);
    load(&roms);
    vl_push(&f, "Games");
    return 0;
}
