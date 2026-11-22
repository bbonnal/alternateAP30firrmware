/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/i2c.h */
/* I2C masters, polled. On the AP30: bus 1 on its pad group C (GPIO2_12, GPIO2_13, function 3)
 * is the DAC's, 8-bit address 0x66 (stock 0x03062246); bus 0 on GPIO2_10/11 (function 1) is
 * where the stock firmware looks for a clock chip at 0xA2. */
#ifndef I2C_H
#define I2C_H

#include <stdint.h>

enum { I2C_ETIMEOUT = -30, I2C_ENAK = -31 };
enum { I2C_BUS_RTC = 0, I2C_BUS_DAC = 1 };

void i2c_open(int bus);         /* clock, reset, pads, about 200 kHz */
void i2c_close(int bus);        /* pads back to inputs */
/* Cirrus-style access: 24-bit register address, 8-bit value; dev = 8-bit write address */
int i2c_reg24_write(int bus, uint8_t dev, uint32_t reg, uint8_t val);
int i2c_reg24_read(int bus, uint8_t dev, uint32_t reg, uint8_t *val);
/* 8-bit register addresses, n registers (<= 30) */
int i2c_reg8_read(int bus, uint8_t dev, uint8_t reg, uint8_t *buf, uint32_t n);
int i2c_reg8_write(int bus, uint8_t dev, uint8_t reg, const uint8_t *buf, uint32_t n);

extern uint32_t i2c_errors;

#endif
