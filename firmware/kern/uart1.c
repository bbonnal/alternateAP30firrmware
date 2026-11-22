/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* UART1 (0x400B0000, a 16550-style DesignWare UART). The set-up values are facts from the stock
 * firmware V1.7.8 (UartDevInit 0x030570E2: divisor 1,500,000 / baud from a 24 MHz clock; pad
 * group through GRF +0xBC; docs/research/ap30-bluetooth.md) and from the register order
 * documented for the same SoC (docs/research/rechord.md 1.3: gates 0x1D and 0x89, reset 8,
 * CLKSEL at CRU +0x38). */
#include "uart1.h"
#include "board_ap30.h"
#include "regs.h"

#define U(off)      REG(UART1_BASE + (off))
#define RBR_THR     0x00
#define DLL         0x00
#define DLH_IER     0x04
#define IIR_FCR     0x08
#define LCR         0x0c
#define MCR         0x10
#define LSR         0x14
#define USR         0x7c
#define SRR         0x88

#define PIN_UART1_A 2, 16
#define PIN_UART1_B 2, 17

static uint32_t errors;

void uart1_open(void)
{
    clk_gate(0x1d, 1);                          /* clk_uart1 */
    clk_gate(0x89, 1);                          /* pclk_uart1 */
    soft_reset(0x08, 1);
    udelay(10);
    soft_reset(0x08, 0);
    REG(CRU_BASE + 0x38) = 0x00c00040;          /* its clock from the 24 MHz crystal */
    REG(CRU_BASE + 0x38) = 0x003f0000;          /* divided by 1 */

    REG(GRF_BASE + 0xbc) = 0x02000000;          /* UART1 on pad group A (stock 0x03057132) */
    iomux(PIN_UART1_A, 1);
    iomux(PIN_UART1_B, 1);

    U(SRR) = 7;                                 /* UART and both FIFOs reset */
    udelay(100);
    U(DLH_IER) = 0;                             /* no interrupt: polled */
    U(LCR) = 0x83;                              /* divisor latch open, 8N1 */
    U(DLL) = 13;                                /* 24 MHz / 16 / 13 = 115,385 baud */
    U(DLH_IER) = 0;
    U(LCR) = 0x03;
    U(IIR_FCR) = 0x07;                          /* FIFOs on and cleared */
    U(MCR) = 0;
    errors = 0;
}

void uart1_close(void)
{
    iomux(PIN_UART1_A, 0);
    iomux(PIN_UART1_B, 0);
    gpio_set(PIN_UART1_A, 0);
    gpio_set(PIN_UART1_B, 0);
    gpio_dir(PIN_UART1_A, 1);
    gpio_dir(PIN_UART1_B, 1);
}

#define RING 512u
static volatile uint8_t ring[RING];
static volatile uint32_t ring_wr, ring_rd;
static volatile int ring_on;

void uart1_ring(int on)
{
    ring_on = 0;
    ring_wr = ring_rd = 0;
    ring_on = on;
}

void uart1_tick(void)
{
    if (!ring_on)
        return;
    for (;;) {
        uint32_t lsr = U(LSR);
        if (lsr & 0x0e)
            errors++;
        if (!(lsr & 1))
            return;
        uint8_t b = (uint8_t)U(RBR_THR);
        uint32_t next = (ring_wr + 1) % RING;
        if (next == ring_rd)
            errors++;                           /* nobody reads: the byte is lost */
        else {
            ring[ring_wr] = b;
            ring_wr = next;
        }
    }
}

uint32_t uart1_fifo_depth(void)
{
    return (U(0xf4) >> 16 & 0xff) * 16;         /* component parameters: FIFO_MODE */
}

int uart1_getc(void)
{
    if (ring_on) {
        if (ring_rd == ring_wr)
            return -1;
        int b = ring[ring_rd];
        ring_rd = (ring_rd + 1) % RING;
        return b;
    }
    uint32_t lsr = U(LSR);
    if (lsr & 0x0e)                             /* overrun, parity, framing */
        errors++;
    if (!(lsr & 1))
        return -1;
    return (int)(U(RBR_THR) & 0xff);
}

void uart1_write(const uint8_t *p, uint32_t n)
{
    while (n--) {
        uint32_t t0 = ticks();
        while (!(U(USR) & 2) && ticks() - t0 < 20000)   /* room in the TX FIFO */
            ;
        U(RBR_THR) = *p++;
    }
}

uint32_t uart1_errors(void)
{
    return errors;
}
