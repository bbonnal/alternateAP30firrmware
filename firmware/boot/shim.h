/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The boot shim (ADR 0002) and what it shares with the images it starts.
 *
 * The stock loader starts a small stub at 0x03050000; the stub moves the shim to the top of
 * PMU-SRAM, where it stays. The shim then loads an application image from the firmware
 * container, anywhere below itself, checks its CRC and jumps.
 *
 *   0x0309C000  shim code and data          (12 KiB)
 *   0x0309F000  shim stack, top 0x0309FF00
 *   0x0309FF00  struct boot_block: survives a reset, not a power-off
 *   0x0309FFE0  marker of a 200 MHz attempt (board_ap30.c)
 *   0x0309FFE8  BOOT_COUNT and its check word: starts in a row without a "healthy" mark
 */
#ifndef SHIM_H
#define SHIM_H

#include <stdint.h>

#define SHIM_BASE       0x0309c000u     /* nothing of an application may load at or above */
#define SHIM_STACK_TOP  0x0309ff00u
#define BOOT_BLOCK      ((struct boot_block *)0x0309ff00u)
#define BOOT_MAGIC      0x33424c42u     /* "BLB3" */
#define BOOT_COUNT      (*(volatile uint32_t *)0x0309ffe8u)
#define BOOT_COUNT_CHK  (*(volatile uint32_t *)0x0309ffecu)    /* count ^ key when valid */
#define BOOT_COUNT_KEY  0xa5c35a3cu

struct boot_block {
    uint32_t magic;             /* BOOT_MAGIC once the shim has run in this power cycle */
    uint32_t starts;            /* BOOT_COUNT as the shim saw it (1 = first try) */
    char request[8];            /* application to start next ("" = "main"); cleared when used */
    char arg[96];               /* its argument (a ROM path, for the emulator) */
    /* written by the shim for the application */
    char app[8];                /* what was started */
    uint32_t slot;              /* 0 or 1: the firmware slot it came from */
    uint32_t status;            /* SHIM_* of the attempts before this one, 4 bits each */
    uint32_t boot_tag;          /* PMU_SYS_REG3 as the loader left it */
    uint32_t load_ms;
};

enum { SHIM_OK, SHIM_NO_HEADER, SHIM_NO_DIR, SHIM_NO_APP, SHIM_BAD_RANGE, SHIM_READ, SHIM_CRC };

/* The directory of applications in the firmware container: one sector, found through the
 * container header at +0x1e0 {offset, length}. Offsets are from the start of the image. */
#define PACK_MAGIC      0x4b504133u     /* "3APK" */
#define PACK_HDR_SLOT   0x1e0

struct pack_entry {
    char name[8];
    uint32_t offset;            /* bytes, a multiple of 512 */
    uint32_t size;              /* bytes loaded and covered by the CRC */
    uint32_t crc;               /* CRC-32 (zlib) */
    uint32_t load;              /* where the bytes go */
    uint32_t vectors;           /* address of its vector table once loaded: SP, reset */
    uint32_t reserved;
};

struct pack_dir {
    uint32_t magic, version, count, reserved;
    struct pack_entry e[15];
};

/* An application says it is alive: the shim stops counting failed starts */
static inline void boot_healthy(void)
{
    BOOT_COUNT = 0;
    BOOT_COUNT_CHK = BOOT_COUNT_KEY;
}

/* Start another application of the container, now: its name goes into the request block and
 * the shim, still in PMU-SRAM, is entered again. The caller has stopped what it had running
 * (DMA, USB, the Bluetooth module); interrupts are masked here. Never returns. */
static inline __attribute__((noreturn)) void boot_chain(const char *app, const char *arg)
{
    struct boot_block *bb = BOOT_BLOCK;
    __asm volatile ("cpsid i");
    int i = 0;
    for (; app && app[i] && i < 7; i++)
        bb->request[i] = app[i];
    bb->request[i] = 0;
    for (i = 0; arg && arg[i] && i < 95; i++)
        bb->arg[i] = arg[i];
    bb->arg[i] = 0;
    BOOT_COUNT = 0;                             /* a wanted restart, not a failed start */
    *(volatile uint32_t *)0x0309ffe0u = 0;      /* nor a failed 200 MHz attempt (board_ap30.c) */
    BOOT_COUNT_CHK = BOOT_COUNT_KEY;
    *(volatile uint32_t *)0xe000e010u = 0;      /* SysTick off */
    const uint32_t *v = (const uint32_t *)SHIM_BASE;
    uint32_t sp = v[0], pc = v[1];
    __asm volatile ("msr msp, %0\n bx %1\n" : : "r"(sp), "r"(pc));
    for (;;)
        ;
}

#endif
