/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* UART1, the Bluetooth module's port: 115200 8N1 on GPIO2_16/2_17, polled. */
#ifndef UART1_H
#define UART1_H

#include <stdint.h>

void uart1_open(void);          /* clocks, reset, pins to the UART, 115200 8N1, FIFOs on */
void uart1_close(void);         /* pins back to GPIO outputs at 0 (the module is unpowered) */
int uart1_getc(void);           /* a byte received, or -1 */
void uart1_write(const uint8_t *p, uint32_t n);
uint32_t uart1_errors(void);    /* overruns, framing and parity errors seen (line status) */
/* For an application whose main loop can be away for tens of milliseconds (the module sends 11
 * bytes a millisecond and the UART holds few): uart1_tick() from the millisecond tick empties
 * the UART into a ring of 512 bytes, and uart1_getc() reads the ring. A full ring counts as an
 * error. */
void uart1_ring(int on);
void uart1_tick(void);
uint32_t uart1_fifo_depth(void);        /* bytes the UART holds, as its own register says (0: unknown) */

#endif
