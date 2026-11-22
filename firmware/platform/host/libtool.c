/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The library code on a PC, over disk images:
 *   ap30-lib mkdisk IMAGE SIZE_MIB DIR     a FAT32 image holding the tree DIR (made with FatFs)
 *   ap30-lib build INTERNAL.img [CARD.img] builds the index into the internal image
 *   ap30-lib art INTERNAL.img CARD.img OUT.ppm   the covers of all the albums, decoded (ui/art.c)
 *   ap30-lib show INTERNAL.img [CARD.img] [N]   counts, then the first N entries of each view
 */
#define _GNU_SOURCE
#include "art.h"
#include <dirent.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define DIR FF_DIR              /* FatFs has a DIR of its own */
#include "ff.h"
#undef DIR
#include "fat.h"
#include "host_port.h"
#include "libbuild.h"
#include "library.h"
#include "svcport.h"

static int copy_tree(const char *src, const char *dst, unsigned long *files, unsigned long long *bytes)
{
    DIR *d = opendir(src);
    struct dirent *e;
    static char buf[1 << 16];
    if (!d)
        return -1;
    while ((e = readdir(d))) {
        char s[4096], t[4096];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(s, sizeof s, "%s/%s", src, e->d_name);
        snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        if (stat(s, &st))
            continue;
        if (S_ISDIR(st.st_mode)) {
            FRESULT r = f_mkdir(t);
            if (r && r != FR_EXIST) {
                fprintf(stderr, "mkdir %s: %d\n", t, r);
                continue;
            }
            copy_tree(s, t, files, bytes);
        } else if (S_ISREG(st.st_mode)) {
            FIL f;
            FILE *in = fopen(s, "rb");
            FRESULT r = f_open(&f, t, FA_WRITE | FA_CREATE_ALWAYS);
            if (!in || r) {
                fprintf(stderr, "copy %s: %d\n", t, r);
                if (in)
                    fclose(in);
                continue;
            }
            size_t n;
            UINT bw;
            while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
                if (f_write(&f, buf, (UINT)n, &bw) || bw != n) {
                    fprintf(stderr, "write %s failed (image full?)\n", t);
                    break;
                }
                *bytes += n;
            }
            f_close(&f);
            fclose(in);
            ++*files;
        }
    }
    closedir(d);
    return 0;
}

static int cmd_mkdisk(const char *path, unsigned mib, const char *dir)
{
    FILE *f = fopen(path, "wb");
    if (!f || ftruncate(fileno(f), (off_t)mib << 20)) {
        perror(path);
        return 1;
    }
    fclose(f);
    if (host_open_image(0, path, 1))
        return 1;
    static BYTE work[1 << 16];
    static FATFS fs;
    MKFS_PARM p = { FM_FAT32 | FM_SFD, 2, 0, 0, 0 };
    FRESULT r = f_mkfs("0:", &p, work, sizeof work);
    if (r || (r = f_mount(&fs, "0:", 1))) {
        fprintf(stderr, "mkfs/mount: %d\n", r);
        return 1;
    }
    unsigned long files = 0;
    unsigned long long bytes = 0;
    if (dir)
        copy_tree(dir, "0:", &files, &bytes);
    f_mount(0, "0:", 0);
    printf("%s: %u MiB, %lu files, %llu MiB copied\n", path, mib, files, bytes >> 20);
    return 0;
}

static int mount_all(int argc, char **argv, int writable)
{
    if (argc < 1 || host_open_image(0, argv[0], writable)) {
        fprintf(stderr, "cannot open the internal image\n");
        return -1;
    }
    if (fat_mount(svc_int_base())) {
        fprintf(stderr, "no FAT32 volume in %s\n", argv[0]);
        return -1;
    }
    if (argc > 1 && argv[1][0] != '-' && (argv[1][0] < '0' || argv[1][0] > '9')) {
        if (host_open_image(1, argv[1], 0) || fat_mount_sd()) {
            fprintf(stderr, "no FAT32/exFAT volume in %s\n", argv[1]);
            return -1;
        }
    }
    return 0;
}

static int progress(int phase, uint32_t done, uint32_t total)
{
    static int last = -1;
    if (phase != last) {
        last = phase;
        fprintf(stderr, "phase %d: %u of %u\n", phase, done, total);
    }
    return 0;
}

static int cmd_build(int argc, char **argv)
{
    if (mount_all(argc, argv, 1))
        return 1;
    hifi_prepare();             /* the fixed work memories: lib_build() touches one before it asks */
    struct lb_hooks h = { progress };
    struct lb_result r;
    int e = lib_build(&h, &r);
    printf("lib_build: %d; %u tracks (%u read, %u reused), %u artists, %u albums, %u genres, %u bytes, %u ms\n",
           e, r.tracks, r.read, r.reused, r.artists, r.albums, r.genres, r.bytes, r.ms);
    return e ? 1 : 0;
}

static struct fat_file libf;
static struct fat_cursor libc_;

static int lib_rd(void *ctx, uint32_t off, void *buf, uint32_t n)
{
    (void)ctx;
    return fat_pread(&libf, &libc_, off, buf, n) == (int)n ? 0 : -1;
}

static int cmd_show(int argc, char **argv)
{
    if (mount_all(argc, argv, 0))
        return 1;
    unsigned n = 12;
    if (argc > 1 && argv[argc - 1][0] >= '0' && argv[argc - 1][0] <= '9')
        n = (unsigned)atoi(argv[argc - 1]);
    host_log_quiet = 1;
    if (lib_file(&libf)) {
        fprintf(stderr, "no index file\n");
        return 1;
    }
    struct lib_io io = { lib_rd, 0 };
    int e = lib_open(&io);
    if (e) {
        fprintf(stderr, "lib_open: %d\n", e);
        return 1;
    }
    printf("artists %u, albums %u, genres %u, tracks %u\n", lib_count(LIB_ARTISTS), lib_count(LIB_ALBUMS),
           lib_count(LIB_GENRES), lib_count(LIB_TRACKS));
    char s[256], s2[256], s3[256];
    printf("-- artists\n");
    for (uint32_t i = 0; i < lib_count(LIB_ARTISTS) && i < n; i++) {
        struct lib_artist a;
        lib_artist(i, &a);
        lib_str(a.name, s, sizeof s);
        printf("  %-40s %u albums\n", s[0] ? s : "(unknown)", a.albums);
    }
    printf("-- albums\n");
    for (uint32_t i = 0; i < lib_count(LIB_ALBUMS) && i < n; i++) {
        struct lib_album al;
        struct lib_artist a;
        lib_album(i, &al);
        lib_artist(al.artist, &a);
        lib_str(al.name, s, sizeof s);
        lib_str(a.name, s2, sizeof s2);
        printf("  %-44s %-28s %4u  %2u tracks\n", s[0] ? s : "(unknown)", s2, al.year, al.tracks);
    }
    printf("-- genres\n");
    for (uint32_t i = 0; i < lib_count(LIB_GENRES) && i < n; i++) {
        struct lib_genre g;
        lib_genre(i, &g);
        lib_str(g.name, s, sizeof s);
        printf("  %-40s %u albums\n", s[0] ? s : "(none)", g.albums);
    }
    printf("-- tracks of the first album with more than 3\n");
    for (uint32_t i = 0; i < lib_count(LIB_ALBUMS); i++) {
        struct lib_album al;
        lib_album(i, &al);
        if (al.tracks <= 3)
            continue;
        for (uint32_t k = 0; k < al.tracks && k < n; k++) {
            struct lib_track t;
            lib_track(al.first_track + k, &t);
            lib_str(t.title, s, sizeof s);
            lib_str(t.file, s2, sizeof s2);
            lib_str(t.artist, s3, sizeof s3);
            printf("  %u.%02u %-40s %-24s [%s] codec %u vol %u\n", t.disc, t.track, s, s3, s2, t.codec, t.vol);
        }
        break;
    }
    return 0;
}

/* The cover of the first track of every album, as the device would decode it: a sheet of them
 * (PPM) and what could not be read */
static int cmd_art(int argc, char **argv)
{
    if (argc < 2 || mount_all(argc - 1, argv, 0))
        return 1;
    host_log_quiet = 1;
    if (lib_file(&libf)) {
        fprintf(stderr, "no index file\n");
        return 1;
    }
    struct lib_io io = { lib_rd, 0 };
    if (lib_open(&io)) {
        fprintf(stderr, "no index\n");
        return 1;
    }
    uint32_t n = lib_count(LIB_ALBUMS), cols = 16, rows = (n + cols - 1) / cols, count[5] = { 0 };
    static uint16_t px[ART_SIZE * ART_SIZE];
    uint8_t *sheet = calloc(cols * ART_SIZE * rows * ART_SIZE, 3);
    for (uint32_t i = 0; i < n; i++) {
        struct lib_album al;
        char s[256];
        lib_album(i, &al);
        int r = art_track(al.first_track, px, 0x2104);
        count[-r]++;
        if (r < ART_ENONE) {
            lib_str(al.name, s, sizeof s);
            printf("album %u (%s): %d\n", i, s, r);
        }
        for (uint32_t y = 0; y < ART_SIZE; y++)
            for (uint32_t x = 0; x < ART_SIZE; x++) {
                uint16_t v = px[y * ART_SIZE + x];
                uint8_t *o = sheet + (((i / cols) * ART_SIZE + y) * cols * ART_SIZE + (i % cols) * ART_SIZE + x) * 3;
                o[0] = (uint8_t)((v >> 11) << 3);
                o[1] = (uint8_t)((v >> 5 & 63) << 2);
                o[2] = (uint8_t)((v & 31) << 3);
            }
    }
    FILE *f = fopen(argv[argc - 1], "wb");
    if (!f) {
        perror(argv[argc - 1]);
        return 1;
    }
    fprintf(f, "P6\n%u %u\n255\n", cols * ART_SIZE, rows * ART_SIZE);
    fwrite(sheet, 3, cols * ART_SIZE * rows * ART_SIZE, f);
    fclose(f);
    free(sheet);
    printf("%u albums: %u decoded, %u without a picture, %u read errors, %u not decodable, %u too large\n", n,
           count[0], count[1], count[2], count[3], count[4]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "mkdisk"))
        return cmd_mkdisk(argv[2], (unsigned)atoi(argv[3]), argc > 4 ? argv[4] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "build"))
        return cmd_build(argc - 2, argv + 2);
    if (argc >= 3 && !strcmp(argv[1], "show"))
        return cmd_show(argc - 2, argv + 2);
    if (argc >= 4 && !strcmp(argv[1], "art"))
        return cmd_art(argc - 2, argv + 2);
    fprintf(stderr, "usage: ap30-lib mkdisk IMAGE SIZE_MIB [DIR] | build INT.img [CARD.img] | show INT.img [CARD.img] [N] | art INT.img [CARD.img] OUT.ppm\n");
    return 2;
}
