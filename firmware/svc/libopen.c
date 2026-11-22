/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The library opened for the screens: the index file found, read through the FAT reader, the
 * views set up for the card that is in. */
#include "fat.h"
#include "library.h"
#include "libopen.h"
#include "libview.h"
#include "svcport.h"

static struct fat_file idx;
static struct fat_cursor cur;

static int rd(void *ctx, uint32_t off, void *buf, uint32_t n)
{
    (void)ctx;
    return fat_pread(&idx, &cur, off, buf, n) == (int)n ? 0 : -1;
}

int svc_library_open(void)
{
    static const struct lib_io io = { rd, 0 };

    lbv_reset();
    lib_close();
    cur.index = cur.cluster = 0;
    if (!vol.mounted || lib_file(&idx))
        return -1;
    if (lib_open(&io))
        return -2;
    int card_in = svc_sd_ready() && sdvol.mounted && lbv_card_serial() == sdvol.serial;
    if (lbv_setup(card_in))
        return -3;
    /* For the screens: twelve sectors of the index kept instead of four (a row of a list reads
     * four tables; a jump by initial halves its way through all of them) */
    static uint8_t more[12 * 520] __attribute__((aligned(4)));
    lib_cache(more, sizeof more);
    return 0;
}
