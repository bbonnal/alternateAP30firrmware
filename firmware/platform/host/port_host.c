/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The services' platform on a PC (svc/svcport.h): the two volumes are disk image files, the
 * device's fixed work memories are mapped at the same addresses, FatFs runs over the images. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include "ff.h"
#include "diskio.h"
#include "host_port.h"
#include "svcport.h"

struct io_count emmc_io, sd_io, emmc_wio;
static FILE *img[2];
static uint32_t img_sectors[2], sd_part;
static uint32_t area_first, area_count;
int host_log_quiet;

int host_open_image(int vol, const char *path, int writable)
{
    img[vol] = fopen(path, writable ? "r+b" : "rb");
    if (!img[vol])
        return -1;
    fseeko(img[vol], 0, SEEK_END);
    img_sectors[vol] = (uint32_t)(ftello(img[vol]) / 512);
    return 0;
}

static int io(int vol, uint32_t sector, uint32_t count, void *buf, int write)
{
    if (!img[vol] || sector >= img_sectors[vol] || count > img_sectors[vol] - sector)
        return SVC_EIO;
    fseeko(img[vol], (off_t)sector * 512, SEEK_SET);
    size_t n = write ? fwrite(buf, 512, count, img[vol]) : fread(buf, 512, count, img[vol]);
    if (write)
        fflush(img[vol]);
    return n == count ? 0 : SVC_EIO;
}

int svc_int_read(uint32_t sector, uint32_t count, void *buf)
{
    emmc_io.cmds++;
    emmc_io.sectors += count;
    return io(0, sector, count, buf, 0);
}

int svc_int_area(uint32_t first, uint32_t count)
{
    area_first = first;
    area_count = count;
    return 0;
}

int svc_int_write(uint32_t sector, uint32_t count, const void *buf)
{
    if (!area_count || sector < area_first || sector + count > area_first + area_count)
        return SVC_EPROTECT;
    emmc_wio.cmds++;
    emmc_wio.sectors += count;
    return io(0, sector, count, (void *)(uintptr_t)buf, 1);
}

int svc_sd_read(uint32_t sector, uint32_t count, void *buf)
{
    sd_io.cmds++;
    sd_io.sectors += count;
    return io(1, sector, count, buf, 0);
}

int svc_sd_ready(void) { return img[1] != NULL; }
uint32_t svc_int_base(void) { return 0; }

uint32_t ticks(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u);
}

void wdt_kick(void) {}

void svc_log(const char *fmt, ...)
{
    if (host_log_quiet)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
}

char *log_format(char *p, char *end, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(p, (size_t)(end - p) + 1, fmt, ap);
    va_end(ap);
    return n < 0 ? p : p + n > end ? end : p + n;
}

/* Core B's RAM (384 KiB at 0x01000000) and the 96 KiB of SYSRAM at 0x03020000 that the
 * library's build uses on the device, at the same addresses here */
void hifi_prepare(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    static const struct { uintptr_t at; size_t len; } m[] = { { 0x01000000u, 0x60000 }, { 0x03020000u, 0x18000 } };
    for (unsigned i = 0; i < 2; i++) {
        void *p = mmap((void *)m[i].at, m[i].len, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (p != (void *)m[i].at) {
            fprintf(stderr, "host: cannot map %zu bytes at %#lx\n", m[i].len, (unsigned long)m[i].at);
            exit(3);
        }
    }
}

void hifi_own_drop(void) {}

/* ---- FatFs over the same images (volume 0: internal, 1: card) ---- */
DSTATUS disk_status(BYTE pdrv) { return pdrv < 2 && img[pdrv] ? 0 : STA_NOINIT; }
DSTATUS disk_initialize(BYTE pdrv) { return disk_status(pdrv); }

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    return io(pdrv, (uint32_t)sector, count, buff, 0) ? RES_ERROR : RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    return io(pdrv, (uint32_t)sector, count, (void *)(uintptr_t)buff, 1) ? RES_ERROR : RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buff = img_sectors[pdrv]; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buff = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
    }
    return RES_PARERR;
}

DWORD get_fattime(void)
{
    return (DWORD)(2026 - 1980) << 25 | 11u << 21 | 20u << 16;
}

int svc_create_contig(const char *path, uint32_t size, const uint8_t *first512)
{
    static FATFS fs;
    FIL f;
    UINT bw;
    char dir[64];
    int r;

    (void)sd_part;
    if ((r = f_mount(&fs, "0:", 1)))
        return -100 - r;
    const char *slash = strrchr(path, '/');
    if (slash && slash - path > 3 && (size_t)(slash - path) < sizeof dir) {
        memcpy(dir, path, (size_t)(slash - path));
        dir[slash - path] = 0;
        f_mkdir(dir);
    }
    r = f_open(&f, path, FA_WRITE | FA_CREATE_NEW);
    if (r == FR_EXIST) {
        f_mount(0, "0:", 0);
        return 0;
    }
    if (!r)
        r = f_expand(&f, size, 1);
    if (!r)
        r = f_write(&f, first512, 512, &bw);
    if (!r)
        r = f_lseek(&f, size);
    f_close(&f);
    if (r)
        f_unlink(path);
    f_mount(0, "0:", 0);
    return r ? -100 - r : 0;
}
