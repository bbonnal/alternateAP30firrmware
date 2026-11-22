/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/start.c */
/* Vector table and reset. The loader copies entries 0 to 2, then takes VTOR, SP and PC from
 * the vector table at the start of entry 0's data (0x03004000), with r0 = table, r1 = SP,
 * r2 = reset. The data are copied again and the BSS cleared here, so that nothing depends on
 * what the loader did. */
#include <stdint.h>
#include "board_ap30.h"
#include "regs.h"

extern uint32_t _sidata[], _sdata[], _edata[], _sbss[], _ebss[], _estack[];
extern int main(void);
void Reset_Handler(void);
void Default_Handler(void);
void HardFault_Handler(void);
/* The kernel's two (third_party/freertos, when an application links it): nothing otherwise */
void SVC_Handler(void) __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler(void) __attribute__((weak, alias("Default_Handler")));

uint32_t boot_regs[4];          /* r0-r3 at entry, from the loader */
uint32_t boot_tag;              /* PMU_SYS_REG3 at entry */

__attribute__((section(".vectors"), used))
void (*const vectors[64])(void) = {
    (void (*)(void))_estack,
    Reset_Handler,
    Default_Handler,            /* NMI */
    HardFault_Handler,
    HardFault_Handler,          /* MemManage */
    HardFault_Handler,          /* BusFault */
    HardFault_Handler,          /* UsageFault */
    0, 0, 0, 0,
    SVC_Handler,
    Default_Handler,            /* DebugMon */
    0,
    PendSV_Handler,
    SysTick_Handler,
    [16 ... 63] = Default_Handler,
};

__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm volatile (
        "cpsid i\n"
        "ldr   sp, =_estack\n"
        "mov   r4, r0\n"
        "mov   r5, r1\n"
        "mov   r6, r2\n"
        "mov   r7, r3\n"
        "ldr   r0, =_sidata\n"
        "ldr   r1, =_sdata\n"
        "ldr   r2, =_edata\n"
        "1: cmp r1, r2\n"
        "bhs   2f\n"
        "ldr   r3, [r0], #4\n"
        "str   r3, [r1], #4\n"
        "b     1b\n"
        "2: ldr r1, =_sbss\n"
        "ldr   r2, =_ebss\n"
        "movs  r3, #0\n"
        "3: cmp r1, r2\n"
        "bhs   4f\n"
        "str   r3, [r1], #4\n"
        "b     3b\n"
        "4: ldr r0, =boot_regs\n"
        "stmia r0, {r4-r7}\n"
        "b     reset_c\n");
}

static __attribute__((noreturn, used)) void reset_c(void)
{
    REG(SCB_VTOR) = (uint32_t)vectors;
    boot_tag = REG(PMU_SYS_REG3);
    REG(SYST_CSR) = 0;
    for (int i = 0; i < 8; i++) {               /* whatever the loader left enabled or pending */
        REG(NVIC_ICER + 4 * i) = 0xffffffff;
        REG(NVIC_ICPR + 4 * i) = 0xffffffff;
    }
    __asm volatile ("cpsie i");
    main();
    for (;;)
        ;
}

/* An unexpected interrupt is disabled and ignored; other exceptions are reported */
void Default_Handler(void)
{
    uint32_t ipsr;
    __asm volatile ("mrs %0, ipsr" : "=r"(ipsr));
    if (ipsr >= 16) {
        uint32_t irq = ipsr - 16;
        REG(NVIC_ICER + 4 * (irq >> 5)) = 1u << (irq & 31);
        return;
    }
    fault_report(0, ipsr);
}

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile (
        "tst   lr, #4\n"
        "ite   eq\n"
        "mrseq r0, msp\n"
        "mrsne r0, psp\n"
        "mrs   r1, ipsr\n"
        "b     fault_report\n");
}
