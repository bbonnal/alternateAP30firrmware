/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/board.c (GPIO, clock gates, SysTick, ADC, reset); AP30 pins and key ladder are ours */
#include "board_ap30.h"
#include "regs.h"

static const uint32_t gpio_base[3] = { GPIO0_BASE, GPIO1_BASE, GPIO2_BASE };

void iomux(int bank, int pin, int func)
{
    int sh = 2 * (pin & 7);
    REG(GRF_IOMUX(bank, pin)) = (3u << (16 + sh)) | ((uint32_t)func << sh);
}

void gpio_dir(int bank, int pin, int out)
{
    volatile uint32_t *r = (volatile uint32_t *)(gpio_base[bank] + GPIO_DDR);
    *r = out ? *r | (1u << pin) : *r & ~(1u << pin);
}

void gpio_pull(int bank, int pin, int on)
{
    uint32_t bit = 1u << (pin & 7);
    REG(GRF_PULL(bank, pin)) = bit << 16 | (on ? 0 : bit);
}

void gpio_set(int bank, int pin, int val)
{
    volatile uint32_t *r = (volatile uint32_t *)(gpio_base[bank] + GPIO_DR);
    *r = val ? *r | (1u << pin) : *r & ~(1u << pin);
}

int gpio_get(int bank, int pin)
{
    return (REG(gpio_base[bank] + GPIO_EXT) >> pin) & 1;
}

uint32_t gpio_port(int bank)
{
    return REG(gpio_base[bank] + GPIO_EXT);
}

uint32_t gpio_ddr(int bank)
{
    return REG(gpio_base[bank] + GPIO_DDR);
}

/* Clock gates and soft resets are numbered 16 * register + bit. A gate bit at 1 stops the clock.
 * CLKGATE7 is read back and written with a full mask (as echo-mini-newfw does). */
void clk_gate(int n, int on)
{
    uint32_t bit = 1u << (n & 15);

    if (n >> 4 == 7) {
        uint32_t v = REG(CRU_CLKGATE(7)) & 0xffff;
        REG(CRU_CLKGATE(7)) = 0xffff0000u | (on ? v & ~bit : v | bit);
        return;
    }
    REG(CRU_CLKGATE(n >> 4)) = bit << 16 | (on ? 0 : bit);
}

void soft_reset(int n, int on)
{
    REG(CRU_SOFTRST(n >> 4)) = (1u << (16 + (n & 15))) | ((on ? 1u : 0u) << (n & 15));
}

/* ---- clocks and time ---- */
uint32_t cpu_hz = 24000000;
int clock_core_a_wait;          /* see clock_fast(): off, proven on the device 2026-11-20 */
static volatile uint32_t ms_count;

static void spin(uint32_t n)
{
    __asm volatile ("1: subs %0, %0, #1\n bne 1b" : "+r"(n));
}

/* The state the loader itself expects before any reset: crystal, all dividers at 1 */
void clock_crystal(void)
{
    REG(CRU_MODE_CON) = 0x00010000;
    spin(2000);
    REG(CRU_CLKSEL0) = 0xffff0000;
    spin(2000);
    REG(CRU_CLKSEL1) = 0x03000000;
    spin(2000);
    cpu_hz = 24000000;
}

/* PLL at 400 MHz (24 MHz / 2 * 100 / 3), core and HiFi core at PLL / 2, PCLK at core / 4:
 * echo-mini-newfw's sequence, unchanged. A marker in PMU-SRAM is set during the attempt and
 * cleared by clock_fast_ok() once the firmware runs: if it is still there at the next start,
 * the previous fast start did not get that far and we stay on the crystal. */
int clock_fast(void)
{
    volatile uint32_t *mark = (volatile uint32_t *)PMUSRAM_FAST_MARK;

    clock_crystal();
    if (*mark == FAST_MAGIC)
        return 0;
    *mark = FAST_MAGIC;

    REG(CRU_PLL_CON1) = 0x80008000;
    REG(CRU_PLL_CON1) = 0x40004000;             /* PLL powered down while reprogrammed */
    REG(CRU_PLL_CON2) = 0x08000000;
    REG(CRU_PLL_CON0) = 0xffff3064;             /* FBDIV 100, POSTDIV1 3 */
    REG(CRU_PLL_CON1) = 0x11ff1042;             /* REFDIV 2, POSTDIV2 1, integer mode */
    REG(CRU_PLL_CON2) = 0x08000000;
    REG(CRU_PLL_CON1) = 0x40000000;             /* power up */
    for (uint32_t n = 0; !(REG(CRU_PLL_CON1) & PLL_LOCK); n++)
        if (n > 2400000)
            return 0;

    /* GRF_INTER_CON0 bits 12 and 13: one more response cycle for core A's RAMs; 14 and 15: the
     * same for core B's (left off). echo-mini-newfw keeps core A's on at 200 MHz; the stock
     * firmware only sets them above 300 MHz. Off here by default: 28 % faster on the device and
     * clean over a 20,000-frame emulator run (docs/hardware-log.md); clock_core_a_wait = 1
     * brings the cycle back. */
    REG(GRF_INTER_CON0) = clock_core_a_wait ? 0xf0403040 : 0xf0400040;
    REG(CRU_CLKSEL0) = 0xffff1001;              /* core / 2, HiFi core / 2 */
    spin(2000);
    REG(CRU_CLKSEL1) = 0x03000200;              /* PCLK = core / 4 */
    spin(2000);
    for (int i = 0; i < 10; i++) {
        REG(CRU_MODE_CON) = 0x00010001;         /* core on the PLL */
        spin(2000);
        if (REG(CRU_MODE_CON) & 1)
            break;
    }
    cpu_hz = ((REG(CRU_MODE_CON) & 1) ? 400000000u : 24000000u) / ((REG(CRU_CLKSEL0) & 7) + 1);
    return cpu_hz > 24000000u;
}

void clock_fast_ok(void)
{
    *(volatile uint32_t *)PMUSRAM_FAST_MARK = 0;
}

void timer24_init(void)
{
    clk_gate(8 * 16 + 14, 1);                   /* pclk_timer */
    clk_gate(0 * 16 + 12, 1);                   /* clk_timer1 */
    REG(CRU_BASE + 0x1c) = 0x9f000000;          /* CLKSEL2: timer1 from 24 MHz, divider 1 */
    soft_reset(1 * 16 + 5, 1);
    udelay(2);
    soft_reset(1 * 16 + 5, 0);
    REG(TIMER1_BASE + 0x10) = 0;                /* off */
    REG(TIMER1_BASE + 0x00) = 0xffffffffu;      /* load count, both halves */
    REG(TIMER1_BASE + 0x04) = 0xffffffffu;
    REG(TIMER1_BASE + 0x10) = 1;                /* on, free running, interrupt masked */
}

uint32_t timer24(void)
{
    return ~REG(TIMER1_BASE + 0x08);
}

/* TIMER1 ticks (24 MHz) over 'ms' of ticks(), which counts at the assumed cpu_hz */
uint32_t clock_measure(uint32_t ms)
{
    uint32_t u0 = ticks(), u;
    while ((u = ticks()) == u0)
        ;
    uint32_t t0 = timer24();
    while (ticks() - u < ms * 1000)
        ;
    uint32_t d = timer24() - t0;
    return d ? (uint32_t)((uint64_t)cpu_hz * (24000u * ms) / d) : 0;
}

void (*tick_hook)(void);        /* rtos/rtos.c: the kernel's tick */

void SysTick_Handler(void)
{
    ms_count++;
    if (tick_hook)
        tick_hook();
}

void timer_init(void)
{
    REG(SYST_CSR) = 0;
    REG(SYST_RVR) = cpu_hz / 1000 - 1;
    REG(SYST_CVR) = 0;
    REG(SYST_CSR) = 7;                          /* core clock, interrupt, enable */
}

uint32_t millis(void)
{
    return ms_count;
}

uint32_t ticks(void)
{
    uint32_t ms, v;
    do {
        ms = ms_count;
        v = REG(SYST_CVR);
    } while (ms != ms_count);
    return ms * 1000 + (REG(SYST_RVR) - v) / (cpu_hz / 1000000);
}

void udelay(uint32_t us)
{
    uint32_t t0 = ticks();
    while (ticks() - t0 < us)
        ;
}

void wdt_kick(void)
{
    REG(WDT_CRR) = WDT_KICK;
}

void mdelay(uint32_t ms)
{
    while (ms--) {
        udelay(1000);
        wdt_kick();
    }
}

/* ---- ADC ---- */
unsigned adc_read(int ch)
{
    REG(SARADC_CTRL) &= ~0x10u;
    REG(SARADC_CTRL) = (REG(SARADC_CTRL) & ~7u) | 0x10u | (unsigned)ch;
    uint32_t t0 = ticks();
    while (!(REG(SARADC_STAS) & 1) && ticks() - t0 < 200)
        ;
    while ((REG(SARADC_STAS) & 1) && ticks() - t0 < 1000)
        ;
    return REG(SARADC_DATA) & 0x3ff;
}

int vbus(void)
{
    return (REG(GRF_SOC_STATUS) & GRF_VBUS) != 0;
}

unsigned battery_mv(void)
{
    return adc_read(ADC_BATTERY) * 5000 / 1024;
}

/* echo-mini-newfw's hifi_power() and hifi_prepare() (fw/src/hifi.c), without the core B clock
 * change: PD_HIGH on, the HIGHRAM and HiFi clocks, the HiFi side reset and released, core B
 * kept in reset. */
void highram_on(void)
{
    REG(PMU_BASE + 0x0c) = 0;                   /* PMU_PWRDN_CON: PD_HIGH on */
    clk_gate(9 * 16 + 2, 1);
    clk_gate(0 * 16 + 2, 1);                    /* hclk_cal_core: core B's side of the bus, which the
                                                 * player's hifi_sleep() gates after music (on by itself
                                                 * only when nothing has played since the start) */
    udelay(5);
    REG(CRU_CLKGATE(4)) = 0x170f0000;           /* HIGHRAM clocks */
    udelay(5);
    REG(CRU_CLKGATE(3)) = 0x01ff0000;
    udelay(5);
    REG(CRU_SOFTRST(3)) = 0x00040004;           /* core B held in reset */
    udelay(5);
    REG(CRU_SOFTRST(1)) = 0x40000000;
    REG(CRU_SOFTRST(3)) = 0x00400000;
    REG(CRU_SOFTRST(2)) = 0x00070000;
    udelay(5);
    REG(CRU_SOFTRST(3)) = 0x00840084;           /* core B, DMAC2 */
    REG(CRU_SOFTRST(2)) = 0x00080008;           /* HIFIACC */
    REG(CRU_SOFTRST(1)) = 0x40004000;           /* mailbox */
    REG(CRU_SOFTRST(2)) = 0x000f000f;           /* matrix, HIGHRAM1, HIGHRAM0, HIFIACC */
    udelay(10);
    REG(CRU_SOFTRST(2)) = 0x000f0000;
    REG(CRU_SOFTRST(3)) = 0x00800000;           /* DMAC2 out of reset; core B stays in */
    REG(CRU_SOFTRST(1)) = 0x40000000;           /* mailbox out of reset */
    udelay(10);
}

/* ---- power and reset ---- */
void power_hold(int on)
{
    iomux(PIN_POWER_HOLD, 0);
    gpio_set(PIN_POWER_HOLD, on);
    gpio_dir(PIN_POWER_HOLD, 1);
}

/* Back to the crystal before any reset: SYSRESETREQ does not reset the CRU, and the loader
 * (its Rockusb mode included) expects the 24 MHz state. */
void reboot(void)
{
    __asm volatile ("cpsid i");
    REG(SYST_CSR) = 0;
    clock_crystal();
    REG(GRF_INTER_CON0) = 0xf0400000;
    __asm volatile ("dsb");
    REG(SCB_AIRCR) = 0x05fa0004;                /* SYSRESETREQ */
    for (;;)
        ;
}

void reboot_loader_usb(void)
{
    REG(PMU_SYS_REG3) = PMU_SYS_REG3_MASK | BOOTTAG_LOADER_USB;
    reboot();
}

/* The compiler may emit calls to these */
void *memset(void *d, int c, unsigned n);
void *memcpy(void *d, const void *s, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);

void *memset(void *d, int c, unsigned n)
{
    uint8_t *p = d;
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    uint8_t *p = d;
    const uint8_t *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

char *strchr(const char *s, int c);
char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return (char *)(uintptr_t)s;
        if (!*s)
            return 0;
    }
}
