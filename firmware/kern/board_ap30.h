/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* HIDIZS AP30 board: pins and analogue channels.
 * Every line comes from the static analysis of the stock firmware V1.7.8
 * (docs/research/ap30-pinmap.md); "proven" is added here only after a device test. */
#ifndef BOARD_AP30_H
#define BOARD_AP30_H

#include <stdint.h>

/* (bank, pin) */
#define PIN_POWER_HOLD   2, 6   /* out, 1 keeps the player on        (stock 0x03062A36) */
#define PIN_WHEEL_PUSH   2, 5   /* in, 1 = pressed (proven) */
#define PIN_WHEEL_A      2, 0   /* in; on an edge of A: A == B clockwise, A != B counter-clockwise (proven) */
#define PIN_WHEEL_B      2, 9   /* in */
#define PIN_BACKLIGHT    2, 4   /* out, or PWM0 channel 0 (function 1) */
#define PIN_LCD_RESET    2, 15  /* out, active low                   (stock 0x03081094) */
#define PIN_CHARGING     2, 3   /* in, 0 = charging */
#define PIN_SD_DETECT    0, 11  /* in, 0 = card present */
#define PIN_JACK_A       2, 8   /* in, no pad pull (svc/dac_ap30.c); stock shows headphones when either reads 1 */
#define PIN_JACK_B       0, 13
#define PIN_BT_POWER     2, 7   /* out, 1 = module on */

#define ADC_BATTERY      0      /* mV = raw * 5000 / 1024 */
#define ADC_KEYS         1

/* Key ladder on ADC_KEYS, raw 10-bit. Bands from the stock firmware (0x03062CCC); the key of
 * each band and its resting value were measured on the device on 2026-11-20 (hello "keys1"):
 * Right 0, Up 122, Left 244, Down 369, Start 492, Select 616, B 740, A 864, none 1023.
 * One ladder: two keys held together read as one of them (A+B read as B; other pairs are
 * still to be measured). */
enum {
    KEY_NONE, KEY_RIGHT, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_START, KEY_SELECT, KEY_B, KEY_A,
    KEY_GAP,                    /* between two bands: a key on its way down or up */
};
int key_ladder(unsigned raw);
/* A key just pressed (KEY_*, or the wheel push as KEY_PUSH), once per press; KEY_NONE else.
 * Call often: it debounces over 30 ms. */
#define KEY_PUSH 20
int key_pressed(void);
/* Wheel steps since the last call: positive clockwise */
int wheel_steps(void);
const char *key_name(int key);

void iomux(int bank, int pin, int func);
void gpio_dir(int bank, int pin, int out);
void gpio_pull(int bank, int pin, int on);
void gpio_set(int bank, int pin, int val);
int gpio_get(int bank, int pin);
uint32_t gpio_port(int bank);                   /* the pins as read */
uint32_t gpio_ddr(int bank);
void clk_gate(int n, int on);
void soft_reset(int n, int on);

extern uint32_t cpu_hz;
extern int clock_core_a_wait;   /* set to 1 before clock_fast() for one more response cycle of core A's
                                 * RAMs at 200 MHz (slower; the default is without) */
void clock_crystal(void);       /* core and buses on the 24 MHz crystal, dividers at 1 */
int clock_fast(void);           /* PLL 400 MHz, core 200 MHz, PCLK 50 MHz; 1 = running fast */
void clock_fast_ok(void);       /* clears the marker of the 200 MHz attempt */
void timer24_init(void);        /* TIMER1 free running on the 24 MHz crystal */
uint32_t timer24(void);
uint32_t clock_measure(uint32_t ms);    /* core Hz against the crystal */
void timer_init(void);          /* SysTick: 1 ms */
uint32_t ticks(void);           /* microseconds */
uint32_t millis(void);
void udelay(uint32_t us);
void mdelay(uint32_t ms);
void wdt_kick(void);           /* harmless while the watchdog is not armed */

unsigned adc_read(int ch);
int vbus(void);
unsigned battery_mv(void);

/* Core B's memories (HIGHRAM0 0x01000000, 128 KiB; HIGHRAM1 0x01020000, 256 KiB) powered and
 * out of reset, core B itself held in reset: core A may use them as work memory */
void highram_on(void);

void power_hold(int on);
void reboot(void);
void reboot_loader_usb(void);   /* the loader's Rockusb mode at the next start */

void SysTick_Handler(void);
extern void (*tick_hook)(void); /* called every millisecond from the SysTick interrupt, when set */
void fault_report(const uint32_t *frame, uint32_t exc);

#endif
