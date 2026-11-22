/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The few board functions the kernel test uses, for QEMU's mps2-an385 (a Cortex-M3 at 25 MHz):
 * the SysTick as kern/board_ap30.c runs it, the log to the PC's terminal by semihosting. The
 * start-up file, the kernel, its port and rtos/rtos.c are the device's own. */
#include <stdarg.h>
#include <stdio.h>
#include "qemu_pre.h"
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"

uint32_t qemu_no_reg, cpu_hz = 25000000;
static volatile uint32_t ms_count;
void (*tick_hook)(void);
void fault_report(const uint32_t *f, uint32_t exc);

static int semihost(int op, const void *arg)
{
    register int r0 __asm("r0") = op;
    register const void *r1 __asm("r1") = arg;
    __asm volatile ("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}

static void leave(int code)
{
    semihost(0x18, code ? (const void *)0x20023 : (const void *)0x20026);   /* SYS_EXIT */
    for (;;)
        ;
}

/* The boot table QEMU reads at address 0; start.c then moves VTOR to its own, as on the device */
extern uint32_t _estack[];
void Reset_Handler(void);
__attribute__((section(".boot"), used)) static void *const boot[2] = { _estack, Reset_Handler };

void SysTick_Handler(void)
{
    ms_count++;
    if (tick_hook)
        tick_hook();
}

void timer_init(void)
{
    REG(SYST_CSR) = 0;
    REG(SYST_RVR) = cpu_hz / 1000 - 1;
    REG(SYST_CVR) = 0;
    REG(SYST_CSR) = 7;
}

uint32_t millis(void)
{
    return ms_count;
}

/* (no second timer here: the "crystal" is the same SysTick, 24,000 counts a millisecond) */
uint32_t timer24(void)
{
    uint32_t ms, v;
    do {
        ms = ms_count;
        v = REG(SYST_CVR);
    } while (ms != ms_count);
    return ms * 24000 + (uint32_t)((uint64_t)(REG(SYST_RVR) - v) * 24000 / (REG(SYST_RVR) + 1));
}

void wdt_kick(void) {}

void dlog(const char *fmt, ...)
{
    static char s[400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s, sizeof s - 2, fmt, ap);
    va_end(ap);
    s[n] = '\n';
    s[n + 1] = 0;
    semihost(4, s);                             /* SYS_WRITE0 */
}

void dev_start(const char *title, int fast)
{
    (void)fast;
    timer_init();
    dlog("%s (QEMU)", title);
}

void dev_line(int row, uint16_t fg, const char *fmt, ...)
{
    (void)row;
    (void)fg;
    (void)fmt;
}

void dev_end(void)
{
    dlog("end");
    leave(0);
}

void fault_report(const uint32_t *f, uint32_t exc)
{
    dlog("FAULT exc %u cfsr %08x", (unsigned)exc, (unsigned)REG(0xe000ed28u));
    if (f)
        dlog("  pc %08x lr %08x", (unsigned)f[6], (unsigned)f[5]);
    leave(1);
}
