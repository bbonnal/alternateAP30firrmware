/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The bezel's round corners (lcd.h): no hardware access, shared with the simulator */
#include "lcd.h"

int lcd_corner_inset(int d)
{
    if (d < 0 || d >= LCD_CORNER_R)
        return 0;
    int a = LCD_CORNER_R - d, r2 = LCD_CORNER_R * LCD_CORNER_R - a * a, s = 0;
    while ((s + 1) * (s + 1) <= r2)             /* integer square root */
        s++;
    return LCD_CORNER_R - s;
}
