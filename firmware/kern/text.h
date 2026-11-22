/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Small built-in text: printable ASCII of Fusion Pixel 12 px, 16 rows per line */
#ifndef TEXT_H
#define TEXT_H

#include <stdarg.h>
#include <stdint.h>

#define FONT_H 16

struct font_glyph {
    uint8_t adv;
    uint16_t row[FONT_H];       /* bit 15 = leftmost pixel */
};
extern const struct font_glyph font_ascii[95];

/* Draws s at (x, y), clears up to xmax with bg; returns the x after the text */
int text_draw(int x, int y, const char *s, int xmax, uint16_t fg, uint16_t bg);

/* Minimal formatter: %d %u %x %08x %s %c %%. Every number is taken as 32 bits, so the
 * compiler's printf checks (int against uint32_t = long here) are not used. */
int kvsnprintf(char *out, unsigned size, const char *fmt, va_list ap);
int ksnprintf(char *out, unsigned size, const char *fmt, ...);

#endif
