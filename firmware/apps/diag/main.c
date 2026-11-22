/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Diagnostics, from the player's Settings: every key, the wheel, the pins the board reports by
 * (card, jacks, charger), the registers the Bluetooth sound depends on, the battery, the
 * storage, how this start went. Plain lines of text, as the development images had them: it is
 * the one screen that is meant to look like a test. B held for a second goes back. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "lcd.h"
#include "regs.h"
#include "sd.h"
#include "shim.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

int main(void)
{
    static const char *const key[] = { "-", "Right", "Up", "Left", "Down", "Start", "Select", "B", "A", "(between)" };
    dev_start("Diagnostics  " BUILD_ID, 1);
    int sr = sd_present() ? sd_init() : -1;
    static const int in_pins[][2] = { { PIN_WHEEL_PUSH }, { PIN_WHEEL_A }, { PIN_WHEEL_B }, { PIN_CHARGING }, { PIN_SD_DETECT },
                                      { PIN_JACK_A }, { PIN_JACK_B } };
    for (unsigned i = 0; i < sizeof in_pins / sizeof in_pins[0]; i++) {     /* (their pulls are left as they are) */
        iomux(in_pins[i][0], in_pins[i][1], 0);
        gpio_dir(in_pins[i][0], in_pins[i][1], 0);
    }
    int a_prev = gpio_get(PIN_WHEEL_A), up = 0, down = 0, back = BOOT_BLOCK->magic == BOOT_MAGIC && BOOT_BLOCK->arg[0];
    uint32_t t_draw = 0, b_since = 0, t_idle = millis();

    for (;;) {
        uint32_t now = millis();
        unsigned raw = adc_read(ADC_KEYS);
        int k = key_ladder(raw), a = gpio_get(PIN_WHEEL_A), b = gpio_get(PIN_WHEEL_B);
        wdt_kick();
        if (a != a_prev) {
            a_prev = a;
            if (a == b)
                up++;
            else
                down++;
            t_idle = now;
        }
        if (k != KEY_NONE)
            t_idle = now;
        if (k != KEY_B)
            b_since = now;
        if (now - b_since > 1000 || now - t_idle > 300000)
            break;
        if (now - t_draw < 150)
            continue;
        t_draw = now;
        dev_line(1, DEV_WHITE, "key: %s   (ADC %u)", key[k < 10 ? k : 0], raw);
        dev_line(2, DEV_WHITE, "wheel A%d B%d push %d  +%d -%d", a, b, gpio_get(PIN_WHEEL_PUSH), up, down);
        dev_line(3, DEV_WHITE, "battery %u mV  USB %d  charging %d", battery_mv(), vbus(), !gpio_get(PIN_CHARGING));
        dev_line(4, DEV_WHITE, "card: slot %d, %s, %u MiB", gpio_get(PIN_SD_DETECT), sr ? "not read" : "ready",
                 sd.ready ? sd.sectors / 2048 : 0);
        dev_line(5, DEV_WHITE, "jack lines %d %d (1: a plug is in)", gpio_get(PIN_JACK_A), gpio_get(PIN_JACK_B));
        dev_line(6, DEV_WHITE, "GRF +54 %x +14 %x +c4 %x", REG(GRF_BASE + 0x54), REG(GRF_BASE + 0x14), REG(GRF_BASE + 0xc4));
        dev_line(7, DEV_GREY, "(Bluetooth sound: ..1 ..20 ..40 after music)");
        dev_line(8, DEV_WHITE, "core %u MHz  screen DMA %d, %u failed", cpu_hz / 1000000, lcd_dma_mode, lcd_dma.fails);
        dev_line(9, DEV_WHITE, "started from slot %u, try %u", BOOT_BLOCK->slot, BOOT_BLOCK->starts);
        dev_line(11, DEV_GREY, "Hold B for a second to go back");
    }
    if (back)
        dev_chain("main", "diag");
    dev_end();
}
