/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The development log: text lines kept in RAM, written to the eMMC at the end of a run
 * (the last 256 sectors of slot 1; emmc.h) and readable over USB (msc.c, vendor FF E1). */
#include <stdarg.h>
#include "emmc.h"
#include "board_ap30.h"
#include "text.h"

#define DLOG_BYTES (DEVLOG_SECTORS * 512u)
static union {
    uint32_t w[DLOG_BYTES / 4];
    char c[DLOG_BYTES];
} lg;
static unsigned lg_len = 16;                    /* after the header */

void dlogv(const char *fmt, va_list ap)
{
    char line[200];
    int n = ksnprintf(line, sizeof line, "%6u ", millis());
    n += kvsnprintf(line + n, sizeof line - (unsigned)n - 1, fmt, ap);
    line[n++] = '\n';
    for (int i = 0; i < n && lg_len < DLOG_BYTES - 1; i++)
        lg.c[lg_len++] = line[i];
}

void dlog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    dlogv(fmt, ap);
    va_end(ap);
}

const char *dlog_text(unsigned *len)
{
    *len = lg_len - 16;
    return lg.c + 16;
}

#define MAGIC_DONE 0x474f4c44u                  /* "DLOG": a run's log, complete */
#define MAGIC_MORE 0x434f4c44u                  /* "DLOC": written before one application started
                                                 * another, which takes it up (dlog_resume) */
static uint32_t back[8 * 512 / 4];

static int flush(uint32_t magic)
{
    uint32_t sum = 0;

    for (unsigned i = lg_len; i < DLOG_BYTES; i++)
        lg.c[i] = 0;
    for (unsigned i = 16; i < lg_len; i++)
        sum = sum * 31 + (uint8_t)lg.c[i];
    lg.w[0] = 0x30335041;                       /* "AP30" */
    lg.w[1] = magic;
    lg.w[2] = lg_len - 16;
    lg.w[3] = sum;
    for (uint32_t s = 0; s < DEVLOG_SECTORS; s += 8) {     /* written and read back by 4 KiB */
        int r = emmc_write_devlog(s, 8, &lg.w[s * 128]);
        if (r)
            return r;
        if ((r = emmc_read(DEVLOG_LBA + s, 8, back)))
            return r;
        for (unsigned i = 0; i < 8 * 128; i++)
            if (back[i] != lg.w[s * 128 + i])
                return -100;
    }
    return 0;
}

int dlog_flush(void)
{
    return flush(MAGIC_DONE);
}

int dlog_chain(void)
{
    return flush(MAGIC_MORE);
}

/* At the start of an application that another one started: the log that one left comes first,
 * the lines written so far after it. Nothing is done when the log on the eMMC is not of that
 * kind (a start from power-off, an older run). */
void dlog_resume(void)
{
    if (emmc_read(DEVLOG_LBA, 8, back) || back[0] != 0x30335041 || back[1] != MAGIC_MORE)
        return;
    unsigned old = back[2], mine = lg_len - 16;
    if (!old || old > DLOG_BYTES - 16 - 1)
        return;
    if (mine > DLOG_BYTES - 16 - 1 - old)
        mine = DLOG_BYTES - 16 - 1 - old;
    for (unsigned i = mine; i-- > 0;)           /* our lines move up, from the last */
        lg.c[16 + old + i] = lg.c[16 + i];
    for (unsigned at = 0; at < 16 + old; at += sizeof back) {
        if (at && emmc_read(DEVLOG_LBA + at / 512, 8, back)) {
            for (unsigned i = at < 16 ? 16 : at; i < 16 + old; i++)
                lg.c[i] = '?';                  /* (unreadable: its place kept) */
            break;
        }
        for (unsigned i = at < 16 ? 16 : at; i < at + sizeof back && i < 16 + old; i++)
            lg.c[i] = ((const char *)back)[i - at];
    }
    lg_len = 16 + old + mine;
}
