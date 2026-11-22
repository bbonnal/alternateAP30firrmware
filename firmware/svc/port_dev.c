/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The services' platform on the device (svcport.h): the eMMC by physical sector, the card,
 * the development log, FatFs for the files we create. */
#define SVCPORT_NO_ALIASES
#include <stdarg.h>
#include "svcport.h"
#include "board_ap30.h"
#include "emmc.h"
#include "ff.h"
#include "sd.h"
#include "text.h"

struct io_count emmc_io, sd_io, emmc_wio;
static uint32_t area_first, area_count;
#define INT_BASE (EMMC_PHYS_LBA0 + USERVOL_LBA)

uint32_t svc_int_base(void)
{
    return INT_BASE;
}

int svc_int_read(uint32_t sector, uint32_t count, void *buf)
{
    uint32_t t0 = ticks();
    emmc_io.cmds++;
    emmc_io.sectors += count;
    while (count) {
        uint32_t n = count > 32 ? 32 : count;
        int r = emmc_read_phys(sector, n, buf);
        if (r)
            return r;
        sector += n;
        count -= n;
        buf = (uint8_t *)buf + 512 * n;
    }
    emmc_io.us += ticks() - t0;
    return 0;
}

int svc_int_area(uint32_t first, uint32_t count)
{
    area_first = area_count = 0;
    if (!count)
        return 0;
    if (first < INT_BASE || first - INT_BASE >= USERVOL_SECTORS || count > USERVOL_SECTORS - (first - INT_BASE))
        return SVC_EPROTECT;
    area_first = first;
    area_count = count;
    return 0;
}

int svc_int_write(uint32_t sector, uint32_t count, const void *buf)
{
    if (!area_count || sector < area_first || count > area_count || sector - area_first > area_count - count)
        return SVC_EPROTECT;
    uint32_t t0 = ticks();
    int r = emmc_user_write(sector - INT_BASE, count, buf);   /* fenced to the user volume again */
    emmc_wio.cmds++;
    emmc_wio.sectors += count;
    emmc_wio.us += ticks() - t0;
    return r;
}

int svc_sd_read(uint32_t sector, uint32_t count, void *buf)
{
    uint32_t t0 = ticks();
    int r = sd_read(sector, count, buf);
    sd_io.cmds++;
    sd_io.sectors += count;
    sd_io.us += ticks() - t0;
    return r;
}

int svc_sd_ready(void)
{
    return sd.ready;
}

void svc_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    dlogv(fmt, ap);
    va_end(ap);
}

char *log_format(char *p, char *end, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(p, (unsigned)(end - p) + 1, fmt, ap);
    va_end(ap);
    return p + n;
}

/* hifi_prepare() and hifi_own_drop(): svc/hifi.c */

#include "crash.h"

/* A core B fault or stall, from the player: into the development log for now */
__attribute__((weak)) void crash_record(const struct crash_info *c)
{
    dlog("CRASH core %c: %s pc %08x lr %08x cfsr %08x bfar %08x", c->core, c->what, c->pc, c->lr, c->cfsr, c->bfar);
}

__attribute__((weak)) int audio_is_direct(void)
{
    return 0;                                   /* (images without svc/audio.c) */
}

int svc_create_contig(const char *path, uint32_t size, const uint8_t *first512)
{
    static FATFS fs;
    static FIL f;
    UINT bw;
    char dir[32];
    FRESULT r;

    if ((r = f_mount(&fs, "0:", 1)))
        return -100 - (int)r;
    int slash = -1;
    for (int i = 0; path[i]; i++)
        if (path[i] == '/')
            slash = i;
    if (slash > 3 && slash < (int)sizeof dir) {
        for (int i = 0; i < slash; i++)
            dir[i] = path[i];
        dir[slash] = 0;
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
    f_close(&f);
    if (r)
        f_unlink(path);
    f_mount(0, "0:", 0);
    return r ? -100 - (int)r : 0;
}
