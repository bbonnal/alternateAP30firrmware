/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The AP30 panel: 296 x 240, Jadard JD9853-type controller with its own frame memory, on the
 * VOP used as an 8-bit 8080 bus master. */
#ifndef KERN_LCD_H
#define KERN_LCD_H

#include <stdint.h>

#define LCD_W 296
#define LCD_H 240

/* The panel sits behind a bezel whose window is 40 x 32 mm with corners of about 8 mm radius
 * (the user's eye, with text cut at 6 mm's worth): 59 pixels of each corner are hidden.
 * lcd_corner_inset(d) is how many pixels are hidden at each end of a row that is d pixels from
 * the top or bottom edge. */
#define LCD_CORNER_R 59
int lcd_corner_inset(int d);

#define RGB(r, g, b) ((uint16_t)(((r) & 0xf8) << 8 | ((g) & 0xfc) << 3 | (b) >> 3))

void lcd_init(void);
void lcd_backlight(int on);
void lcd_window(int x0, int y0, int x1, int y1);    /* then lcd_pixel() w * h times */
void lcd_pixel(uint16_t color);
void lcd_bytes(const uint8_t *p, uint32_t n);      /* pixel bytes in bus order (high byte first) */
void lcd_fill(int x, int y, int w, int h, uint16_t color);
void lcd_sleep(int on);

/* Pixels as uint16_t in RGB565, natural order. With LCD_DMA (1 or 2: the VOP's mode, see
 * lcd_jd9853.c) the transfer is started and runs on: the pixels must stay as they are until
 * the next call of any lcd_ function returns or lcd_sync() does. Without it, or when a size
 * does not suit the DMA, the CPU writes them before the call returns. */
#ifndef LCD_DMA
#define LCD_DMA 0
#endif
#define LCD_ROWS_MAX 32
void lcd_blit(int x, int y, int w, int h, const uint16_t *px);             /* px 4-byte aligned */
void lcd_blit_rows(int x, int y, int w, const uint16_t *const *rows, int h); /* h rows of w, by pointer */
void lcd_sync(void);                                /* the transfer in flight is done */
extern int lcd_dma_mode;        /* 0: the CPU writes each byte (also after a DMA failure) */
extern int lcd_lost;            /* the DMA failed: redraw the screen in full, then clear this */
struct lcd_dma_stats {
    uint32_t xfers, bytes, wait_us, wait_max, fails, fail_regs[4];
    const char *fail_why;
};
extern struct lcd_dma_stats lcd_dma;

#endif
