/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The pages made for the player's own keys (the cross, A, B, the two small tilted keys): one
 * screen, one object that paints itself, and pages that are only functions. A page costs no
 * LVGL memory. Every page has the same two bars:
 *   top:    Start's mark and what plays, the Bluetooth mark, the volume, the battery;
 *   bottom: what A, B and the two small keys do on this page, drawn with the keys' own shapes.
 * Start goes to what plays from every page. Select is one thing a page does at once.
 * (Design: the user's, 2026-11-22; the lists not yet redone still use ui/vlist.c.) */
#ifndef UI_PAD_H
#define UI_PAD_H

#include <stdint.h>
#include "lvgl.h"

#define PAD_BAR   37                    /* each bar's height */
#define PAD_TOP   PAD_BAR               /* the page's own part: rows PAD_TOP to PAD_BOTTOM - 1 */
#define PAD_BOTTOM (240 - PAD_BAR)

#define P_BG      0x101114
#define P_BAR     0x1b1d22
#define P_TILE    0x1b1d22
#define P_TEXT    0xf3f2ee
#define P_DIM     0xa9abb3
#define P_ACCENT  0xf0902a
#define P_ON_ACC  0x15130f              /* text on the accent colour */
#define P_KEY     0x3a3d47
#define P_START   0x8e919b
#define P_SELECT  0x555863
#define P_LINK    0x5ba8f5

/* What the keys do on a page, for the bottom bar; 0: the key does nothing there. The cross is
 * not there: a page shows by itself where it moves (the mark, arrows in the accent colour). */
struct pad_hints {
    const char *a, *b, *select, *start;
};
/* A key's word may be a picture instead (pictures before words, wherever one says it): */
#define PAD_I_PLAY     "\x01"
#define PAD_I_PAUSE    "\x02"
#define PAD_I_HEART    "\x03"           /* not a favourite: grey */
#define PAD_I_HEART_ON "\x04"           /* a favourite: in colour */
#define PAD_I_ORDER    "\x05"           /* played in order */
#define PAD_I_SHUFFLE  "\x06"
#define PAD_I_REPEAT   "\x07"
#define PAD_I_REPEAT1  "\x08"
#define PAD_I_BUG      "\x0b"
/* The picture c (the first byte of one of those), 24 x 16 dots, centred on row cy */
#define PAD_ICON_W 24
void pad_icon(lv_layer_t *l, int c, int x, int cy, uint32_t colour);

struct pad_page {
    const char *name;                                   /* for tests */
    void (*paint)(lv_layer_t *l);                       /* rows PAD_TOP to PAD_BOTTOM - 1 */
    int (*key)(uint32_t key);                           /* 1: taken. B not taken: the page before */
    void (*hints)(struct pad_hints *h);
    void (*describe)(char *out, uint32_t max);          /* what it shows, as text (tests) */
    void (*shown)(void);                                /* it is on top again: read what may have changed */
};

void pad_init(void);
int pad_push(const struct pad_page *p);                 /* 0, or -1: too deep */
void pad_pop(void);                                     /* (never the first page) */
void pad_show(void);                                    /* the pages get the screen and the keys */
int pad_visible(void);
const struct pad_page *pad_top(void);                   /* the page on top (0: none) */
void pad_redraw(void);                                  /* the page on top changed */
void pad_message(const char *text);                     /* in the bottom bar for a moment */
/* The top bar: what plays ("" when nothing does), 1 playing or 2 paused; the battery */
void pad_playing(const char *title, int state);
void pad_battery(unsigned millivolts, int charging);
extern void (*pad_on_start)(void);                      /* Start was pressed */
/* The same two bars for a screen that is not one of these pages (the play screen): the top one
 * with 'left' in place of Start's mark and what plays; the bottom one with these keys, or a
 * message. A function given to pad_on_change() is called whenever the bars' content changed. */
void pad_paint_top(lv_layer_t *l, const char *left);
void pad_paint_keys(lv_layer_t *l, const struct pad_hints *h, const char *message);
void pad_on_change(void (*fn)(void));                   /* (three at most) */
void pad_describe(char *out, uint32_t max);             /* the page on top and the bars (tests) */
const char *pad_word(const char *w);                    /* a key's word as text (tests) */
/* The mark in a list of n moved one place (dir -1 or 1): past an end it goes round to the other
 * end on a fresh press, and stops there while the key is held. 1: it moved */
int pad_step(uint32_t *sel, uint32_t n, int dir);

/* ---- drawing, for the pages ---- */
void pad_fill(lv_layer_t *l, int x, int y, int w, int h, uint32_t colour, int radius);
void pad_frame(lv_layer_t *l, int x, int y, int w, int h, uint32_t colour, int radius, int width);
void pad_line(lv_layer_t *l, int x1, int y1, int x2, int y2, int width, uint32_t colour);
/* One line of text in a box w wide, cut at the box. align: LV_TEXT_ALIGN_LEFT / CENTER / RIGHT */
void pad_text(lv_layer_t *l, const lv_font_t *f, uint32_t colour, int x, int y, int w, const char *s, int align);
int pad_text_width(const lv_font_t *f, const char *s);
/* s shortened to fit w, ended by "..." when cut (UTF-8 kept whole) */
void pad_fit(char *out, uint32_t max, const char *s, const lv_font_t *f, int w);
#define PAD_BADGE 19
void pad_badge(lv_layer_t *l, int x, int y, const char *letter, uint32_t bg, uint32_t fg);  /* PAD_BADGE square */
void pad_pill(lv_layer_t *l, int x, int cy, uint32_t colour);                               /* 22 wide */

#endif
