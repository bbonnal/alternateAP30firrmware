/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* What the code ported from echo-mini-newfw (fat.c, tags.c, library.c, libbuild.c, libview.c)
 * expects from the platform. Two implementations: the device (svc/port_dev.c) and the PC
 * (platform/host/port_host.c, over disk image files).
 *
 * In that code a sector number is absolute on its device. Here the internal volume's device
 * is the eMMC by physical sector (the firmware area starts at sector 0x2000); the host uses
 * an image of the volume alone, starting at sector 0. */
#ifndef SVCPORT_H
#define SVCPORT_H

#include <stdint.h>

enum { EMMC_ETIMEOUT_ = -2, SVC_EIO = -4, SVC_EPROTECT = -6 };

struct io_count { uint32_t cmds, sectors, us; };
extern struct io_count emmc_io, sd_io, emmc_wio;

int svc_int_read(uint32_t sector, uint32_t count, void *buf);
int svc_int_write(uint32_t sector, uint32_t count, const void *buf);   /* inside the area declared */
int svc_int_area(uint32_t first, uint32_t count);      /* the sectors that may be written; 0, 0: none */
int svc_sd_read(uint32_t sector, uint32_t count, void *buf);
int svc_sd_ready(void);
uint32_t svc_int_base(void);    /* where to look for the internal volume's boot sector */

#ifndef SVCPORT_NO_ALIASES      /* (the device's port file includes the real drivers) */
#define emmc_read        svc_int_read
#define emmc_write_user  svc_int_write
#define emmc_user_area   svc_int_area
#define sd_read          svc_sd_read
#endif

uint32_t ticks(void);
void wdt_kick(void);
void svc_log(const char *fmt, ...);
#define log_printf svc_log
/* Formats into [p, end); returns the new p (no final 0) */
char *log_format(char *p, char *end, const char *fmt, ...);

/* Core B's memory as work memory (the library's build): powered, core B held */
void hifi_prepare(void);
void hifi_own_drop(void);

/* The screen's DMA transfer finished (the audio output resets the DMA controller they share) */
void lcd_sync(void);
void udelay(uint32_t us);
void mdelay(uint32_t ms);

/* A contiguous file of 'size' bytes created at 'path' of the internal volume with FatFs, its
 * first sector 'first512'; nothing happens when the file is already there. 0, or < 0. */
int svc_create_contig(const char *path, uint32_t size, const uint8_t *first512);

/* echo-mini-newfw places some large static tables in a RAM area of its own */


#endif
