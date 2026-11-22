/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The AP30's DAC (one Cirrus chip at 0x66 on I2C bus 1) and its output stage (op-amps switched
 * by pins), as svc/dac.h wants them.
 *
 * Heard on the 3.5 mm jack on 2026-11-22 (docs/hardware-log.md); the 4.4 mm jack is not tried.
 *
 * Every register value, pin level, order and delay here is what the stock firmware V1.7.8 does
 * (DAC_Init 0x03051CB2, DAC_SetRate 0x030622E4, DAC_SetVolume 0x0306242E, DAC_PowerDown
 * 0x03051C8A, the pins around them in section 33 at 0x0308DDEC, 0x0308E1B4 and 0x0308E7D2;
 * docs/research/ap30-updater-dac.md, part B), with two deliberate differences:
 *  - the volume registers stay at mute (0xff) through the set-up, where stock writes 0 dB and
 *    sets the volume afterwards;
 *  - the un-mute pins move 400 ms after the I2S started, in one blocking step, where stock does
 *    it from a periodic service about 500 ms after the start.
 * What the pins are is not known for sure: GPIO1_4 (raised for the whole session), GPIO2_2
 * (DAC supply or reset), GPIO2_1 (mute, 1 = muted), GPIO2_14 (1 when idle, 0 while playing),
 * GPIO0_12 (always 0). Measured 2026-11-20: the DAC does not answer on the bus with GPIO2_2
 * alone. */
#include "dac.h"
#include "board_ap30.h"
#include "i2c.h"
#include "svcport.h"

#define DAC 0x66

uint8_t dac_ap30_filter = 0x02; /* 0x090000: 02 fast minimum phase, 42 fast linear, 82 slow minimum,
                                 * c2 slow linear, 22 non-oversampling */
uint8_t dac_ap30_gain = 0x10;   /* 0x080000: 10 low, 31 high */
uint8_t dac_ap30_id[3];         /* 0x010000..2 as read at the set-up: 43 19 80 = CS43198 */

static int running;

static void w(uint32_t reg, uint8_t val)
{
    if (i2c_reg24_write(I2C_BUS_DAC, DAC, reg, val))
        dac_errors++;
}

static uint8_t r(uint32_t reg)
{
    uint8_t v = 0;
    if (i2c_reg24_read(I2C_BUS_DAC, DAC, reg, &v))
        dac_errors++;
    return v;
}

static void pin(int bank, int p, int val)
{
    iomux(bank, p, 0);
    gpio_set(bank, p, val);
    gpio_dir(bank, p, 1);
}

static void clear_pwdn(uint8_t bit)
{
    uint8_t v = r(0x020000);
    udelay(100);
    v &= (uint8_t)~bit;
    udelay(100);
    w(0x020000, v);
}

static void power_up(void)
{
    /* The two jack-sense pins without the pad's pull, as stock's board set-up leaves them
     * (0x03053926, 0x03053962). With the pull the first one read 1 with nothing plugged in,
     * and the Bluetooth module got a stream with no music in it: the board sends the sound to
     * the module or to the jacks by these lines (found 2026-11-22, the user listening). */
    gpio_dir(PIN_JACK_A, 0);
    gpio_dir(PIN_JACK_B, 0);
    gpio_pull(PIN_JACK_A, 0);
    gpio_pull(PIN_JACK_B, 0);
    /* ... and GRF +0xC4 bit 0 cleared, the third thing stock's board set-up does there and the
     * third thing the pin test did when music first came (`bt4`, test 8: +c4 went from 41 to 40).
     * The first fix kept only the pulls, and the headset was silent again with nothing in the
     * jacks. With this bit cleared too it plays, and so do the jacks (the user, build `day4`,
     * 2026-11-22). ALL THREE are needed: do not take one away. */
    *(volatile uint32_t *)(0x50010000u + 0xc4) = 0x00010000;
    pin(2, 1, 1);                               /* muted until run() */
    pin(0, 12, 0);
    pin(1, 4, 1);
    pin(2, 14, 1);
    pin(2, 2, 1);
    mdelay(11);                                 /* stock: 2 + 1 + 8 ms */
    i2c_open(I2C_BUS_DAC);
    running = 0;
}

static void output_stage_on(void)               /* stock steps 38 to 47 */
{
    w(0x010010, 0x99);
    w(0x180000, 0x45);
    w(0x010010, 0x00);
    clear_pwdn(0x40);                           /* serial port on */
    w(0x010010, 0x99);
    w(0x080032, 0x20);
    clear_pwdn(0x10);                           /* output stage on */
    mdelay(10);
    w(0x080032, 0x00);
    w(0x010010, 0x00);
}

static void setup(uint8_t rate_idx)
{
    static const struct { uint32_t reg; uint8_t val; } a[] = {
        { 0x01000c, 0x04 }, { 0x040010, 0x01 }, { 0x040011, 0x00 }, { 0x040012, 0x08 }, { 0x040013, 0x00 },
        { 0x040014, 0x1f }, { 0x040015, 0x00 }, { 0x040016, 0x3f }, { 0x040017, 0x00 }, { 0x040018, 0x0c },
        { 0x040019, 0x0a }, { 0x050000, 0x00 }, { 0x050001, 0x00 }, { 0x05000a, 0x07 }, { 0x05000b, 0x0f },
    };
    uint32_t e0 = dac_errors;

    for (int i = 0; i < 3; i++)
        dac_ap30_id[i] = r(0x010000u + (uint32_t)i);
    w(0x0b0000, 0x1e);
    w(0x020052, 0x02);                          /* its own crystal */
    r(0x0f0000);
    w(0x0f0010, 0xe7);
    w(0x020000, 0xf6);
    r(0x020000);
    for (unsigned i = 0; i < sizeof a / sizeof a[0]; i++)
        w(a[i].reg, a[i].val);
    w(0x090000, dac_ap30_filter);
    w(0x090001, 0xff);                          /* (stock: 00, then its volume) */
    w(0x090002, 0xff);
    w(0x090003, 0xec);
    w(0x090004, 0x00);
    w(0x0b0000, 0x1e);
    mdelay(80);
    w(0x080000, dac_ap30_gain);
    w(0x0d0000, 0x04);
    w(0x0d0001, 0x00);
    r(0x0f0000);
    r(0x0f0001);
    w(0x0f0010, 0x87);
    w(0x0f0011, 0x07);
    r(0x0f0000);
    w(0x010006, 0x04);
    w(0x01000d, 0x02);
    output_stage_on();
    w(0x05000a, 0x07);
    w(0x05000b, 0x0f);
    w(0x01000b, rate_idx);
    log_printf("dac: AP30 set-up, id %02x %02x %02x, %u bus errors", dac_ap30_id[0], dac_ap30_id[1], dac_ap30_id[2],
               dac_errors - e0);
}

static void run(void)
{
    mdelay(400);
    pin(0, 12, 0);
    mdelay(10);
    gpio_set(2, 1, 0);                          /* un-mute */
    gpio_set(2, 14, 0);
    running = 1;
}

static void rate(uint8_t rate_idx)
{
    w(0x05000a, 0x07);
    w(0x05000b, 0x0f);
    w(0x01000b, rate_idx);
}

static void volume(uint8_t v)
{
    w(0x090001, v);
    w(0x090002, v);
    if (v == 0xff)
        gpio_set(2, 1, 1);
    else if (running)
        gpio_set(2, 1, 0);
}

static void power_down_regs(void)
{
    w(0x0f0010, 0x00);
    w(0x020000, 0x10);
    w(0x0f0000, 0xff);
    w(0x020000, 0x40);
}

static void standby(int on)
{
    if (on) {
        gpio_set(2, 1, 1);
        power_down_regs();
        gpio_set(2, 14, 1);
        running = 0;
    } else {
        w(0x020000, 0xf6);
        output_stage_on();
    }
}

static void stop(void)
{
    gpio_set(1, 4, 0);
    gpio_set(2, 1, 1);
    power_down_regs();
    gpio_set(2, 14, 1);
    gpio_set(2, 2, 0);
    i2c_close(I2C_BUS_DAC);
    running = 0;
}

const struct dac_ops dac_ap30 = { "AP30", 1, power_up, setup, run, rate, volume, standby, stop };
