/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Internal eMMC through the loader's set-up, and the development log.
 *
 * Sector numbers here are loader LBAs: LBA 0 is the first sector of firmware slot 1, physical
 * sector 0x2000. The boot area below it cannot be named.
 *
 * The 480 MiB eMMC may be addressed in bytes or in sectors (cards of 2 GB or less use bytes;
 * echo-mini-newfw, made for an 8 GB part, assumes sectors). emmc_probe() finds out by reading:
 * the right mode shows "RKnanoFW" at the end of the header of both firmware slots.
 *
 * Two things can be written, each through its own fenced entry point, and only after
 * emmc_probe() succeeded with the very function that computes the write address: the
 * development log (the last 256 sectors of slot 1, unused by any image) and the user volume.
 * The boot area, the firmware slots and the stock SAVE block cannot be written from here. */
#ifndef EMMC_H
#define EMMC_H

#include <stdint.h>

#define EMMC_PHYS_LBA0   0x2000u
#define SLOT_SECTORS     0xf000u
#define DEVLOG_LBA       0xef00u        /* loader LBA, inside slot 1 */
#define DEVLOG_SECTORS   48u            /* 24 KiB of text */

extern int emmc_mode;                   /* 0 unknown, 1 sector addressing, 2 byte addressing */
extern uint32_t emmc_probe_bits;
int emmc_probe(void);                   /* 0 = addressing proven */
int emmc_read(uint32_t lba, uint32_t count, void *buf);
/* Read only, by physical sector: the boot area (below loader LBA 0) can be looked at */
int emmc_read_phys(uint32_t sector, uint32_t count, void *buf);
int emmc_ext_csd(uint8_t *ext512);      /* the card's EXT_CSD register (CMD8) */
int emmc_write_devlog(uint32_t index, uint32_t count, const void *buf);

/* The internal user volume (FAT32, "HIFI MP3 USB MP3" over USB under the stock firmware):
 * loader LBA 0x82040 to the end of the eMMC. Sector numbers are relative to its start; a
 * write outside it is refused. */
#define USERVOL_LBA      0x82040u
#define USERVOL_SECTORS  (0xee000u - USERVOL_LBA)
int emmc_user_read(uint32_t sector, uint32_t count, void *buf);
int emmc_user_write(uint32_t sector, uint32_t count, const void *buf);

/* The development log: text lines kept in RAM, written to the eMMC at the end of a run */
void dlog(const char *fmt, ...);
void dlogv(const char *fmt, __builtin_va_list ap);
int dlog_chain(void);                   /* the same, for the application started next to take up */
void dlog_resume(void);                 /* takes it up */
int dlog_flush(void);                   /* 0 = written and read back */
const char *dlog_text(unsigned *len);

#endif
