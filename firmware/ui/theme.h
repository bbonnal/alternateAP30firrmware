/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The colours and measures the screens share */
#ifndef UI_THEME_H
#define UI_THEME_H

#include "lcd.h"

#define SCR_W      LCD_W
#define SCR_H      LCD_H
#define BAR_H      24
#define FOOT_H     24
#define BAR_PAD    (lcd_corner_inset(5) + 2)   /* text of the bars: clear of the bezel's corners */

#define C_BG       0x101114
#define C_BAR      0x1b1d22
#define C_TEXT     0xf3f2ee
#define C_DIM      0xa9abb3
#define C_SEL      0xf0902a
#define C_SEL_TEXT 0x15130f

#define STATUS_W 28             /* the room at the right end of a top bar, with its margin */

#endif
