/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "text.h"
#include "lcd.h"

int text_draw(int x, int y, const char *s, int xmax, uint16_t fg, uint16_t bg)
{
    if (xmax > LCD_W)
        xmax = LCD_W;
    for (; *s; s++) {
        unsigned c = (unsigned char)*s;
        const struct font_glyph *g = &font_ascii[(c < 0x20 || c > 0x7e ? '?' : c) - 0x20];
        int w = g->adv;
        if (x + w > xmax)
            break;
        lcd_window(x, y, x + w - 1, y + FONT_H - 1);
        for (int r = 0; r < FONT_H; r++)
            for (int i = 0; i < w; i++)
                lcd_pixel(g->row[r] & (0x8000u >> i) ? fg : bg);
        x += w;
    }
    if (x < xmax)
        lcd_fill(x, y, xmax - x, FONT_H, bg);
    return x;
}

static void put(char **p, char *end, char c)
{
    if (*p < end)
        *(*p)++ = c;
}

int kvsnprintf(char *out, unsigned size, const char *fmt, va_list ap)
{
    char *p = out, *end = out + (size ? size - 1 : 0);

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(&p, end, *fmt);
            continue;
        }
        int width = 0, zero = 0;
        fmt++;
        if (*fmt == '0')
            zero = 1;
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        char tmp[12];
        int n = 0;
        if (*fmt == 's') {
            const char *s = va_arg(ap, const char *);
            for (s = s ? s : "(null)"; *s; s++)
                put(&p, end, *s);
            continue;
        } else if (*fmt == 'c') {
            put(&p, end, (char)va_arg(ap, int));
            continue;
        } else if (*fmt == '%') {
            put(&p, end, '%');
            continue;
        } else if (*fmt == 'x' || *fmt == 'u' || *fmt == 'd') {
            unsigned v = va_arg(ap, unsigned), base = *fmt == 'x' ? 16 : 10;
            int neg = *fmt == 'd' && (int)v < 0;
            if (neg)
                v = 0u - v;
            do {
                tmp[n++] = "0123456789abcdef"[v % base];
                v /= base;
            } while (v);
            if (neg)
                tmp[n++] = '-';
        } else {
            if (!*fmt)
                break;
            put(&p, end, '?');
            continue;
        }
        for (int i = n; i < width; i++)
            put(&p, end, zero ? '0' : ' ');
        while (n)
            put(&p, end, tmp[--n]);
    }
    if (size)
        *p = 0;
    return (int)(p - out);
}

int ksnprintf(char *out, unsigned size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(out, size, fmt, ap);
    va_end(ap);
    return n;
}
