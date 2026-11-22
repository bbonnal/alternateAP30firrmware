/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* FreeRTOS on the device: what joins the kernel to the board layer (ADR 0003). */
#ifndef RTOS_H
#define RTOS_H

#include "FreeRTOS.h"
#include "task.h"

/* Starts the scheduler with the tasks created so far; does not return */
void rtos_start(void) __attribute__((noreturn));

#endif
