/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "emmc.h"
#include "mshc.h"
#include "board_ap30.h"

int emmc_mode;
uint32_t emmc_probe_bits;       /* what emmc_probe() saw: 6 bits per mode, for the log */

static int magic_at(const uint32_t *sec)
{
    const uint8_t *b = (const uint8_t *)sec;
    static const char m[] = "RKnanoFW";
    for (int i = 0; i < 8; i++)
        if (b[0x1f8 + i] != (uint8_t)m[i])
            return 0;
    return 1;
}

/* The one place that turns a loader LBA into a command argument */
static uint32_t arg_of(uint32_t lba, int mode)
{
    uint32_t phys = EMMC_PHYS_LBA0 + lba;
    return mode == 2 ? phys * 512u : phys;
}

static int rd(uint32_t lba, uint32_t count, void *buf, int mode)
{
    return mshc_data(MSHC_EMMC, count > 1 ? 18 : 17, arg_of(lba, mode), count, buf, 0);
}

int emmc_probe(void)
{
    static uint32_t s[128];

    emmc_mode = 0;
    emmc_probe_bits = 0;
    for (int mode = 1; mode <= 2; mode++) {
        int r0 = rd(0, 1, s, mode), m0 = !r0 && magic_at(s);
        int r1 = rd(SLOT_SECTORS, 1, s, mode), m1 = !r1 && magic_at(s);
        int r2 = rd(1, 1, s, mode), m2 = !r2 && magic_at(s);  /* must NOT be a header */
        uint32_t bits = (r0 ? 0 : 1u) | (m0 ? 2u : 0) | (r1 ? 0 : 4u) | (m1 ? 8u : 0) | (r2 ? 0 : 16u) | (m2 ? 32u : 0);
        emmc_probe_bits |= bits << (8 * (mode - 1));
        if ((m0 || m1) && !r2 && !m2) {         /* a header in either slot is enough */
            emmc_mode = mode;
            return 0;
        }
    }
    return -1;
}

int emmc_read(uint32_t lba, uint32_t count, void *buf)
{
    if (!emmc_mode)
        return EMMC_EPROTECT;
    while (count) {
        uint32_t n = count > 32 ? 32 : count;
        int r = rd(lba, n, buf, emmc_mode);
        if (r)
            return r;
        lba += n;
        count -= n;
        buf = (uint8_t *)buf + 512 * n;
    }
    return 0;
}

int emmc_read_phys(uint32_t sector, uint32_t count, void *buf)
{
    if (!emmc_mode || !count || count > 32)
        return EMMC_EPROTECT;
    return mshc_data(MSHC_EMMC, count > 1 ? 18 : 17, emmc_mode == 2 ? sector * 512u : sector, count, buf, 0);
}

int emmc_ext_csd(uint8_t *ext512)
{
    return mshc_data(MSHC_EMMC, 8, 0, 1, (uint32_t *)(uintptr_t)ext512, 0);
}

int emmc_write_devlog(uint32_t index, uint32_t count, const void *buf)
{
    static uint32_t chk[128];

    if (!emmc_mode || !count || index >= DEVLOG_SECTORS || count > DEVLOG_SECTORS - index)
        return EMMC_EPROTECT;
    /* The header of slot 1 once more, through the same address computation, right before */
    if (rd(0, 1, chk, emmc_mode))
        return EMMC_EPROTECT;
    if (!magic_at(chk) && (rd(SLOT_SECTORS, 1, chk, emmc_mode) || !magic_at(chk)))
        return EMMC_EPROTECT;
    uint32_t lba = DEVLOG_LBA + index;
    if (lba < DEVLOG_LBA || lba + count > SLOT_SECTORS)
        return EMMC_EPROTECT;
    return mshc_data(MSHC_EMMC, count > 1 ? 25 : 24, arg_of(lba, emmc_mode), count,
                     (uint32_t *)(uintptr_t)buf, 1);
}

static int wr(uint32_t lba, uint32_t count, const void *buf)
{
    while (count) {
        uint32_t n = count > 32 ? 32 : count;
        int r = mshc_data(MSHC_EMMC, n > 1 ? 25 : 24, arg_of(lba, emmc_mode), n,
                          (uint32_t *)(uintptr_t)buf, 1);
        if (r)
            return r;
        lba += n;
        count -= n;
        buf = (const uint8_t *)buf + 512 * n;
    }
    return 0;
}

int emmc_user_read(uint32_t sector, uint32_t count, void *buf)
{
    if (sector >= USERVOL_SECTORS || count > USERVOL_SECTORS - sector)
        return EMMC_EPROTECT;
    return emmc_read(USERVOL_LBA + sector, count, buf);
}

int emmc_user_write(uint32_t sector, uint32_t count, const void *buf)
{
    if (!emmc_mode || !count || sector >= USERVOL_SECTORS || count > USERVOL_SECTORS - sector)
        return EMMC_EPROTECT;
    return wr(USERVOL_LBA + sector, count, buf);
}

