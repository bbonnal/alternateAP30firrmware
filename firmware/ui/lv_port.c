/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "lv_port.h"
#include "stats.h"
#include "board_ap30.h"
#include "lcd.h"

#define STRIP_LINES 20
#define DMA_LINES 14                    /* (16 until the equaliser and the Bluetooth resume took their RAM) */

lv_indev_t *lv_port_keypad;
/* 1: Up and Down move the focus between the widgets of the group (screens made of plain
 * widgets); 0: they go to the focused widget as arrows (the list screen handles them itself) */
int lv_port_arrows_move_focus;
uint32_t lv_port_flush_us, lv_port_flush_count, lv_port_flush_px;

#if LCD_DMA
/* Two strips: one is sent by the DMA while the next is drawn into the other. Pixels in their
 * natural order (the VOP swaps the halves of each word). A full redraw costs LVGL 0.7 ms a
 * strip whatever its height (measured: 24 strips 26.6 ms, 12 strips 17.9 ms), so they are as
 * high as the player's RAM allows. */
static uint16_t strip[2][LCD_W * DMA_LINES] __attribute__((aligned(4)));
#else
static uint8_t strip[LCD_W * STRIP_LINES * 2];
#endif

/* Without the DMA the strip is in RGB565 with the high byte first, the order of the bus: sent
 * as it is */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    uint32_t t0 = ticks(), n = (uint32_t)lv_area_get_width(a) * (uint32_t)lv_area_get_height(a);
#if LCD_DMA
    lcd_blit(a->x1, a->y1, lv_area_get_width(a), lv_area_get_height(a), (const uint16_t *)(void *)px);
#else
    lcd_window(a->x1, a->y1, a->x2, a->y2);
    lcd_bytes(px, n * 2);
#endif
    lv_port_flush_us += ticks() - t0;
    lv_port_flush_count++;
    lv_port_flush_px += n;
    lv_display_flush_ready(d);
}

static uint32_t key_code(int k)
{
    switch (k) {
    case KEY_UP:     return lv_port_arrows_move_focus ? LV_KEY_PREV : LV_KEY_UP;
    case KEY_DOWN:   return lv_port_arrows_move_focus ? LV_KEY_NEXT : LV_KEY_DOWN;
    case KEY_LEFT:   return LV_KEY_LEFT;
    case KEY_RIGHT:  return LV_KEY_RIGHT;
    case KEY_A:      return LV_KEY_ENTER;
    case KEY_B:      return LV_KEY_ESC;
    case KEY_START:  return LV_KEY_HOME;        /* play/pause: taken before LVGL later */
    case KEY_SELECT: return LV_KEY_END;         /* context menu: idem */
    }
    return 0;
}

/* Keys by script (tests on the device, where nobody presses them): one letter a key, U D L R
 * A B, S Start, E Select, held 60 ms and released 140 ms; '.' waits 200 ms */
const char *lv_port_script;

static int script_key(void)
{
    static uint32_t t0;
    static int started;
    if (!started) {
        started = 1;
        t0 = millis();
    }
    uint32_t at = millis() - t0, i = at / 200;
    const char *p = lv_port_script;
    for (uint32_t k = 0; k < i; k++)
        if (!*p++) {
            lv_port_script = 0;                 /* done: the real keys again */
            return KEY_NONE;
        }
    if (at % 200 >= 60)
        return KEY_NONE;
    switch (*p) {
    case 'U': return KEY_UP;
    case 'D': return KEY_DOWN;
    case 'L': return KEY_LEFT;
    case 'R': return KEY_RIGHT;
    case 'A': return KEY_A;
    case 'B': return KEY_B;
    case 'S': return KEY_START;
    case 'E': return KEY_SELECT;
    }
    return KEY_NONE;
}

/* The key that is down now is not a command (it woke the screen): nothing is reported until
 * the keys have been read free three times in a row */
static int swallow;

void lv_port_key_swallow(void)
{
    swallow = 1;
}

int lv_port_key_down(void)
{
    int k = lv_port_script ? script_key() : key_ladder(adc_read(ADC_KEYS));
    return k != KEY_NONE && k != KEY_GAP;
}

int lv_port_key_now(void)
{
    int k = lv_port_script ? script_key() : key_ladder(adc_read(ADC_KEYS));
    return k == KEY_GAP ? KEY_NONE : k;
}

/* A, B, Select and Start act once, when they go down: held, they repeat nothing (LVGL would
 * send the key again every 100 ms after 400 ms, to whatever has the keys by then: Select's
 * shuffle opened the play screen, and the same Select held made the song a favourite). The
 * arrows repeat while held, but only where they were pressed: when the screen or the object
 * with the keys changes under a held arrow, it goes quiet until it is let go. */
static int once(int k)
{
    return k == KEY_A || k == KEY_B || k == KEY_SELECT || k == KEY_START;
}

static int held = KEY_NONE, given;
static uint32_t held_t;
static lv_obj_t *held_scr, *held_obj;

int lv_port_key_repeat(void)
{
    return held != KEY_NONE && millis() - held_t >= 200;          /* (LVGL repeats after 400 ms) */
}

/* Debounced: a band must be read three times in a row (the callback runs every 10 ms) */
static void keypad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    static int cand = KEY_NONE, stable, cur = KEY_NONE;
    static uint32_t last;
    (void)indev;

#if LCD_DMA
    if (lcd_lost) {                             /* the DMA gave up mid-strip: all of it again */
        lcd_lost = 0;
        lv_obj_invalidate(lv_screen_active());
    }
#endif
    int k = lv_port_script ? script_key() : key_ladder(adc_read(ADC_KEYS));
    if (k == cand) {
        if (stable < 3)
            stable++;
    } else {
        cand = k;
        stable = 0;
    }
    if (stable == 3 && k != KEY_GAP)
        cur = k;
    if (!swallow && cur != KEY_NONE && cur == held) {
        lv_group_t *g = lv_group_get_default();
        if (once(cur) ? given : lv_screen_active() != held_scr || (g && lv_group_get_focused(g) != held_obj))
            swallow = 1;                        /* already given, or not where it was pressed */
    }
    if (swallow) {
        if (stable == 3 && k == KEY_NONE)
            swallow = 0;
        cur = KEY_NONE;
    }
    if (cur != held) {                          /* a new press (or none): where it happens */
        lv_group_t *g = lv_group_get_default();
        if (cur != KEY_NONE)
            stats_count(SN_KEYS);
        held = cur;
        held_t = millis();
        given = 0;
        held_scr = lv_screen_active();
        held_obj = g ? lv_group_get_focused(g) : 0;
    }
    if (cur != KEY_NONE) {
        last = key_code(cur);
        given = 1;
    }
    data->key = last;
    data->state = cur != KEY_NONE && last ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void lv_port_init(void)
{
    lv_init();
    lv_tick_set_cb(millis);

    lv_display_t *d = lv_display_create(LCD_W, LCD_H);
#if LCD_DMA
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip[0], strip[1], sizeof strip[0], LV_DISPLAY_RENDER_MODE_PARTIAL);
#else
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL);
#endif
    lv_display_set_flush_cb(d, flush);

    lv_group_t *g = lv_group_create();
    lv_group_set_default(g);
    lv_port_keypad = lv_indev_create();
    lv_indev_set_type(lv_port_keypad, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(lv_port_keypad, keypad_read);
    lv_indev_set_group(lv_port_keypad, g);
    lv_timer_set_period(lv_indev_get_read_timer(lv_port_keypad), 10);   /* the debounce counts reads */
}
