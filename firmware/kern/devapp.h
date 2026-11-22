/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* What every development image shares: lines of text on the test screen, the fault report,
 * and the end of a run (log to the eMMC, then back to the loader when USB power is there). */
#ifndef DEVAPP_H
#define DEVAPP_H

#include <stdint.h>

#define DEV_WHITE 0xffffu
#define DEV_GREY  0x630cu
#define DEV_RED   0xfa8au
#define DEV_GREEN 0x57eau

void dev_start(const char *title, int fast);    /* power hold, clocks, timers, panel, eMMC */
/* Set before dev_start(): nothing of a development image is shown (no title, no lines, nothing
 * at the end) and the light stays off until the application has drawn its own first picture
 * and calls lcd_backlight(1), or dev_card() does. */
extern int dev_quiet;
/* One plain screen in the player's colours, for an application without the player's pages: a
 * title, a line under it, a bar (permille 0 to 1000; < 0: none) and a second line. The light
 * comes on with the first one. */
void dev_card(const char *title, const char *line, int permille, const char *sub);
void dev_line(int row, uint16_t fg, const char *fmt, ...);
void dev_end(void) __attribute__((noreturn));
/* The same, but off whatever the power: with the cable in the board stays up, so the screen is
 * dark and the next push of the wheel starts the player again */
void dev_off(void) __attribute__((noreturn));
/* Another application of the container, through the shim; the log goes with it */
void dev_chain(const char *app, const char *arg) __attribute__((noreturn));

#endif
