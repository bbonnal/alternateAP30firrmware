/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/lcd.c (VOP bus access, table format, timing shape) */
/* JD9853-type panel of the AP30. The set-up bytes, the reset timing, the +24 column offset
 * and the bus timing formula are facts read from the stock firmware V1.7.8 (overlay 4, init at
 * 0x0308108C, window at 0x03080F28, timing at 0x030545C0): docs/research/ap30-lcd.md.
 * The CPU writes every byte in bypass mode, or (LCD_DMA, the default since the user saw its picture on the panel, 2026-11-22)
 * DMAC1 feeds the VOP's FIFO with words of two pixels: the engine of echo-mini-newfw's lcd.c,
 * proven there on the same chip. */
#include "lcd.h"
#include "board_ap30.h"
#include "regs.h"

#define COL_OFFSET 24           /* the 296 visible columns are controller columns 24..319 */

/* ---- DMA: DMAC1 channel 0 (the audio's is 5), request 14 (VOP), 32-bit words. A transfer is
 * started and left to run; the next one and any command to the panel first wait for its end
 * (lcd_sync), as does the audio's reset of DMAC1. One not done in time switches the output to
 * the CPU for good (lcd_lost: the caller redraws). ---- */
#define DMAC1       0x60000000u
#define D_SAR       (DMAC1 + 0x00)
#define D_DAR       (DMAC1 + 0x08)
#define D_LLP       (DMAC1 + 0x10)
#define D_CTL       (DMAC1 + 0x18)
#define D_CTLH      (DMAC1 + 0x1c)
#define D_CFG       (DMAC1 + 0x40)
#define D_CFGH      (DMAC1 + 0x44)
#define D_MASK_TFR  (DMAC1 + 0x310)
#define D_MASK_BLK  (DMAC1 + 0x318)
#define D_MASK_ERR  (DMAC1 + 0x330)
#define D_CLR_TFR   (DMAC1 + 0x338)
#define D_CLR_BLK   (DMAC1 + 0x340)
#define D_CLR_ERR   (DMAC1 + 0x358)
#define D_DMA_CFG   (DMAC1 + 0x398)
#define D_CH_EN     (DMAC1 + 0x3a0)
/* CTL: 32-bit words both sides, bursts of 16, source incremented (D_SFIX: fixed), destination
 * fixed, memory to peripheral with the DMAC as flow controller, source on AHB master 2: the
 * values stock uses (0x0210D924) and Echo checked on its device */
#define D_CTL_BASE  0x0210d924u
#define D_SFIX      0x00000400u
#define D_LLP_EN    0x18000000u
#define BLOCK_WORDS 2048u
#define DMA_TIMEOUT 50000u                      /* us: a whole frame takes under 10 ms */

/* VOP_CON for the FIFO: a word goes out as four bytes. 1: half-words swapped, so a buffer of
 * RGB565 pixels in their natural order is right (Echo, seen on its panel); 2: what stock uses,
 * with its pixels stored swapped in pairs (here only to compare by eye) */
static const uint32_t dma_con[3] = { 0, 0x16, 0x06 };

int lcd_dma_mode = LCD_DMA;
int lcd_lost;
struct lcd_dma_stats lcd_dma;

struct lli {
    uint32_t sar, dar, llp, ctl, ctlh;
};
static struct lli lli[LCD_ROWS_MAX];
static uint32_t fill_word;                      /* a fill's two pixels, read again and again */
static int dma_busy;
static uint32_t dma_t0;

static void set_timing(uint32_t hclk);

static void dma_fail(const char *why)
{
    uint32_t vs = REG(VOP_STATUS), vi = REG(VOP_INT_STATUS), en = REG(D_CH_EN), sar = REG(D_SAR);

    REG(D_CH_EN) = 1u << 8;                     /* our channel off */
    REG(VOP_SRT) = 1;
    set_timing(cpu_hz);
    REG(VOP_CON) = VOP_CON_BYPASS;
    lcd_dma.fails++;
    lcd_dma.fail_why = why;
    lcd_dma.fail_regs[0] = vs;
    lcd_dma.fail_regs[1] = vi;
    lcd_dma.fail_regs[2] = en;
    lcd_dma.fail_regs[3] = sar;
    lcd_dma_mode = 0;
    dma_busy = 0;
    lcd_lost = 1;
}

/* The transfer in flight, if any, finished; the VOP back in bypass for the CPU */
void lcd_sync(void)
{
    if (!dma_busy)
        return;
    uint32_t t = ticks();
    while (REG(D_CH_EN) & 1u)                   /* the channel's last word into the FIFO */
        if (ticks() - dma_t0 > DMA_TIMEOUT) {
            dma_fail("DMA still running");
            return;
        }
    /* The FIFO still drains into the panel, and without VOP_START the VOP's "working" bit does
     * not rise: a fixed time before commands go out in bypass mode (Echo: 20 us, RECHO 12) */
    udelay(20);
    while (REG(VOP_STATUS) & 1)
        if (ticks() - dma_t0 > DMA_TIMEOUT) {
            dma_fail("VOP still working");
            return;
        }
    uint32_t w = ticks() - t;
    lcd_dma.wait_us += w;
    if (w > lcd_dma.wait_max)
        lcd_dma.wait_max = w;
    REG(VOP_CON) = VOP_CON_BYPASS;
    dma_busy = 0;
}

static inline void cmd(uint8_t c)
{
    lcd_sync();
    REG(VOP_CMD) = c;
}

static inline void dat(uint8_t d)
{
    REG(VOP_DATA) = d;
}

/* command, number of data bytes, data. A count of 0x80 | n is a delay of n * 10 ms. */
static const uint8_t init_tab[] = {
    0x01, 0x8c,                                 /* (the same 120 ms after the reset by command) */
    0xdf, 2, 0x98, 0x53,
    0xde, 1, 0x00,
    0xb2, 1, 0x25,
    0xb7, 4, 0x00, 0x29, 0x00, 0x51,
    0xbb, 6, 0x4f, 0x1a, 0x55, 0x73, 0x63, 0xf0,
    0xc0, 2, 0x44, 0xa4,
    0xc1, 1, 0x12,
    0xc3, 8, 0x7d, 0x07, 0x14, 0x06, 0xc8, 0x71, 0x6c, 0x77,
    0xc4, 12, 0x00, 0x00, 0x94, 0x79, 0x25, 0x0a, 0x16, 0x79, 0x25, 0x0a, 0x16, 0x82,
    0xc8, 32, 0x3f, 0x32, 0x2a, 0x22, 0x26, 0x25, 0x1e, 0x1e, 0x1c, 0x1c, 0x19, 0x0e, 0x09, 0x02, 0x06, 0x00,
              0x3f, 0x32, 0x2a, 0x22, 0x26, 0x25, 0x1e, 0x1e, 0x1c, 0x1c, 0x19, 0x0e, 0x09, 0x02, 0x06, 0x00,
    0xd0, 5, 0x04, 0x06, 0x6b, 0x0f, 0x00,
    0xd7, 2, 0x00, 0x30,
    0xe6, 1, 0x10,
    0xde, 1, 0x01,
    0xb7, 5, 0x03, 0x13, 0xef, 0x35, 0x35,
    0xc1, 3, 0x14, 0x15, 0xc0,
    0xc2, 2, 0x06, 0x3a,
    0xc4, 2, 0x72, 0x12,
    0xbe, 1, 0x00,
    0xde, 1, 0x00,
    0x35, 1, 0x00,
    0x36, 1, 0xa0,
    0x3a, 1, 0x05,
    0x2a, 4, 0x00, 0x00, 0x00, 0xef,
    0x2b, 4, 0x00, 0x00, 0x01, 0x27,
    0x11, 0x8c,
    0x29, 0x81,
};

static void send_table(const uint8_t *t, unsigned len)
{
    for (unsigned i = 0; i < len;) {
        cmd(t[i++]);
        unsigned n = t[i++];
        if (n & 0x80) {
            mdelay((n & 0x7f) * 10);
            continue;
        }
        while (n--)
            dat(t[i++]);
    }
}

/* n = hclk / 8 MHz; CS-to-strobe = n / 16, strobe width = n / 12 (1 at least),
 * strobe-to-CS = n / 16 (1 at least): 0x0021 up to 127 MHz, 0x1041 at 200 MHz */
static void set_timing(uint32_t hclk)
{
    uint32_t n = hclk / 8000000, csrw = n >> 4, rwpw = n / 12, rwcs = n >> 4;

    if (rwpw == 0)
        rwpw = 1;
    if (rwcs == 0)
        rwcs = 1;
    REG(VOP_TIMING) = csrw << 12 | rwpw << 5 | rwcs;
}

void lcd_window(int x0, int y0, int x1, int y1)
{
    x0 += COL_OFFSET;
    x1 += COL_OFFSET;
    cmd(0x2a);
    dat((uint8_t)(x0 >> 8));
    dat((uint8_t)x0);
    dat((uint8_t)(x1 >> 8));
    dat((uint8_t)x1);
    cmd(0x2b);
    dat((uint8_t)(y0 >> 8));
    dat((uint8_t)y0);
    dat((uint8_t)(y1 >> 8));
    dat((uint8_t)y1);
    cmd(0x2c);
}

void lcd_pixel(uint16_t color)
{
    dat((uint8_t)(color >> 8));                 /* high byte first on the bus */
    dat((uint8_t)color);
}

void lcd_bytes(const uint8_t *p, uint32_t n)
{
    while (n--)
        dat(*p++);
}

/* The n blocks of lli[] (w x h pixels in all) into the window just set */
static void dma_go(int w, int h, unsigned n)
{
    REG(VOP_INT_CLEAR) = 7;
    REG(VOP_FIFO_WM) = 8u << 8 | 8u;
    /* The VOP counts the pixels in lines of LCD_SIZE's width, and a line of an odd number of
     * pixels ends in the middle of a word (Echo, on its device). The panel wraps the rows
     * itself: an odd width is told as lines of h pixels (h is even then, w * h being so) */
    uint32_t lw = (uint32_t)(w & 1 ? h : w), lh = (uint32_t)(w & 1 ? w : h);
    REG(VOP_LCD_SIZE) = (lh - 1) << 12 | (lw - 1);
    for (uint32_t i = 0; (REG(VOP_STATUS) & 1) && i < 100000; i++)
        ;                                       /* its mode is changed only when idle */
    udelay(1);
    REG(VOP_CON) = dma_con[lcd_dma_mode];
    for (unsigned i = 0; i < n; i++) {
        lli[i].dar = VOP_DATA;
        lli[i].llp = i + 1 < n ? (uint32_t)(uintptr_t)&lli[i + 1] : 0;
        if (i + 1 < n)
            lli[i].ctl |= D_LLP_EN;
    }
    REG(CRU_CLKGATE(7)) = 0xffff0000;           /* DMAC1's clock (as the audio's start) */
    REG(D_CH_EN) = 1u << 8;
    REG(D_CLR_TFR) = 1u;
    REG(D_CLR_BLK) = 1u;
    REG(D_CLR_ERR) = 1u;
    REG(D_MASK_TFR) = 1u << 8;                  /* polled */
    REG(D_MASK_BLK) = 1u << 8;
    REG(D_MASK_ERR) = 1u << 8;
    REG(D_SAR) = lli[0].sar;
    REG(D_DAR) = VOP_DATA;
    REG(D_CFG) = 0x800;                         /* lowest priority; source: software */
    REG(D_CFGH) = 0x7007;                       /* destination: request 14 (VOP) */
    REG(D_CTL) = lli[0].ctl | D_LLP_EN;
    REG(D_CTLH) = lli[0].ctlh;
    REG(D_LLP) = (uint32_t)(uintptr_t)&lli[0];
    REG(D_DMA_CFG) = 1;
    REG(D_CH_EN) = 1u << 8 | 1u;
    dma_busy = 1;
    dma_t0 = ticks();
    lcd_dma.xfers++;
    lcd_dma.bytes += (uint32_t)(w * h) * 2;
}

/* w x h pixels from src (fixed: the same word each time) by DMA; -1: the caller writes them */
static int dma_send(int x, int y, int w, int h, const void *src, int fixed)
{
    uint32_t words = (uint32_t)(w * h) / 2, a = (uint32_t)(uintptr_t)src, n = 0;

    if (!lcd_dma_mode || (w * h) & 1 || !words || a & 3 || words > BLOCK_WORDS * LCD_ROWS_MAX)
        return -1;
    lcd_window(x, y, x + w - 1, y + h - 1);     /* (waits for the transfer before) */
    if (!lcd_dma_mode)                          /* (it failed meanwhile) */
        return -1;
    while (words) {
        uint32_t k = words < BLOCK_WORDS ? words : BLOCK_WORDS;
        words -= k;
        lli[n].sar = a;
        lli[n].ctl = D_CTL_BASE | (fixed ? D_SFIX : 0);
        lli[n].ctlh = k;
        if (!fixed)
            a += 4 * k;
        n++;
    }
    dma_go(w, h, n);
    return 0;
}

static void cpu_row(const uint16_t *px, int w)
{
    while (w--) {
        uint16_t p = *px++;
        dat((uint8_t)(p >> 8));
        dat((uint8_t)p);
    }
}

void lcd_blit(int x, int y, int w, int h, const uint16_t *px)
{
    if (w <= 0 || h <= 0 || !dma_send(x, y, w, h, px, 0))
        return;
    lcd_window(x, y, x + w - 1, y + h - 1);
    cpu_row(px, w * h);
}

void lcd_blit_rows(int x, int y, int w, const uint16_t *const *rows, int h)
{
    if (w <= 0 || h <= 0)
        return;
    lcd_window(x, y, x + w - 1, y + h - 1);
    int ok = lcd_dma_mode && !(w & 1) && h <= LCD_ROWS_MAX && (uint32_t)w / 2 <= BLOCK_WORDS;
    for (int i = 0; ok && i < h; i++)
        ok = !((uintptr_t)rows[i] & 3);
    if (!ok) {
        for (int i = 0; i < h; i++)
            cpu_row(rows[i], w);
        return;
    }
    for (int i = 0; i < h; i++) {
        lli[i].sar = (uint32_t)(uintptr_t)rows[i];
        lli[i].ctl = D_CTL_BASE;
        lli[i].ctlh = (uint32_t)w / 2;
    }
    dma_go(w, h, (unsigned)h);
}

void lcd_fill(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0)
        return;
    lcd_sync();                                 /* (fill_word may be in use) */
    fill_word = (uint32_t)color << 16 | color;
    if (!dma_send(x, y, w, h, &fill_word, 1))
        return;
    lcd_window(x, y, x + w - 1, y + h - 1);
    for (int n = w * h; n; n--)
        lcd_pixel(color);
}

void lcd_backlight(int on)
{
    iomux(PIN_BACKLIGHT, 0);
    gpio_set(PIN_BACKLIGHT, on);
    gpio_dir(PIN_BACKLIGHT, 1);
}

void lcd_sleep(int on)
{
    lcd_sync();
    if (on) {
        cmd(0x28);
        cmd(0x10);
        mdelay(120);
    } else {
        cmd(0x11);
        mdelay(120);
        cmd(0x29);
    }
}

void lcd_init(void)
{
    clk_gate(GATE_HCLK_VOP, 1);
    soft_reset(SRST_VOP, 0);
    set_timing(cpu_hz);

    for (int p = 15; p <= 25; p++)              /* bus pins to the VOP (stock 0x030539DA) */
        iomux(0, p, 1);

    iomux(PIN_LCD_RESET, 0);
    gpio_set(PIN_LCD_RESET, 1);
    gpio_dir(PIN_LCD_RESET, 1);
    mdelay(10);
    gpio_set(PIN_LCD_RESET, 0);
    mdelay(100);
    gpio_set(PIN_LCD_RESET, 1);
    mdelay(120);                                /* a panel that was showing a picture (another
                                                 * application's, a start soon after the last)
                                                 * takes this long to come out of a reset; one
                                                 * that slept, 5 ms: stock's 10 ms is for that */

    REG(VOP_CON) = VOP_CON_BYPASS;
    send_table(init_tab, sizeof init_tab);
    lcd_fill(0, 0, LCD_W, LCD_H, 0);
}
