/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include <stdarg.h>
#include "devapp.h"
#include "board_ap30.h"
#include "emmc.h"
#include "lcd.h"
#include "regs.h"
#include "text.h"
#include "shim.h"

extern uint32_t boot_regs[4], boot_tag;
static int lcd_up;
int dev_quiet;

#define C_BG   RGB(16, 17, 20)
#define C_TEXT RGB(243, 242, 238)
#define C_DIM  RGB(169, 171, 179)
#define C_BAR  RGB(27, 29, 34)
#define C_ACC  RGB(240, 144, 42)

static void centred(int y, const char *s, uint16_t fg)
{
    int w = 0;
    for (const char *p = s; *p; p++)
        w += font_ascii[*p >= 32 && *p < 127 ? *p - 32 : 0].adv;
    lcd_fill(0, y, LCD_W, FONT_H, C_BG);
    text_draw(w < LCD_W ? (LCD_W - w) / 2 : 0, y, s, LCD_W, fg, C_BG);
}

void dev_card(const char *title, const char *line, int permille, const char *sub)
{
    static int shown;
    if (!shown)
        lcd_fill(0, 0, LCD_W, LCD_H, C_BG);
    centred(74, title, C_TEXT);
    centred(104, line ? line : "", C_DIM);
    if (permille >= 0) {
        int w = 200 * (permille > 1000 ? 1000 : permille) / 1000;
        lcd_fill(48, 134, w, 6, C_ACC);
        lcd_fill(48 + w, 134, 200 - w, 6, C_BAR);
    } else
        lcd_fill(48, 134, 200, 6, C_BG);
    centred(152, sub ? sub : "", C_DIM);
    if (!shown) {
        shown = 1;
        lcd_sync();
        lcd_backlight(1);
    }
}

void dev_line(int row, uint16_t fg, const char *fmt, ...)
{
    char s[64];
    va_list ap;
    if (dev_quiet)
        return;
    va_start(ap, fmt);
    kvsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    text_draw(4, 28 + row * FONT_H, s, LCD_W - 4, fg, 0);
}

__attribute__((weak)) void fault_report(const uint32_t *f, uint32_t exc)
{
    __asm volatile ("cpsid i");
    if (lcd_up) {
        lcd_backlight(1);                       /* (a quiet start may not have lit it yet) */
        lcd_fill(0, 0, LCD_W, 24, RGB(200, 0, 0));
        text_draw(28, 4, "FAULT", LCD_W, DEV_WHITE, RGB(200, 0, 0));
    }
    dlog("FAULT exc %u cfsr %08x bfar %08x", exc, REG(0xe000ed28u), REG(0xe000ed38u));
    if (f)
        dlog("  pc %08x lr %08x r0 %08x r1 %08x r2 %08x r3 %08x", f[6], f[5], f[0], f[1], f[2], f[3]);
    /* The log goes to the eMMC even from here: a development image has no other way to say
     * what happened. (If the fault came from inside an eMMC transfer, this may fail.) */
    dlog_flush();
    for (volatile uint32_t i = 0; i < 4000000; i++)
        ;
    lcd_sync();
    if (vbus())
        reboot_loader_usb();
    for (;;)
        ;
}

void dev_start(const char *title, int fast)
{
    power_hold(1);
    REG(0x60080804u) |= 2u;                     /* USB soft disconnect, as the loader left it */
    clock_crystal();
    timer_init();
    timer24_init();
    if (fast) {
        fast = clock_fast();
        timer_init();
    }
    dlog("%s: tag %08x, core %u Hz (measured %u), battery %u mV, vbus %d", title, boot_tag, cpu_hz,
         clock_measure(20), battery_mv(), vbus());
    lcd_init();
    lcd_up = 1;
    if (lcd_dma_mode) {                         /* the whole screen once more, timed */
        lcd_sync();
        uint32_t t = ticks();
        lcd_fill(0, 0, LCD_W, LCD_H, 0);
        lcd_sync();
        t = ticks() - t;
        dlog("lcd: DMA mode %d, the whole screen (%u bytes) in %u us, %u failed", lcd_dma_mode, LCD_W * LCD_H * 2, t,
             lcd_dma.fails);
    }
    clock_fast_ok();                            /* we got this far at the fast clock */
    if (dev_quiet) {                            /* dark until the application has its own picture */
        lcd_backlight(0);
        lcd_fill(0, 0, LCD_W, LCD_H, 0);
    } else {
        lcd_fill(0, 0, LCD_W, 24, RGB(0, 60, 120));
        text_draw(28, 4, title, LCD_W - 28, DEV_WHITE, RGB(0, 60, 120));
        lcd_backlight(1);
    }
    if (BOOT_BLOCK->magic == BOOT_MAGIC && BOOT_BLOCK->app[0])
        dlog("shim: started '%s' from slot %u in %u ms, status %x, starts %u", BOOT_BLOCK->app,
             BOOT_BLOCK->slot, BOOT_BLOCK->load_ms, BOOT_BLOCK->status, BOOT_BLOCK->starts);
    /* Alive: the shim stops counting failed starts. Not with the watchdog armed (a test build):
     * a run that hangs after this point is reset by it and started again, and only a count
     * that keeps rising ends that in the loader's USB mode; such a build is alive when it ends. */
    if (!(REG(WDT_CR) & 1))
        boot_healthy();
    int er = emmc_probe();
    dlog("emmc: probe %04x -> %s", emmc_probe_bits,
         er ? "addressing NOT found" : emmc_mode == 2 ? "byte addressing" : "sector addressing");
    if (!er)
        dlog_resume();                          /* started by another application: its log first */
    dev_line(0, er ? DEV_RED : DEV_GREEN, "eMMC: %s",
             er ? "addressing NOT found" : emmc_mode == 2 ? "byte addressing" : "sector addressing");
}

void dev_chain(const char *app, const char *arg)
{
    dlog("chain: to '%s' %s", app, arg ? arg : "");
    if (emmc_mode)
        dlog_chain();
    lcd_sync();
    boot_chain(app, arg);
}

static void end(int off)
{
    clock_fast_ok();
    boot_healthy();
    if (lcd_dma.xfers) {
        lcd_sync();
        dlog("lcd: DMA mode %d: %u transfers, %u bytes, %u us waited for them (longest %u), %u failed", lcd_dma_mode,
             lcd_dma.xfers, lcd_dma.bytes, lcd_dma.wait_us, lcd_dma.wait_max, lcd_dma.fails);
        if (lcd_dma.fails)
            dlog("lcd: DMA failure: %s; VOP status %x int %x, DMA en %x sar %x", lcd_dma.fail_why, lcd_dma.fail_regs[0],
                 lcd_dma.fail_regs[1], lcd_dma.fail_regs[2], lcd_dma.fail_regs[3]);
    }
    if (REG(WDT_CR) & 1) {                      /* armed (a test build): it cannot be switched off;
                                                 * its longest period for what comes next */
        REG(WDT_TORR) = 15;
        wdt_kick();
        dlog("wdt: armed, left at its longest period");
    }
    int wr = emmc_mode ? dlog_flush() : -99;
    dev_line(12, wr ? DEV_RED : DEV_GREEN, "log: %s (%d)", wr ? "NOT written" : "written", wr);
    if (dev_quiet)
        lcd_backlight(0);
    else
        mdelay(500);
    lcd_sync();
    if (vbus() && !off)
        reboot_loader_usb();
    dev_line(13, DEV_WHITE, "power off");          /* on battery: nothing to return to */
    while (gpio_get(PIN_WHEEL_PUSH))            /* (the wheel may still be held) */
        ;
    mdelay(300);
    lcd_sync();
    lcd_backlight(0);
    power_hold(0);
    for (;;) {                                  /* still here: the cable keeps the board up. Dark, until
                                                 * the wheel is pushed: then a start as from off */
        if (gpio_get(PIN_WHEEL_PUSH)) {
            mdelay(50);
            if (gpio_get(PIN_WHEEL_PUSH))
                reboot();
        }
    }
}

void dev_end(void)
{
    end(0);
    for (;;)
        ;
}

void dev_off(void)
{
    end(1);
    for (;;)
        ;
}
