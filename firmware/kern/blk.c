/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* FatFs's disk layer: drive 0 = internal user volume (eMMC), drive 1 = microSD card */
#include "ff.h"
#include "diskio.h"
#include "emmc.h"
#include "sd.h"

DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv == 0)
        return emmc_mode ? 0 : STA_NOINIT;
    if (pdrv == 1)
        return !sd_present() ? STA_NODISK | STA_NOINIT : sd.ready ? 0 : STA_NOINIT;
    return STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv == 0 && !emmc_mode)
        emmc_probe();
    if (pdrv == 1) {
        if (!sd_present()) {
            sd.ready = 0;
            return STA_NODISK | STA_NOINIT;
        }
        if (!sd.ready)
            sd_init();
    }
    return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv == 0)
        return emmc_user_read((uint32_t)sector, count, buff) ? RES_ERROR : RES_OK;
    if (pdrv == 1)
        return sd_read((uint32_t)sector, count, buff) ? RES_ERROR : RES_OK;
    return RES_PARERR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv == 0)
        return emmc_user_write((uint32_t)sector, count, buff) ? RES_ERROR : RES_OK;
    if (pdrv == 1)
        return sd_write((uint32_t)sector, count, buff) ? RES_ERROR : RES_OK;
    return RES_PARERR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv > 1)
        return RES_PARERR;
    switch (cmd) {
    case CTRL_SYNC:                             /* writes are synchronous */
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = pdrv ? sd.sectors : USERVOL_SECTORS;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    }
    return RES_PARERR;
}
