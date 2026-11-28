/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The pages for the player's keys: the screen, the two bars, the stack of pages, and the
 * drawing they share (pad.h). Everything is painted by one object in its draw event, strip by
 * strip: nothing here may read the library or the card while painting. */
#include "pad.h"
#include "app.h"
#include "bt_link.h"
#include "btui.h"
#include "lcd.h"
#include "lv_port.h"

#define DEPTH 6
#define EDGE  (lcd_corner_inset(13) + 14) /* the top bar's first and last column, clear of the bezel's corners */

static lv_obj_t *scr, *canvas, *keys;
static const struct pad_page *stack[DEPTH];
static int depth;
static char msg[48];
static lv_timer_t *msg_timer;
static char play_title[64];
static int play_state, batt_pct = -1, batt_charging;
void (*pad_on_start)(void);
static void (*also[3])(void);

/* ---- drawing ---- */
void pad_fill(lv_layer_t *l, int x, int y, int w, int h, uint32_t colour, int radius)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(colour);
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_draw_rect(l, &d, &a);
}

void pad_frame(lv_layer_t *l, int x, int y, int w, int h, uint32_t colour, int radius, int width)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = lv_color_hex(colour);
    d.border_opa = LV_OPA_COVER;
    d.border_width = width;
    d.radius = radius;
    lv_draw_rect(l, &d, &a);
}

void pad_line(lv_layer_t *l, int x1, int y1, int x2, int y2, int width, uint32_t colour)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    d.color = lv_color_hex(colour);
    d.width = width;
    d.round_start = d.round_end = 1;
    lv_draw_line(l, &d);
}

/* What two areas share; 0 when nothing (LVGL keeps its own function for this private) */
static int meet(lv_area_t *r, const lv_area_t *a, const lv_area_t *b)
{
    r->x1 = a->x1 > b->x1 ? a->x1 : b->x1;
    r->y1 = a->y1 > b->y1 ? a->y1 : b->y1;
    r->x2 = a->x2 < b->x2 ? a->x2 : b->x2;
    r->y2 = a->y2 < b->y2 ? a->y2 : b->y2;
    return r->x1 <= r->x2 && r->y1 <= r->y2;
}

void pad_text(lv_layer_t *l, const lv_font_t *f, uint32_t colour, int x, int y, int w, const char *s, int align)
{
    lv_draw_label_dsc_t t;
    lv_area_t box = { x, y, x + w - 1, y + lv_font_get_line_height(f) - 1 }, saved = l->_clip_area, clip;
    if (!s || !s[0] || w <= 0 || !meet(&clip, &saved, &box))
        return;
    lv_draw_label_dsc_init(&t);
    t.font = f;
    t.color = lv_color_hex(colour);
    t.text = s;
    t.text_local = 1;                           /* (the caller's buffer may be gone when it is drawn) */
    t.align = (lv_text_align_t)align;
    t.flag = LV_TEXT_FLAG_EXPAND;               /* one line: never wrapped below the box */
    l->_clip_area = clip;
    lv_draw_label(l, &t, &box);
    l->_clip_area = saved;
}

int pad_text_width(const lv_font_t *f, const char *s)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
    return sz.x;
}

/* The bytes of the UTF-8 character at s (1 to 4; 1 for a byte that starts none) and its code */
static uint32_t utf8_next(const char *s, uint32_t *cp)
{
    const uint8_t *p = (const uint8_t *)s;
    uint32_t n = p[0] < 0x80 ? 1 : (p[0] & 0xe0) == 0xc0 ? 2 : (p[0] & 0xf0) == 0xe0 ? 3 : (p[0] & 0xf8) == 0xf0 ? 4 : 1;
    uint32_t c = n == 1 ? p[0] : p[0] & (0xffu >> (n + 1));
    for (uint32_t i = 1; i < n; i++) {
        if ((p[i] & 0xc0) != 0x80) {
            *cp = p[0];
            return 1;
        }
        c = c << 6 | (p[i] & 0x3f);
    }
    *cp = c;
    return n;
}

void pad_fit(char *out, uint32_t max, const char *s, const lv_font_t *f, int w)
{
    uint32_t n = 0, cut = 0, cp;
    int x = 0, dots = 3 * lv_font_get_glyph_width(f, '.', 0), fits = 1;
    if (!max)
        return;
    while (s[n]) {
        uint32_t k = utf8_next(s + n, &cp);
        x += lv_font_get_glyph_width(f, cp, 0);
        if (x > w) {
            fits = 0;
            break;
        }
        if (x + dots <= w)
            cut = n + k;                        /* up to here there is room for the dots too */
        n += k;
    }
    if (fits)
        cut = n;
    if (cut > max - 4)
        cut = max - 4;                          /* (a cut inside a character: the fonts draw nothing for it) */
    for (uint32_t i = 0; i < cut; i++)
        out[i] = s[i];
    while (cut && out[cut - 1] == ' ')
        cut--;
    if (!fits && max >= 4) {
        out[cut++] = '.';
        out[cut++] = '.';
        out[cut++] = '.';
    }
    out[cut] = 0;
}

void pad_badge(lv_layer_t *l, int x, int y, const char *letter, uint32_t bg, uint32_t fg)
{
    pad_fill(l, x, y, PAD_BADGE, PAD_BADGE, bg, LV_RADIUS_CIRCLE);
    pad_text(l, &ap30_font_14, fg, x, y + (PAD_BADGE - lv_font_get_line_height(&ap30_font_14)) / 2, PAD_BADGE, letter, LV_TEXT_ALIGN_CENTER);
}

void pad_pill(lv_layer_t *l, int x, int cy, uint32_t colour)
{
    pad_line(l, x + 4, cy + 4, x + 17, cy - 4, 8, colour);
}

/* The keys' pictures are 24 x 16 dots set by hand, a bit a dot, the leftmost dot the lowest bit:
 * at this size (a dot is a seventh of a millimetre) drawn lines and curves blur into nothing. */
static const uint32_t dots[7][16] = {
    { 0x000030, 0x0000f0, 0x0003f0, 0x000ff0, 0x003ff0, 0x00fff0, 0x03fff0, 0x0ffff0, 0x0ffff0, 0x03fff0, 0x00fff0, 0x003ff0, 0x000ff0, 0x0003f0, 0x0000f0, 0x000030 },   /* play */
    { 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0, 0x07c3e0 },   /* pause */
    { 0x0f03c0, 0x1f87e0, 0x3fcff0, 0x3ffff0, 0x3ffff0, 0x3ffff0, 0x3ffff0, 0x3ffff0, 0x1fffe0, 0x0fffc0, 0x07ff80, 0x03ff00, 0x01fe00, 0x00fc00, 0x007800, 0x003000 },   /* heart */
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x030000, 0x0f0000, 0x3f0000, 0xffffff, 0xffffff, 0x3f0000, 0x0f0000, 0x030000, 0x000000, 0x000000, 0x000000, 0x000000 },   /* in order */
    { 0x0c0000, 0x3c0000, 0xff007f, 0xff81ff, 0x3dc380, 0x0ce700, 0x007e00, 0x003c00, 0x003c00, 0x007e00, 0x0ce700, 0x3dc380, 0xff81ff, 0xff007f, 0x3c0000, 0x0c0000 },   /* shuffle */
    { 0x0c0000, 0x3c0000, 0xfffffe, 0xffffff, 0x3c0003, 0x0c0003, 0x000003, 0x000003, 0xc00000, 0xc00000, 0xc00030, 0xc0003c, 0xffffff, 0x7fffff, 0x00003c, 0x000030 },   /* repeat */
    { 0x0c0000, 0x3c0000, 0xfffffe, 0xffffff, 0x3c0003, 0x0c1803, 0x001c03, 0x001803, 0xc01800, 0xc01800, 0xc01830, 0xc0003c, 0xffffff, 0x7fffff, 0x00003c, 0x000030 },   /* repeat one */
};

void pad_icon(lv_layer_t *l, int c, int x, int cy, uint32_t colour)
{
    static const uint8_t which[9] = { 0, 0, 1, 2, 2, 3, 4, 5, 6 };
    if (c >= 1 && c <= 8) {
        const uint32_t *d = dots[which[c]];
        for (int r = 0; r < 16; r++)
            for (int i = 0; i < PAD_ICON_W; i++)
                if (d[r] >> i & 1) {            /* a run of dots is one rectangle */
                    int j = i;
                    while (j < PAD_ICON_W - 1 && d[r] >> (j + 1) & 1)
                        j++;
                    pad_fill(l, x + i, cy - 8 + r, j - i + 1, 1, colour, 0);
                    i = j;
                }
    } else if (c == 11) {                       /* a bug: body, head, six legs */
        pad_fill(l, x + 3, cy - 3, 8, 10, colour, LV_RADIUS_CIRCLE);
        pad_fill(l, x + 5, cy - 7, 4, 4, colour, LV_RADIUS_CIRCLE);
        for (int k = -1; k <= 1; k++) {
            pad_line(l, x, cy + 2 + k * 3, x + 3, cy + 2 + k * 3, 1, colour);
            pad_line(l, x + 10, cy + 2 + k * 3, x + 13, cy + 2 + k * 3, 1, colour);
        }
    }
}

/* ---- the bars ---- */
void pad_paint_top(lv_layer_t *l, const char *left)
{
    char s[64], v[8];
    int x = EDGE, right = LCD_W - EDGE;
    const struct bt_status *bt = app_bt ? bt_get() : 0;

    pad_fill(l, 0, 0, LCD_W, PAD_BAR, P_BAR, 0);
    /* from the right: the battery, the volume, the Bluetooth mark */
    if (batt_pct >= 0) {
        int bx = right - 18, fill = 13 * batt_pct / 100;
        pad_frame(l, bx, 17, 16, 9, P_DIM, 2, 1);
        pad_fill(l, bx + 16, 20, 2, 3, P_DIM, 0);
        if (fill > 0)
            pad_fill(l, bx + 2, 19, fill > 12 ? 12 : fill, 5, batt_charging ? 0x4cc36a : batt_pct < 15 ? 0xe0503c : P_DIM, 0);
        right = bx - 6;
    }
    lv_snprintf(v, sizeof v, "%d", app_volume);
    right -= pad_text_width(&ap30_font_12, v);
    pad_text(l, &ap30_font_12, P_DIM, right, 13, 30, v, LV_TEXT_ALIGN_LEFT);
    right -= 14;
    pad_fill(l, right, 19, 3, 5, P_DIM, 0);     /* a loudspeaker */
    pad_fill(l, right + 3, 17, 2, 9, P_DIM, 0);
    pad_fill(l, right + 7, 19, 1, 5, P_DIM, 0);
    pad_fill(l, right + 9, 17, 1, 9, P_DIM, 0);
    right -= 6;
    if (bt && bt->state != BT_OFF) {            /* the Bluetooth sign: blue when a device is connected */
        uint32_t c = bt->state == BT_CONNECTED ? P_LINK : P_DIM;
        int cx = right - 5, cy = 21;
        pad_line(l, cx, cy - 6, cx, cy + 6, 1, c);
        pad_line(l, cx, cy - 6, cx + 3, cy - 3, 1, c);
        pad_line(l, cx + 3, cy - 3, cx - 3, cy + 3, 1, c);
        pad_line(l, cx, cy + 6, cx + 3, cy + 3, 1, c);
        pad_line(l, cx + 3, cy + 3, cx - 3, cy - 3, 1, c);
        right = cx - 9;
    }
    if (left) {
        pad_text(l, &ap30_font_12, P_DIM, x, 13, right - x, left, LV_TEXT_ALIGN_LEFT);
        return;
    }
    /* from the left: Start's mark and what plays */
    pad_pill(l, x, 21, play_state ? P_START : P_KEY);
    x += 27;
    if (!play_state)
        pad_text(l, &ap30_font_12, P_DIM, x, 13, right - x, "Nothing playing", LV_TEXT_ALIGN_LEFT);
    else {
        pad_fit(s, sizeof s, play_title, &ap30_font_12, right - x);
        pad_text(l, &ap30_font_12, play_state == 1 ? P_TEXT : P_DIM, x, 13, right - x, s, LV_TEXT_ALIGN_LEFT);
    }
}

/* One key's mark and its word, or only their width (l = 0); the place after it */
static int hint(lv_layer_t *l, int x, int cy, int what, const char *word, int gap)
{
    if (!word)
        return x;
    if (l && (what == 'A' || what == 'B'))
        pad_badge(l, x, cy - PAD_BADGE / 2, what == 'A' ? "A" : "B", what == 'A' ? P_ACCENT : P_KEY, what == 'A' ? P_ON_ACC : P_TEXT);
    else if (l)
        pad_pill(l, x, cy, what == 'S' ? P_SELECT : P_START);
    x += what == 'S' || what == 'T' ? 27 : PAD_BADGE + 5;
    if ((uint8_t)word[0] < 0x20) {              /* a picture says it */
        if (l)
            pad_icon(l, word[0], x, cy, word[0] == 4 ? P_ACCENT : word[0] == 3 ? P_START : P_TEXT);
        return x + PAD_ICON_W + gap;
    }
    if (l)
        pad_text(l, &ap30_font_14, P_TEXT, x, cy - lv_font_get_line_height(&ap30_font_14) / 2, 160, word, LV_TEXT_ALIGN_LEFT);
    return x + pad_text_width(&ap30_font_14, word) + gap;
}

/* The bottom bar: A, B, Select and Start with what each does here, and nothing for the cross
 * (a page shows by itself where the cross moves). The bezel's corners leave less room the lower
 * a row is: the row is placed, then what is on it is made to fit, without "B Back" when it must
 * (B is back on every page), and spread over the room there is. */
void pad_paint_keys(lv_layer_t *l, const struct pad_hints *hints, const char *message)
{
    struct pad_hints h = *hints;
    int cy = PAD_BOTTOM + 16, x0, room, gap = 10, x = 0, n, spare;

    pad_fill(l, 0, PAD_BOTTOM, LCD_W, PAD_BAR, P_BAR, 0);
    if (message && message[0]) {
        pad_text(l, &ap30_font_14, P_TEXT, EDGE, cy - lv_font_get_line_height(&ap30_font_14) / 2, LCD_W - 2 * EDGE, message,
                 LV_TEXT_ALIGN_CENTER);
        return;
    }
    x0 = lcd_corner_inset(LCD_H - 1 - (cy + PAD_BADGE / 2)) + 2;        /* (the marks' lowest row decides) */
    room = LCD_W - 2 * x0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass && h.b && !lv_strcmp(h.b, "Back"))
            h.b = 0;
        x = hint(0, 0, cy, 'A', h.a, gap);
        x = hint(0, x, cy, 'B', h.b, gap);
        x = hint(0, x, cy, 'S', h.select, gap);
        x = hint(0, x, cy, 'T', h.start, gap);
        if (x - gap <= room)
            break;
    }
    n = !!h.a + !!h.b + !!h.select + !!h.start;
    spare = room - (x - gap);
    if (n > 1 && spare > 0) {
        int more = spare / (n - 1);
        more = more > 26 ? 26 : more;
        gap += more;
        spare -= more * (n - 1);
    }
    if (spare > 0)
        x0 += spare / 2;
    x0 = hint(l, x0, cy, 'A', h.a, gap);
    x0 = hint(l, x0, cy, 'B', h.b, gap);
    x0 = hint(l, x0, cy, 'S', h.select, gap);
    hint(l, x0, cy, 'T', h.start, gap);
}

static void paint(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t *c = &l->_clip_area;
    if (c->y1 < PAD_TOP)
        pad_paint_top(l, 0);
    if (c->y2 >= PAD_TOP && c->y1 < PAD_BOTTOM && depth && stack[depth - 1]->paint)
        stack[depth - 1]->paint(l);
    if (c->y2 >= PAD_BOTTOM) {
        struct pad_hints h = { 0, 0, 0, 0 };
        if (depth && stack[depth - 1]->hints)
            stack[depth - 1]->hints(&h);
        pad_paint_keys(l, &h, msg);
    }
}

static void on_key(lv_event_t *e)
{
    uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_HOME) {                   /* Start: to what plays, from every page */
        if (pad_on_start)
            pad_on_start();
        return;
    }
    if (depth && stack[depth - 1]->key && stack[depth - 1]->key(key))
        return;
    if (key == LV_KEY_ESC)
        pad_pop();
}

/* ---- the pages ---- */
void pad_init(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(P_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    canvas = lv_obj_create(scr);
    lv_obj_remove_style_all(canvas);
    lv_obj_set_pos(canvas, 0, 0);
    lv_obj_set_size(canvas, LCD_W, LCD_H);
    lv_obj_add_event_cb(canvas, paint, LV_EVENT_DRAW_MAIN, NULL);
    keys = lv_obj_create(scr);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, 0, 0);
    lv_obj_add_event_cb(keys, on_key, LV_EVENT_KEY, NULL);
    lv_group_add_obj(lv_group_get_default(), keys);
}

void pad_on_change(void (*fn)(void))
{
    for (unsigned i = 0; i < sizeof also / sizeof also[0]; i++)
        if (!also[i] || also[i] == fn) {
            also[i] = fn;
            return;
        }
}

void pad_redraw(void)
{
    if (canvas)
        lv_obj_invalidate(canvas);
    for (unsigned i = 0; i < sizeof also / sizeof also[0]; i++)
        if (also[i])
            also[i]();
}

int pad_push(const struct pad_page *p)
{
    if (depth == DEPTH)
        return -1;
    stack[depth++] = p;
    pad_redraw();
    return 0;
}

void pad_pop(void)
{
    if (depth <= 1)
        return;
    depth--;
    if (stack[depth - 1]->shown)
        stack[depth - 1]->shown();
    pad_redraw();
}

void pad_show(void)
{
    if (!scr)
        return;
    lv_screen_load(scr);
    lv_group_focus_obj(keys);
    if (depth && stack[depth - 1]->shown)
        stack[depth - 1]->shown();
    pad_redraw();
}

const struct pad_page *pad_top(void)
{
    return depth ? stack[depth - 1] : 0;
}

int pad_visible(void)
{
    return scr && lv_screen_active() == scr;
}

static void msg_done(lv_timer_t *t)
{
    (void)t;
    msg_timer = 0;
    msg[0] = 0;
    pad_redraw();
}

void pad_message(const char *text)
{
    lv_snprintf(msg, sizeof msg, "%s", text);
    if (msg_timer)
        lv_timer_delete(msg_timer);
    msg_timer = lv_timer_create(msg_done, 1500, NULL);
    lv_timer_set_repeat_count(msg_timer, 1);
    pad_redraw();
}

void pad_playing(const char *title, int state)
{
    if (state == play_state && !lv_strcmp(title, play_title))
        return;
    lv_snprintf(play_title, sizeof play_title, "%s", title);
    play_state = state;
    pad_redraw();
}

void pad_battery(unsigned millivolts, int charging)
{
    int p = millivolts <= 3300 ? 0 : millivolts >= 4150 ? 100 : (int)((millivolts - 3300) * 100 / 850);
    p = p / 5 * 5;
    if (p == batt_pct && charging == batt_charging)
        return;
    batt_pct = p;
    batt_charging = charging;
    pad_redraw();
}

int pad_step(uint32_t *sel, uint32_t n, int dir)
{
    uint32_t to;
    if (n < 2)
        return 0;
    if (dir < 0)
        to = *sel ? *sel - 1 : lv_port_key_repeat() ? 0 : n - 1;
    else
        to = *sel + 1 < n ? *sel + 1 : lv_port_key_repeat() ? n - 1 : 0;
    if (to == *sel)
        return 0;
    *sel = to;
    return 1;
}

/* A key's word as text: a picture by its name, nothing as "-" */
const char *pad_word(const char *w)
{
    static const char *const icon[] = { "", "(play)", "(pause)", "(heart)", "(heart on)", "(in order)", "(shuffle)", "(repeat)",
                                        "(repeat one)", "", "", "(bug)" };
    return !w ? "-" : (uint8_t)w[0] < 12 ? icon[(uint8_t)w[0]] : w;
}

void pad_describe(char *out, uint32_t max)
{
    struct pad_hints h = { 0, 0, 0, 0 };
    uint32_t n;
    if (!depth) {
        lv_snprintf(out, max, "pad: no page");
        return;
    }
    if (stack[depth - 1]->hints)
        stack[depth - 1]->hints(&h);
    n = (uint32_t)lv_snprintf(out, max, "pad %s%s | top: %s%s, volume %d | keys: A=%s B=%s SELECT=%s | ", stack[depth - 1]->name,
                              pad_visible() ? "" : " (hidden)", play_state ? play_state == 1 ? "> " : "|| " : "", play_state ? play_title : "nothing",
                              app_volume, pad_word(h.a), pad_word(h.b), pad_word(h.select));
    if (msg[0] && n < max)
        n += (uint32_t)lv_snprintf(out + n, max - n, "message: %s | ", msg);
    if (stack[depth - 1]->describe && n < max)
        stack[depth - 1]->describe(out + n, max - n);
}
