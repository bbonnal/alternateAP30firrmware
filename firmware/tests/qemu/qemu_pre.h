/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Put before kern/start.c when it is built for QEMU's Cortex-M3 board (run.sh): the core's own
 * registers as in kern/regs.h, and the one RKNanoD register start.c reads moved to RAM. */
#ifndef QEMU_PRE_H
#define QEMU_PRE_H
#include <stdint.h>
#define REGS_H
#define REG(a) (*(volatile uint32_t *)(a))
#define SCB_VTOR   0xe000ed08u
#define SYST_CSR   0xe000e010u
#define SYST_RVR   0xe000e014u
#define SYST_CVR   0xe000e018u
#define NVIC_ISER  0xe000e100u
#define NVIC_ICER  0xe000e180u
#define NVIC_ICPR  0xe000e280u
extern uint32_t qemu_no_reg;
#define PMU_SYS_REG3 ((uint32_t)&qemu_no_reg)
#endif
