/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The kernel's tick comes from the board layer's SysTick (1 ms, which also counts millis() and
 * ticks()): the port's own timer set-up is replaced by nothing, and its tick function is
 * called from the board's handler once the scheduler runs. A failed check of the kernel or a
 * task past the end of its stack ends as a fault does: in the log, then back to the loader. */
#include "rtos.h"
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"

void xPortSysTickHandler(void);
void vPortSetupTimerInterrupt(void);
void fault_report(const uint32_t *f, uint32_t exc);

static void tick(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
        xPortSysTickHandler();
}

void vPortSetupTimerInterrupt(void)
{
    /* timer_init() did it */
}

/* The SysTick is already running when the kernel starts (the port expects to start it itself,
 * last). Its interrupt and the task switch's go to the lowest priority here, before the kernel
 * hears of a tick: the kernel masks that priority from the first call that made a task until
 * the first task runs. Left at priority 0, a tick in between asked for a task switch with no
 * task there yet: a bus fault once in a few starts (seen under QEMU, tests/qemu). */
void rtos_start(void)
{
    *(volatile uint32_t *)0xe000ed20u |= 0xffff0000u;   /* SHPR3: PendSV and SysTick */
    tick_hook = tick;
    vTaskStartScheduler();
    for (;;)
        ;
}

void rtos_assert(const char *fn, int line)
{
    dlog("rtos: check failed in %s, line %d", fn, line);
    fault_report(0, 1000);
    for (;;)
        ;
}

void vApplicationStackOverflowHook(TaskHandle_t t, char *name)
{
    (void)t;
    dlog("rtos: task '%s' ran past its stack", name);
    fault_report(0, 1001);
    for (;;)
        ;
}
