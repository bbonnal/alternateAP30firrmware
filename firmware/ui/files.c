/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Folder lists for the list screen: the two volumes, their folders (sorted by name, folders
 * first), and the games of /ROMS on the card. One folder's entries are kept in RAM at a time
 * (up to FILES_MAX); going back reads the parent again. */
#include "files.h"
#include "fat.h"
#include "library.h"
#include "lvgl.h"
#include "svcport.h"
#include "vlist.h"

#define FILES_MAX 256
#define NAME_MAX_ 64            /* a title bar's worth */
#define POOL      8192          /* the names of one folder, one after the other (32 bytes each on
                                 * average for a full folder; a name alone may be 127) */
#define DEPTH     8

struct ent {
    const char *name;           /* in the pool */
    uint32_t cluster, size;
    uint8_t attr, vol, contig;
};

static struct ent ents[FILES_MAX];
static char pool[POOL];
static uint32_t pool_n;
static uint16_t order[FILES_MAX];
static uint32_t nents;
static struct fat_dir dirs[DEPTH];      /* the folder shown at each level of the walk */
static int level;                       /* how many of them are in use */
static int games_only;
void (*files_on_file)(const char *name, int is_game);
void (*files_on_tracks)(const uint32_t *tracks, uint32_t n, uint32_t at);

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
    int dir = (e->attr & FAT_ATTR_DIR) != 0;
    if (games_only ? dir || !is_game(e->name) : !dir && !file_codec(e->name) && !is_game(e->name))
        return 0;
    uint32_t len = lv_strlen(e->name) + 1;
    if (nents >= FILES_MAX || len > POOL - pool_n)
        return 1;                               /* (a folder larger than that: its start is shown) */
    struct ent *d = &ents[nents++];
    d->name = pool + pool_n;
    lv_memcpy(pool + pool_n, e->name, len);
    pool_n += len;
    d->cluster = e->cluster;
    d->size = e->size;
    d->attr = e->attr;
    d->vol = e->vol;
    d->contig = e->contig;
    return 0;
}

static int before(const struct ent *a, const struct ent *b)
{
    int da = (a->attr & FAT_ATTR_DIR) != 0, db = (b->attr & FAT_ATTR_DIR) != 0;
    if (da != db)
        return da;
    return lib_cmp(a->name, b->name, 0) < 0;
}

static void load(const struct fat_dir *d)
{
    nents = 0;
    pool_n = 0;
    fat_list(d, add, 0);
    for (uint32_t i = 0; i < nents; i++) {      /* insertion sort: a folder is small */
        uint32_t j = i;
        for (; j && before(&ents[i], &ents[order[j - 1]]); j--)
            order[j] = order[j - 1];
        order[j] = (uint16_t)i;
    }
}

static uint32_t f_count(const struct vl_source *s)
{
    /* the list screen asks the level on top; coming back from a deeper one reads it again */
    if ((int)s->a != level) {
        level = (int)s->a;
        load(&dirs[level - 1]);
    }
    return nents;
}

static void f_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    (void)s;
    const struct ent *e = &ents[order[i]];
    lv_snprintf(main_, VL_TEXT_MAX, "%s", e->name);
    if (e->attr & FAT_ATTR_DIR)
        lv_snprintf(sub, VL_TEXT_MAX, ">");
}

static void f_open(const struct vl_source *s, uint32_t i)
{
    const struct ent *e = &ents[order[i]];
    if (!(e->attr & FAT_ATTR_DIR)) {
        if (is_game(e->name)) {
            if (files_on_file)
                files_on_file(e->name, 1);
            return;
        }
        /* music: the folder's files that the library knows, in the order shown, become the queue */
        static uint32_t ids[FILES_MAX];
        uint32_t n = 0, at = 0xffffffffu, t;
        for (uint32_t k = 0; k < nents; k++) {
            const struct ent *f = &ents[order[k]];
            if ((f->attr & FAT_ATTR_DIR) || !file_codec(f->name) || lib_find(f->vol, f->cluster, &t))
                continue;
            if (k == i)
                at = n;
            ids[n++] = t;
        }
        if (at == 0xffffffffu)
            vl_message("Not in the library: rebuild it in Settings");
        else if (files_on_tracks)
            files_on_tracks(ids, n, at);
        return;
    }
    if (level >= DEPTH) {
        vl_message("Too deep");
        return;
    }
    static char title[NAME_MAX_];
    struct vl_source next = *s;
    struct fat_dirent de = { 0 };
    de.cluster = e->cluster;
    de.size = e->size;
    de.attr = e->attr;
    de.vol = e->vol;
    de.contig = e->contig;
    lv_snprintf(title, sizeof title, "%s", e->name);
    fat_dir_of(&de, &dirs[level]);
    next.a = (uint32_t)level + 1;
    level++;
    load(&dirs[level - 1]);
    vl_push(&next, title);
}

/* ---- the top: the volumes ---- */
static uint32_t v_count(const struct vl_source *s)
{
    (void)s;
    level = 0;
    return 1 + (svc_sd_ready() && sdvol.mounted ? 1 : 0);
}

static void v_item(const struct vl_source *s, uint32_t i, char *main_, char *sub)
{
    (void)s;
    lv_snprintf(main_, VL_TEXT_MAX, "%s", i ? "Card" : "Internal memory");
    lv_snprintf(sub, VL_TEXT_MAX, ">");
}

static void v_open(const struct vl_source *s, uint32_t i)
{
    (void)s;
    static const struct vl_source f = { 0, f_count, f_item, f_open, 1, 0, 0 };
    games_only = 0;
    fat_root(i ? FAT_VOL_SD : FAT_VOL_INT, &dirs[0]);
    level = 1;
    load(&dirs[0]);
    vl_push(&f, i ? "Card" : "Internal memory");
}

void files_open_volumes(void)
{
    static const struct vl_source v = { 0, v_count, v_item, v_open, 0, 0, 0 };
    vl_push(&v, "Folders");
}

/* /ROMS of the card, the games only */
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
    static const struct vl_source f = { 0, f_count, f_item, f_open, 1, 0, 0 };
    static struct find fd;
    struct fat_dir root;

    if (!svc_sd_ready() || !sdvol.mounted)
        return -1;
    fat_root(FAT_VOL_SD, &root);
    fd.found = 0;
    fat_list(&root, find_roms, &fd);
    if (!fd.found)
        return -2;
    games_only = 1;
    fat_dir_of(&fd.e, &dirs[0]);
    level = 1;
    load(&dirs[0]);
    vl_push(&f, "Games");
    return 0;
}
