/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* M1 "hello" image: proves the boot contract, the panel, the keys and the wheel, the eMMC
 * addressing, and the way back to the loader. No audio pin is touched.
 *
 * A run: test pattern and live values on the screen for HELLO_SECONDS, everything of interest
 * written to the development log, the log stored in the eMMC, then (with USB power) back to
 * the loader's USB mode, where the host reads the log. Without USB power: wheel push = off. */
#include <stdarg.h>
#include "board_ap30.h"
#include "emmc.h"
#include "lcd.h"
#include "mshc.h"
#include "regs.h"
#include "text.h"

#ifndef HELLO_SECONDS
#define HELLO_SECONDS 6      /* the run ends this long after the last key or wheel activity */
#endif
#ifndef HELLO_FIRST_SECONDS
#define HELLO_FIRST_SECONDS HELLO_SECONDS    /* how long it waits for the first activity */
#endif
#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

extern uint32_t boot_regs[4], boot_tag;

#define WHITE RGB(255, 255, 255)
#define BLACK 0
#define GREY  RGB(96, 96, 96)

static void line(int row, uint16_t fg, const char *fmt, ...);
static void line(int row, uint16_t fg, const char *fmt, ...)
{
    char s[64];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    text_draw(4, 44 + row * FONT_H, s, LCD_W - 4, fg, BLACK);
}

static int lcd_up;

void fault_report(const uint32_t *f, uint32_t exc)
{
    __asm volatile ("cpsid i");
    if (lcd_up) {
        lcd_fill(0, 0, LCD_W, 40, RGB(200, 0, 0));
        text_draw(4, 12, "FAULT", LCD_W, WHITE, RGB(200, 0, 0));
    }
    dlog("FAULT exc %u cfsr %08x bfar %08x", exc, REG(0xe000ed28u), REG(0xe000ed38u));
    if (f)
        dlog("  pc %08x lr %08x r0 %08x r1 %08x r2 %08x r3 %08x", f[6], f[5], f[0], f[1], f[2], f[3]);
    /* no eMMC write from here: the fault may have come from inside a transfer */
    for (volatile uint32_t i = 0; i < 20000000; i++)
        ;
    if (vbus())
        reboot_loader_usb();
    for (;;)
        ;
}

static void pattern(void)
{
    static const uint16_t bar[8] = {
        RGB(255, 255, 255), RGB(255, 255, 0), RGB(0, 255, 255), RGB(0, 255, 0),
        RGB(255, 0, 255), RGB(255, 0, 0), RGB(0, 0, 255), RGB(0, 0, 0),
    };
    for (int i = 0; i < 8; i++)
        lcd_fill(i * 37, 0, 37, 24, bar[i]);
    /* a one-pixel frame: shows the offset and the visible area */
    lcd_fill(0, 26, LCD_W, 1, WHITE);
    lcd_fill(0, LCD_H - 1, LCD_W, 1, WHITE);
    lcd_fill(0, 26, 1, LCD_H - 26, WHITE);
    lcd_fill(LCD_W - 1, 26, 1, LCD_H - 26, WHITE);
    text_draw(4, 28, "AP30 hello  " BUILD_ID, LCD_W - 4, WHITE, BLACK);
}

static void log_state(void)
{
    dlog("hello " BUILD_ID ": boot r0 %08x r1 %08x r2 %08x r3 %08x tag %08x", boot_regs[0],
         boot_regs[1], boot_regs[2], boot_regs[3], boot_tag);
    dlog("cru: mode %08x pll %08x %08x %08x sel0 %08x sel1 %08x sel2 %08x", REG(CRU_MODE_CON),
         REG(CRU_PLL_CON0), REG(CRU_PLL_CON1), REG(CRU_PLL_CON2), REG(CRU_CLKSEL0),
         REG(CRU_CLKSEL1), REG(CRU_BASE + 0x1c));
    for (int i = 0; i < 12; i += 4)
        dlog("cru: gate%d.. %04x %04x %04x %04x", i, REG(CRU_CLKGATE(i)) & 0xffff,
             REG(CRU_CLKGATE(i + 1)) & 0xffff, REG(CRU_CLKGATE(i + 2)) & 0xffff,
             REG(CRU_CLKGATE(i + 3)) & 0xffff);
    dlog("grf: soc_status %08x inter_con0 %08x wdt_cr %08x", REG(GRF_SOC_STATUS),
         REG(GRF_INTER_CON0), REG(WDT_CR));
    for (int b = 0; b < 3; b++)
        dlog("gpio%d: pins %08x ddr %08x mux %08x %08x %08x %08x", b, gpio_port(b), gpio_ddr(b),
             REG(GRF_IOMUX(b, 0)), REG(GRF_IOMUX(b, 8)), REG(GRF_IOMUX(b, 16)), REG(GRF_IOMUX(b, 24)));
    dlog("adc: ch0 %u ch1 %u ch2 %u ch3 %u  battery %u mV  vbus %d", adc_read(0), adc_read(1),
         adc_read(2), adc_read(3), battery_mv(), vbus());
    dlog("emmc host: clkdiv %08x clkena %08x ctype %08x status %08x  vop timing %08x",
         REG(MSHC_EMMC + MSHC_CLKDIV), REG(MSHC_EMMC + MSHC_CLKENA), REG(MSHC_EMMC + MSHC_CTYPE),
         REG(MSHC_EMMC + 0x48), REG(VOP_TIMING));
}

int main(void)
{
    power_hold(1);
    uint32_t mode0 = REG(CRU_MODE_CON), sel0 = REG(CRU_CLKSEL0), sel1 = REG(CRU_CLKSEL1);
    clock_crystal();
    timer_init();
    timer24_init();
    uint32_t hz24 = clock_measure(20);
#ifdef HELLO_FAST
    int fast = clock_fast();
    timer_init();
    dlog("clock: crystal measured %u Hz; fast=%d, cpu_hz %u, measured %u Hz", hz24, fast, cpu_hz,
         clock_measure(20));
#else
    dlog("clock: crystal measured %u Hz", hz24);
#endif
    dlog("at entry: cru mode %08x sel0 %08x sel1 %08x", mode0, sel0, sel1);
    /* The loader may start us with its USB device still attached to the host (its Rockusb
     * mode left by a reset command): detach, so that the host sees a clean disconnect and a
     * later return to the loader a clean connect. DWC2 device control, soft disconnect. */
    dlog("usb: gotgctl %08x gusbcfg %08x dctl %08x dsts %08x", REG(0x60080000u), REG(0x6008000cu),
         REG(0x60080804u), REG(0x60080808u));
    REG(0x60080804u) |= 2u;
    log_state();

    lcd_init();
    lcd_up = 1;
    pattern();
    lcd_backlight(1);
    dlog("lcd: init done");

    int er = emmc_probe();
    dlog("emmc: probe %04x, mode %d", emmc_probe_bits, emmc_mode);
    line(0, er ? RGB(255, 80, 80) : RGB(80, 255, 80), "eMMC: %s",
         er ? "addressing NOT found" : emmc_mode == 2 ? "byte addressing" : "sector addressing");

    /* inputs: wheel phases and push, both jack pins, charger, card detect */
    static const int in_pins[][2] = { { PIN_WHEEL_PUSH }, { PIN_WHEEL_A }, { PIN_WHEEL_B },
                                      { PIN_CHARGING }, { PIN_SD_DETECT }, { PIN_JACK_A },
                                      { PIN_JACK_B } };
    for (unsigned i = 0; i < sizeof in_pins / sizeof in_pins[0]; i++) {
        iomux(in_pins[i][0], in_pins[i][1], 0);
        gpio_dir(in_pins[i][0], in_pins[i][1], 0);
    }

    uint32_t t_end = millis() + HELLO_FIRST_SECONDS * 1000u, t_draw = 0, t_adc = 0;
    int last_key = -1, key_stable = 0, key_cand = -1, a_prev = gpio_get(PIN_WHEEL_A);
    int up = 0, down = 0, push_prev = -1, key_logs = 0;
    unsigned raw = 1023, raw_min = 1023, raw_max = 0;

    while ((int32_t)(t_end - millis()) > 0) {
        /* wheel: as the stock firmware, on each edge of A, A == B is one way, A != B the other */
        int a = gpio_get(PIN_WHEEL_A), b = gpio_get(PIN_WHEEL_B);
        if (a != a_prev) {
            a_prev = a;
            if (a == b)
                up++;
            else
                down++;
            if (key_logs < 120) {
                dlog("wheel: A=%d B=%d -> %s (%d/%d)", a, b, a == b ? "A==B" : "A!=B", up, down);
                key_logs++;
            }
            t_end = millis() + HELLO_SECONDS * 1000u;       /* activity keeps the test alive */
        }
        int push = gpio_get(PIN_WHEEL_PUSH);
        if (push != push_prev) {
            if (push_prev >= 0 && key_logs < 120) {
                dlog("wheel push: %d", push);
                key_logs++;
                t_end = millis() + HELLO_SECONDS * 1000u;
            }
            push_prev = push;
            if (push && !vbus())
                break;
        }
        uint32_t now = millis();
        wdt_kick();
        if (now - t_adc >= 10) {
            t_adc = now;
            raw = adc_read(ADC_KEYS);
            int k = key_ladder(raw);
            if (k == key_cand) {
                if (key_stable < 100)
                    key_stable++;
            } else {
                key_cand = k;
                key_stable = 0;
                raw_min = raw_max = raw;
            }
            if (raw < raw_min)
                raw_min = raw;
            if (raw > raw_max)
                raw_max = raw;
            if (key_stable == 5 && k != last_key) {         /* 50 ms in the same band */
                if (key_logs < 120) {
                    dlog("key: %s raw %u (%u..%u)", key_name(k), raw, raw_min, raw_max);
                    key_logs++;
                }
                if (last_key >= 0)
                    t_end = millis() + HELLO_SECONDS * 1000u;
                last_key = k;
            }
        }
        if (now - t_draw >= 200) {
            t_draw = now;
            line(1, WHITE, "keys ADC %4u  %s", raw, key_name(key_ladder(raw)));
            line(2, WHITE, "wheel A%d B%d push %d  +%d -%d", a, b, push, up, down);
            line(3, WHITE, "battery %u mV  USB %d  chg %d", battery_mv(), vbus(),
                 gpio_get(PIN_CHARGING));
            line(4, WHITE, "SD %d  jack A%d B%d", gpio_get(PIN_SD_DETECT), gpio_get(PIN_JACK_A),
                 gpio_get(PIN_JACK_B));
            line(5, GREY, "time left %d s", (int)(t_end - now) / 1000);
        }
    }

    dlog("end: wheel +%d -%d, key events logged %d", up, down, key_logs);
    clock_fast_ok();
    log_state();
    dlog("jacks at the end: A(2_8)=%d B(0_13)=%d  sd detect %d  charging pin %d",
         gpio_get(PIN_JACK_A), gpio_get(PIN_JACK_B), gpio_get(PIN_SD_DETECT), gpio_get(PIN_CHARGING));
    int wr = er ? -99 : dlog_flush();
    line(6, wr ? RGB(255, 80, 80) : RGB(80, 255, 80), "log: %s (%d)", wr ? "NOT written" : "written", wr);
    mdelay(700);

    if (vbus()) {
        line(7, WHITE, "back to the loader");
        mdelay(300);
        reboot_loader_usb();
    }
    line(7, WHITE, "wheel push = off");
    while (!gpio_get(PIN_WHEEL_PUSH))
        ;
    lcd_backlight(0);
    power_hold(0);
    for (;;)
        ;
}
