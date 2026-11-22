/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Who is on the I2C buses? Read only, and built to leave the output stage alone:
 *  - the mute line GPIO2_1 is driven to "muted" and GPIO2_14 to its idle level first, as the
 *    stock firmware holds them when nothing plays;
 *  - the DAC is asked for its identity with its supply line GPIO2_2 off, then on;
 *  - GPIO1_4, which the stock firmware raises for the whole audio session (the output stage's
 *    supply, probably), is NOT touched: if the DAC does not answer without it, that step
 *    waits for the user;
 *  - no DAC register is written, no I2S signal is started; GPIO2_2 is put back to 0 at the end.
 * Also: is there a clock chip at 0xA2 on bus 0, where the stock firmware looks for one? */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "i2c.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

#define DAC 0x66

static void out(int bank, int pin, int val)
{
    iomux(bank, pin, 0);
    gpio_set(bank, pin, val);
    gpio_dir(bank, pin, 1);
}

static int read_id(const char *when)
{
    uint8_t id[6] = { 0 };
    int r = 0;
    for (int i = 0; i < 6 && !r; i++)
        r = i2c_reg24_read(I2C_BUS_DAC, DAC, 0x010000u + (uint32_t)i, &id[i]);
    dlog("dac: %s: read %d, id %02x %02x %02x %02x %02x %02x", when, r, id[0], id[1], id[2], id[3], id[4], id[5]);
    return r ? r : (id[0] << 16 | id[1] << 8 | id[2]);
}

int main(void)
{
    dev_start("AP30 I2C " BUILD_ID, 1);
    dlog("pins before: gpio0 %08x/%08x gpio1 %08x/%08x gpio2 %08x/%08x (pins/direction)", gpio_port(0), gpio_ddr(0),
         gpio_port(1), gpio_ddr(1), gpio_port(2), gpio_ddr(2));

    /* the clock chip */
    uint8_t rtc[7] = { 0 };
    i2c_open(I2C_BUS_RTC);
    int rr = i2c_reg8_read(I2C_BUS_RTC, 0xa2, 0x02, rtc, 7);
    dlog("rtc: bus 0, 0xA2: read %d; registers 02..08: %02x %02x %02x %02x %02x %02x %02x", rr, rtc[0], rtc[1], rtc[2],
         rtc[3], rtc[4], rtc[5], rtc[6]);
    dev_line(1, rr ? DEV_GREY : DEV_GREEN, "clock chip at A2: %s", rr ? "no answer" : "answers");
    i2c_close(I2C_BUS_RTC);

    /* the DAC */
    out(2, 1, 1);                               /* muted */
    out(2, 14, 1);                              /* idle level */
    out(2, 2, 0);                               /* DAC supply or reset line: off */
    mdelay(20);
    i2c_open(I2C_BUS_DAC);
    int off = read_id("GPIO2_2 = 0");
    gpio_set(2, 2, 1);
    mdelay(15);                                 /* the stock firmware waits 11 ms before its first write */
    int on = read_id("GPIO2_2 = 1");
    if (on > 0) {
        uint8_t v[4] = { 0 };
        static const uint32_t regs[4] = { 0x020000, 0x010006, 0x090001, 0x0f0000 };
        for (int i = 0; i < 4; i++)
            i2c_reg24_read(I2C_BUS_DAC, DAC, regs[i], &v[i]);
        dlog("dac: as it wakes: power-down control %02x, system clock %02x, volume B %02x, interrupt status 1 %02x",
             v[0], v[1], v[2], v[3]);
    }
    dev_line(2, on > 0 ? DEV_GREEN : DEV_RED, "DAC: off %x  on %x", (unsigned)off, (unsigned)on);
    dlog("dac: %s", on == 0x431980 ? "CS43198" : on == 0x431310 ? "CS43131" : on > 0 ? "an unknown chip" :
         "no answer with GPIO2_2 alone (GPIO1_4 not tried: left for a session with the user)");
    gpio_set(2, 2, 0);
    i2c_close(I2C_BUS_DAC);
    dlog("pins after: gpio1 %08x/%08x gpio2 %08x/%08x; %u bus errors", gpio_port(1), gpio_ddr(1), gpio_port(2),
         gpio_ddr(2), i2c_errors);
    dev_end();
}
