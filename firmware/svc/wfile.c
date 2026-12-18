/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "wfile.h"
#include <string.h>
#include "fat.h"
#include "ff.h"
#include "perf.h"

static FATFS fs __attribute__((section(".screenram")));
static FIL fp __attribute__((section(".screenram")));
static int is_open, wrote;

static int wf_open_(const char *path, int write)
{
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r && write)
        f_mkdir("0:/AP30");
    if (!r)
        r = f_open(&fp, path, write ? FA_READ | FA_WRITE | FA_OPEN_ALWAYS : FA_READ);
    if (r) {
        f_mount(0, "0:", 0);
        return -100 - (int)r;
    }
    is_open = 1;
    wrote = 0;
    return 0;
}

static int wf_read_(uint32_t off, void *buf, uint32_t n)
{
    UINT got = 0;
    memset(buf, 0, n);
    if (!is_open)
        return -1;
    if (off >= f_size(&fp))
        return 0;
    if (f_lseek(&fp, off) || f_read(&fp, buf, n, &got))
        return -1;
    return (int)got;
}

static int wf_write_(uint32_t off, const void *buf, uint32_t n)
{
    static const uint8_t zero[64];
    UINT put = 0;
    if (!is_open)
        return -1;
    wrote = 1;
    if (f_size(&fp) < off && f_lseek(&fp, f_size(&fp)))
        return -1;
    while (f_size(&fp) < off) {                 /* (FatFs leaves an area it extends undefined) */
        uint32_t k = (uint32_t)(off - f_size(&fp));
        k = k > sizeof zero ? sizeof zero : k;
        if (f_write(&fp, zero, k, &put) || put != k)
            return -1;
    }
    if (f_lseek(&fp, off) || f_write(&fp, buf, n, &put) || put != n)
        return -1;
    return 0;
}

static int wf_close_(void)
{
    FRESULT r = FR_OK;
    if (is_open) {
        r = f_close(&fp);
        f_mount(0, "0:", 0);
    }
    if (wrote)
        fat_forget();                           /* the read-only reader's cached sectors */
    is_open = wrote = 0;
    return r ? -100 - (int)r : 0;
}

int wf_open(const char *path, int write)
{
    const char *pp = perf_begin("wf open");
    int r = wf_open_(path, write);
    perf_end(pp);
    return r;
}

int wf_read(uint32_t off, void *buf, uint32_t n)
{
    const char *pp = perf_begin("wf read");
    int r = wf_read_(off, buf, n);
    perf_end(pp);
    return r;
}

int wf_write(uint32_t off, const void *buf, uint32_t n)
{
    const char *pp = perf_begin("wf write");
    int r = wf_write_(off, buf, n);
    perf_end(pp);
    return r;
}

int wf_close(void)
{
    const char *pp = perf_begin("wf close");
    int r = wf_close_();
    perf_end(pp);
    return r;
}
