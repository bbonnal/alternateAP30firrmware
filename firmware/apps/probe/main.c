/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Hardware questions answered one by one, each written to the development log.
 *  1. Does the watchdog reset the chip, and can code run from PMU-SRAM (0x0309C000)?
 *     The jump is made with the watchdog armed and a marker set: if it never returns, the
 *     watchdog resets the chip and the next start finds the marker and says so.
 *  2. The eMMC as the loader left it: EXT_CSD (bus width, timing), and the boot area's IDB.
 */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "regs.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef PROBE_WDT_ONLY
#define PROBE_WDT_ONLY 0        /* 1: arm the watchdog and stop kicking it (does it reset?) */
#endif

#define MARK       (*(volatile uint32_t *)0x0309ffe4u)
#define MARK_EXEC  0x43455845u  /* "EXEC": the jump into PMU-SRAM is under way */
#define MARK_WDT   0x54445721u  /* "!WDT": waiting for the watchdog to bite */
#define PMU_CODE   0x0309c000u

static void wdt_arm(void)
{
    REG(WDT_TORR) = 11;                         /* 2^27 PCLK cycles: 2.7 s at 50 MHz */
    REG(WDT_CRR) = WDT_KICK;
    REG(WDT_CR) = 2u << 2 | 1u;                 /* reset pulse 8 PCLK, reset at once, enabled */
}

int main(void)
{
    uint32_t mark = MARK;
    MARK = 0;
    dev_start("AP30 probe " BUILD_ID, 1);
    dlog("wdt at entry: cr %08x torr %08x ccvr %08x stat %08x", REG(WDT_CR), REG(WDT_TORR),
         REG(WDT_BASE + 0x08), REG(WDT_BASE + 0x10));

    if (mark == MARK_WDT) {
        dlog("RESULT wdt: the watchdog reset the chip (marker found at start)");
    } else if (mark == MARK_EXEC) {
        dlog("RESULT exec: the jump into PMU-SRAM never came back; the watchdog reset the chip");
    } else if (PROBE_WDT_ONLY) {
        dlog("wdt: armed, not kicked; a reset is expected in about 2.7 s");
        dlog_flush();
        MARK = MARK_WDT;
        wdt_arm();
        uint32_t t0 = millis();
        while (millis() - t0 < 8000)
            ;
        MARK = 0;
        dlog("RESULT wdt: NO reset after 8 s: cr %08x ccvr %08x", REG(WDT_CR), REG(WDT_BASE + 0x08));
    } else {
        /* movs r0, #42 ; bx lr */
        volatile uint16_t *code = (volatile uint16_t *)PMU_CODE;
        code[0] = 0x202a;
        code[1] = 0x4770;
        dlog("exec: code written to %08x, read back %04x %04x", PMU_CODE, code[0], code[1]);
        dlog_flush();
        MARK = MARK_EXEC;
        wdt_arm();
        int v = ((int (*)(void))(PMU_CODE | 1))();
        MARK = 0;
        dlog("RESULT exec: PMU-SRAM code returned %d (42 expected)", v);
    }

    static uint8_t ext[512];
    int r = emmc_ext_csd(ext);
    dlog("ext_csd: r=%d rev %u bus_width %u hs_timing %u card_type %02x sec_count %u part_config %02x",
         r, ext[192], ext[183], ext[185], ext[196],
         (unsigned)(ext[212] | ext[213] << 8 | ext[214] << 16 | (uint32_t)ext[215] << 24), ext[179]);
    static uint32_t s[256];
    for (int i = 0; i < 5; i++) {
        r = emmc_read_phys(64 + 1024u * (unsigned)i, 2, s);
        const uint8_t *b = (const uint8_t *)s;
        dlog("idb copy %d (sector %u): r=%d word0 %08x  +0x200: %02x %02x %02x %02x  tag %c%c%c%c", i,
             64 + 1024u * (unsigned)i, r, s[0], b[512], b[513], b[514], b[515],
             b[512 + 10], b[512 + 11], b[512 + 12], b[512 + 13]);
    }

    /* The watchdog cannot be switched off once armed and survives a soft reset: its longest
     * period for the loader, as echo-mini-newfw does. */
    if (REG(WDT_CR) & 1) {
        REG(WDT_TORR) = 15;
        REG(WDT_CRR) = WDT_KICK;
        dlog("wdt: left armed at its longest period, cr %08x", REG(WDT_CR));
    }
    dev_end();
}
