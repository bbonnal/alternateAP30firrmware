/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* FreeRTOS on core A, first step (ADR 0003): the kernel alone, measured against TIMER1 (24 MHz
 * from the crystal, independent of the SysTick the kernel's tick comes from).
 *   1 the tick: a 2 s delay, in crystal time
 *   2 pre-emption: a task of high priority woken every millisecond while one of low priority
 *     never stops; how late it wakes at worst
 *   3 queues: two tasks passing a word back and forth for a second
 *   4 a mutex lends its holder the priority of the task waiting for it
 *   5 two tasks of the same priority share the processor
 *   6 the stacks' lowest free space
 * The screen, the log and the eMMC are used from a task as the other applications use them. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "rtos.h"
#include "queue.h"
#include "semphr.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

#ifndef RTOSTEST_SLACK_US
#define RTOSTEST_SLACK_US 100   /* how far from its millisecond a wake may be (QEMU's time is rougher) */
#endif

/* Priorities: the task that runs the tests must be above the two that pass the word around
 * (one of those is always ready: below them it would never run again, as the first try on
 * the device showed), and those above the two that never stop. */
enum { P_SPIN = 1, P_PASS = 2, P_MAIN = 3, P_HIGH = 4 };

#define STACK 256               /* words */
static StackType_t st_main[2 * STACK], st_guard[2 * STACK], st_hi[STACK], st_ping[STACK], st_pong[STACK], st_spin[2][STACK];
static StaticTask_t tcb_main, tcb_guard, tcb_hi, tcb_ping, tcb_pong, tcb_spin[2];
static TaskHandle_t t_main, t_hi, t_ping, t_pong, t_spin[2];

static volatile uint32_t spin_count[2];
static volatile int pingpong_on;
static uint32_t late_max, late_sum, early_max, span24, wakes, trips;
static StaticQueue_t qb[2];
static uint8_t qs[2][sizeof(uint32_t)];
static QueueHandle_t q[2];
static StaticSemaphore_t mb;
static SemaphoreHandle_t mtx;
static volatile int hi_has_mutex;
static int pass, fail;

static void check(int row, int ok, const char *what)
{
    dev_line(row, ok ? DEV_GREEN : DEV_RED, "%s: %s", what, ok ? "ok" : "FAILED");
    if (ok)
        pass++;
    else
        fail++;
}

static void spin_task(void *arg)
{
    volatile uint32_t *c = arg;
    for (;;)
        (*c)++;
}

/* Woken every millisecond, 2,000 times: how far from its time, by the crystal's timer. Then
 * it waits for the mutex of test 4. */
static void hi_task(void *arg)
{
    (void)arg;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    TickType_t last = xTaskGetTickCount();
    xTaskDelayUntil(&last, 1);          /* from a tick's own moment: the time taken here is */
    uint32_t t0 = timer24();            /* anywhere in a millisecond otherwise */
    for (uint32_t n = 1; n <= 2000; n++) {
        xTaskDelayUntil(&last, 1);
        int32_t off = (int32_t)(timer24() - t0 - n * 24000u);   /* 24,000 counts a millisecond */
        if (off > 0) {
            late_sum += (uint32_t)off;
            if ((uint32_t)off > late_max)
                late_max = (uint32_t)off;
        } else if ((uint32_t)-off > early_max)
            early_max = (uint32_t)-off;
        wakes++;
    }
    span24 = timer24() - t0;
    xTaskNotifyGive(t_main);

    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    xSemaphoreTake(mtx, portMAX_DELAY);
    hi_has_mutex = 1;
    xSemaphoreGive(mtx);
    xTaskNotifyGive(t_main);
    vTaskSuspend(0);
}

static void ping_task(void *arg)
{
    (void)arg;
    uint32_t v = 0, back;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    while (pingpong_on) {
        xQueueSend(q[0], &v, portMAX_DELAY);
        xQueueReceive(q[1], &back, portMAX_DELAY);
        if (back != v + 1)
            fail++;
        v = back;
        trips++;
    }
    xTaskNotifyGive(t_main);
    vTaskSuspend(0);
}

static void pong_task(void *arg)
{
    (void)arg;
    uint32_t v;
    for (;;) {
        xQueueReceive(q[0], &v, portMAX_DELAY);
        v++;
        xQueueSend(q[1], &v, portMAX_DELAY);
    }
}

/* The test task's waits: the watchdog (armed in a test build) is kicked every 250 ms, and a
 * wait for another task that lasts 10 s ends the run with what is known, instead of hanging. */
static void nap(uint32_t ms)
{
    TickType_t last = xTaskGetTickCount();
    for (; ms >= 250; ms -= 250) {
        xTaskDelayUntil(&last, 250);
        wdt_kick();
    }
    if (ms)
        xTaskDelayUntil(&last, ms);
    wdt_kick();
}

static void wait_for(const char *what)
{
    for (int i = 0; i < 40; i++) {
        if (ulTaskNotifyTake(pdTRUE, 250)) {
            wdt_kick();
            return;
        }
        wdt_kick();
    }
    dlog("rtos: NO ANSWER from the %s task in 10 s: the run ends here (%d checks passed, %d failed before)", what,
         pass, fail);
    dev_line(7, DEV_RED, "no answer: %s", what);
    dev_end();
}

/* Above everything: a run that has not ended after 20 s (a task starved, a wait that never
 * ends) is ended here, with its log. The watchdog is kicked from the test task only. */
static void guard_task(void *arg)
{
    (void)arg;
    vTaskDelay(20000);
    dlog("rtos: NOT FINISHED after 20 s: ended by the guard (%d checks passed, %d failed so far)", pass, fail);
    dev_line(7, DEV_RED, "not finished in 20 s");
    dev_end();
}

static void main_task(void *arg)
{
    (void)arg;
    dlog("rtos: scheduler running, kernel %s, priority bits in use: %08x read back from a priority register",
         tskKERNEL_VERSION_NUMBER, *(volatile uint32_t *)0xe000ed20u);

    /* 1: the tick */
    uint32_t m0 = millis(), c0 = timer24();
    nap(2000);
    uint32_t d24 = timer24() - c0, dm = millis() - m0;
    dlog("rtos: 1 tick: 2000 ticks took %u us by the crystal, %u ms by millis()", d24 / 24, dm);
    check(1, d24 > 24u * 1998000 && d24 < 24u * 2002000 && dm >= 1999 && dm <= 2001, "tick");

    /* 2: pre-emption under load (both spinners running below) */
    uint32_t s0 = spin_count[0];
    xTaskNotifyGive(t_hi);
    wait_for("high");
    uint32_t spun = spin_count[0] - s0;
    dlog("rtos: 2 pre-emption: %u wakes a millisecond apart in %u us; late at worst %u us, on average %u ns; "
         "early at worst %u us; the low task counted %u meanwhile", wakes, span24 / 24, late_max / 24,
         wakes ? late_sum / wakes * 1000 / 24 : 0, early_max / 24, spun);
    check(2, wakes == 2000 && late_max < 24 * RTOSTEST_SLACK_US && early_max < 24 * RTOSTEST_SLACK_US && spun > 1000000, "pre-emption");

    /* 3: queues */
    pingpong_on = 1;
    xTaskNotifyGive(t_ping);
    nap(1000);
    pingpong_on = 0;
    wait_for("ping");
    dlog("rtos: 3 queues: %u round trips in a second (%u ns each: two sends, two receives, two task changes)", trips,
         trips ? 1000000000u / trips : 0);
    check(3, trips > 10000, "queues");

    /* 4: the mutex lends priority */
    xSemaphoreTake(mtx, portMAX_DELAY);
    UBaseType_t before = uxTaskPriorityGet(0);
    xTaskNotifyGive(t_hi);                      /* it runs at once and waits for the mutex */
    UBaseType_t lent = uxTaskPriorityGet(0);
    int early = hi_has_mutex;
    xSemaphoreGive(mtx);
    wait_for("high");
    dlog("rtos: 4 mutex: priority %u, %u while the high task waits, %u after; the high task had it early: %d, "
         "after: %d", (unsigned)before, (unsigned)lent, (unsigned)uxTaskPriorityGet(0), early, hi_has_mutex);
    check(4, before == P_MAIN && lent == P_HIGH && uxTaskPriorityGet(0) == P_MAIN && !early && hi_has_mutex, "mutex");

    /* 5: equal priorities share */
    uint32_t a0 = spin_count[0], b0 = spin_count[1];
    nap(500);
    uint32_t a = spin_count[0] - a0, b = spin_count[1] - b0;
    dlog("rtos: 5 sharing: two tasks of one priority counted %u and %u in 500 ms", a, b);
    check(5, a > 100000 && b > 100000 && a < b + b / 4 && b < a + a / 4, "sharing");

    /* 6: stacks (words never used) */
    dlog("rtos: 6 stacks, free words at the lowest: main %u of %u, high %u, ping %u, pong %u, spinners %u %u of %u",
         (unsigned)uxTaskGetStackHighWaterMark(t_main), 2 * STACK, (unsigned)uxTaskGetStackHighWaterMark(t_hi),
         (unsigned)uxTaskGetStackHighWaterMark(t_ping), (unsigned)uxTaskGetStackHighWaterMark(t_pong),
         (unsigned)uxTaskGetStackHighWaterMark(t_spin[0]), (unsigned)uxTaskGetStackHighWaterMark(t_spin[1]), STACK);
    dlog("rtos: %d checks passed, %d failed; %u ticks, millis() %u", pass, fail, (unsigned)xTaskGetTickCount(), millis());
    dev_line(7, fail ? DEV_RED : DEV_GREEN, "%d passed, %d failed", pass, fail);
    nap(1000);
    dev_end();
}

int main(void)
{
    dev_start("AP30 FreeRTOS " BUILD_ID, 1);
    q[0] = xQueueCreateStatic(1, sizeof(uint32_t), qs[0], &qb[0]);
    q[1] = xQueueCreateStatic(1, sizeof(uint32_t), qs[1], &qb[1]);
    mtx = xSemaphoreCreateMutexStatic(&mb);
    t_main = xTaskCreateStatic(main_task, "main", 2 * STACK, 0, P_MAIN, st_main, &tcb_main);
    xTaskCreateStatic(guard_task, "guard", 2 * STACK, 0, P_HIGH, st_guard, &tcb_guard);
    t_hi = xTaskCreateStatic(hi_task, "high", STACK, 0, P_HIGH, st_hi, &tcb_hi);
    t_ping = xTaskCreateStatic(ping_task, "ping", STACK, 0, P_PASS, st_ping, &tcb_ping);
    t_pong = xTaskCreateStatic(pong_task, "pong", STACK, 0, P_PASS, st_pong, &tcb_pong);
    for (int i = 0; i < 2; i++)
        t_spin[i] = xTaskCreateStatic(spin_task, "spin", STACK, (void *)&spin_count[i], P_SPIN, st_spin[i], &tcb_spin[i]);
    dlog("rtos: seven tasks made, starting the scheduler");
    rtos_start();
}
