/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The library's index file on the internal volume: /AP30/LIBRARY.IDX, contiguous, 512 bytes
 * + 8 MiB (docs/LIBRARY format of echo-mini-newfw, unchanged). Created with FatFs when it is
 * missing; found and read through the read-only FAT reader (fat.c), written sector by sector
 * inside its own extent (libbuild.c). */
#include "fat.h"
#include "library.h"
#include "svcport.h"

struct find {
    const char *name;
    struct fat_dirent e;
    int found;
};

static int same(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z')
            x -= 32;
        if (y >= 'a' && y <= 'z')
            y -= 32;
        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
}

static int find_cb(const struct fat_dirent *e, void *ctx)
{
    struct find *f = ctx;
    if (!same(e->name, f->name))
        return 0;
    f->e = *e;
    f->found = 1;
    return 1;
}

static int find_file(struct fat_file *out)
{
    static struct find f;
    struct fat_dir d;

    fat_root(FAT_VOL_INT, &d);
    f.name = LIB_DIR;
    f.found = 0;
    if (fat_list(&d, find_cb, &f) < 0 || !f.found || !(f.e.attr & FAT_ATTR_DIR))
        return -1;
    fat_dir_of(&f.e, &d);
    f.name = LIB_FILE;
    f.found = 0;
    if (fat_list(&d, find_cb, &f) < 0 || !f.found || (f.e.attr & FAT_ATTR_DIR))
        return -1;
    fat_file_of(&f.e, out);
    return 0;
}

int lib_file(struct fat_file *f)
{
    static uint8_t h[512] __attribute__((aligned(4)));
    int created = 0;

    if (find_file(f)) {
        lib_empty_header(h);
        int r = svc_create_contig("0:/" LIB_DIR "/" LIB_FILE, LIB_FILE_SIZE, h);
        if (r < 0) {
            log_printf("library: %s not created (%d)", LIB_FILE, r);
            return r;
        }
        fat_forget();
        if (find_file(f)) {
            log_printf("library: %s created but not found", LIB_FILE);
            return LIB_EDAMAGED;
        }
        created = 1;
    }
    uint32_t first, count;
    if (f->size != LIB_FILE_SIZE || fat_extent(f, &first, &count)) {
        log_printf("library: %s is not one (%u bytes%s): left as it is", LIB_FILE, f->size,
                   f->size == LIB_FILE_SIZE ? ", fragmented" : "");
        return LIB_EDAMAGED;
    }
    log_printf("library: %s %s, sectors %x + %u", LIB_FILE, created ? "created" : "found", first, count);
    return 0;
}
