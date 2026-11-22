/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* FreeRTOS on core A (ADR 0003): pre-emptive, a 1 ms tick from the SysTick the board layer
 * already runs, static allocation only (no heap, no software timers). */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

extern uint32_t cpu_hz;                         /* kern/board_ap30.c: 24 or 200 MHz */
#define configCPU_CLOCK_HZ                      cpu_hz
#define configTICK_RATE_HZ                      1000
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1
#define configMAX_PRIORITIES                    5
#define configMINIMAL_STACK_SIZE                128     /* words: the idle task */
#define configMAX_TASK_NAME_LEN                 8
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_TIMERS                        0
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_TRACE_FACILITY                0
#define configSUPPORT_STATIC_ALLOCATION         1
#define configSUPPORT_DYNAMIC_ALLOCATION        0
#define configKERNEL_PROVIDED_STATIC_MEMORY     1       /* the idle task's block and stack */
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configCHECK_HANDLER_INSTALLATION        1

/* Interrupts: the kernel's own (SysTick, PendSV) at the lowest priority; an interrupt that
 * calls the kernel must be at 0x80 or lower (a higher number). The only interrupt in use, the
 * USB one, stays at 0 and calls nothing of the kernel. */
#define configKERNEL_INTERRUPT_PRIORITY         0xff
#define configMAX_SYSCALL_INTERRUPT_PRIORITY    0x80

void rtos_assert(const char *fn, int line);
#define configASSERT(x) do { if (!(x)) rtos_assert(__func__, __LINE__); } while (0)

#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskDelayUntil                 1
#define INCLUDE_vTaskSuspend                    1       /* (waits without a time limit) */
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_vTaskPrioritySet                0

/* The port's handlers under the names of kern/start.c's vector table */
#define vPortSVCHandler                         SVC_Handler
#define xPortPendSVHandler                      PendSV_Handler

#endif
