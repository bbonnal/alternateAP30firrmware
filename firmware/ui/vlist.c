/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "vlist.h"
#include "lcd.h"
#include "lvgl.h"
#include "pad.h"
#include "status.h"
#include "theme.h"

#define ROWS       6               /* between the two bars (ui/pad.h's, as on every page) and under
                                   * a line with the list's name and the place in it */
#define ROW_H      24
#define HEAD_H     20
#define LIST_Y     (PAD_TOP + HEAD_H)
#define DEPTH      10

struct level {
    struct vl_source src;
    char title[48];
    uint32_t sel, top;
};

static struct level stack[DEPTH];
static int depth;
static lv_obj_t *letter_box, *letter;
static lv_timer_t *letter_timer;
static lv_obj_t *root, *bar_title, *bar_right, *foot_text, *row[ROWS], *row_main[ROWS], *row_sub[ROWS], *thumb, *empty;
static lv_timer_t *msg_timer;
static lv_obj_t *list_scr, *top_obj, *keys_obj;
static char vl_msg[48];
static int keys_depth;

static void bars(void)
{
    if (top_obj && lv_screen_active() == list_scr) {
        lv_obj_invalidate(top_obj);
        lv_obj_invalidate(keys_obj);
    }
}

static void paint_top(lv_event_t *e)
{
    pad_paint_top(lv_event_get_layer(e), 0);
}

static void paint_keys(lv_event_t *e);
void (*vl_on_key)(uint32_t key);
void (*vl_on_root)(void);

/* The texts of the rows on screen are kept (reading an item of the library costs several reads
 * of the index: about 10 ms on the device), and a row whose item and state did not change is not
 * touched: a step down then reads one item and redraws two rows. */
static struct rowc {
    uint32_t i;
    uint8_t ok;
    char main_[VL_TEXT_MAX], sub[VL_TEXT_MAX];
} rc[ROWS];                             /* item i in rc[i % ROWS] */
static uint32_t shown_i[ROWS];
static int8_t shown_sel[ROWS];          /* -1: the row must be set again */

static void forget(void)                /* the list shown is another one, or its content changed */
{
    for (int r = 0; r < ROWS; r++) {
        rc[r].ok = 0;
        shown_sel[r] = -1;
    }
}

static void refresh(void)
{
    struct level *l = &stack[depth - 1];
    uint32_t n = l->src.count(&l->src);

    if (l->sel >= n)
        l->sel = n ? n - 1 : 0;
    if (l->sel < l->top)
        l->top = l->sel;
    if (l->sel >= l->top + ROWS)
        l->top = l->sel - ROWS + 1;
    if (n <= ROWS)
        l->top = 0;
    else if (l->top > n - ROWS)
        l->top = n - ROWS;

    if (lv_strcmp(lv_label_get_text(bar_title), l->title))
        lv_label_set_text(bar_title, l->title);
    if (n)
        lv_label_set_text_fmt(bar_right, "%u/%u", (unsigned)(l->sel + 1), (unsigned)n);
    else
        lv_label_set_text(bar_right, "");
    for (uint32_t r = 0; r < ROWS; r++) {
        uint32_t i = l->top + r;
        if (i >= n) {
            lv_obj_add_flag(row[r], LV_OBJ_FLAG_HIDDEN);
            shown_sel[r] = -1;
            continue;
        }
        struct rowc *c = &rc[i % ROWS];
        int selected = i == l->sel;
        if (!c->ok || c->i != i) {
            c->main_[0] = c->sub[0] = 0;
            l->src.item(&l->src, i, c->main_, c->sub);
            c->i = i;
            c->ok = 1;
        } else if (shown_sel[r] == selected && shown_i[r] == i) {
            continue;
        }
        shown_i[r] = i;
        shown_sel[r] = (int8_t)selected;
        const char *sub = c->sub;
        lv_obj_remove_flag(row[r], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(row_main[r], c->main_);
        lv_label_set_text(row_sub[r], sub);
        lv_obj_set_style_bg_opa(row[r], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(row_main[r], lv_color_hex(selected ? C_SEL_TEXT : C_TEXT), 0);
        lv_obj_set_style_text_color(row_sub[r], lv_color_hex(selected ? C_SEL_TEXT : C_DIM), 0);
        lv_label_set_long_mode(row_main[r], selected ? LV_LABEL_LONG_MODE_SCROLL_CIRCULAR : LV_LABEL_LONG_MODE_CLIP);
        /* the right text takes what it needs, up to a third; the main text gets the rest */
        lv_obj_update_layout(row_sub[r]);
        int sw = sub[0] ? lv_obj_get_width(row_sub[r]) : 0;
        lv_obj_set_width(row_main[r], SCR_W - 8 - 6 - (sw ? sw + 8 : 0));
    }
    if (n > ROWS) {
        int track = ROWS * ROW_H - 12, h = track * ROWS / (int)n;
        if (h < 10)
            h = 10;
        lv_obj_remove_flag(thumb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(thumb, 3, h);
        lv_obj_set_pos(thumb, SCR_W - 4, LIST_Y + 6 + (int)((uint64_t)(track - h) * l->top / (n - ROWS)));
    } else {
        lv_obj_add_flag(thumb, LV_OBJ_FLAG_HIDDEN);
    }
    if (n)
        lv_obj_add_flag(empty, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(empty, LV_OBJ_FLAG_HIDDEN);
    if (depth != keys_depth) {                  /* another list: its keys may differ */
        keys_depth = depth;
        bars();
    }
}

static void move(int d)
{
    struct level *l = &stack[depth - 1];
    uint32_t n = l->src.count(&l->src);
    if (!n)
        return;
    if (d == 1 || d == -1)                      /* round on a fresh press, not while held (ui/pad.h) */
        pad_step(&l->sel, n, d);
    else if (d < 0)
        l->sel = l->sel >= (uint32_t)-d ? l->sel - (uint32_t)-d : 0;
    else
        l->sel = l->sel + (uint32_t)d < n ? l->sel + (uint32_t)d : n - 1;
    refresh();
}

static void letter_done(lv_timer_t *t)
{
    (void)t;
    letter_timer = NULL;
    lv_obj_add_flag(letter_box, LV_OBJ_FLAG_HIDDEN);
}

/* Left / Right in a list with sections: the start of the next one, or of this one and then of
 * the one before; the initial is shown large for a moment. The sections never go down along the
 * list, so their borders are found by halving. */
static void jump(int d)
{
    struct level *l = &stack[depth - 1];
    uint32_t n = l->src.count(&l->src), lo, hi, want;
    if (!n)
        return;
    if (d > 0) {                                /* the first item of a later section */
        want = l->src.section(&l->src, l->sel);
        lo = l->sel + 1;
        hi = n;
        while (lo < hi) {
            uint32_t m = lo + (hi - lo) / 2;
            if (l->src.section(&l->src, m) > want)
                hi = m;
            else
                lo = m + 1;
        }
        if (lo >= n)
            lo = n - 1;
    } else {                                    /* the first item of the section of the one before */
        want = l->src.section(&l->src, l->sel ? l->sel - 1 : 0);
        lo = 0;
        hi = l->sel;
        while (lo < hi) {
            uint32_t m = lo + (hi - lo) / 2;
            if (l->src.section(&l->src, m) >= want)
                hi = m;
            else
                lo = m + 1;
        }
    }
    l->sel = lo;
    l->top = lo;                                /* the section starts at the top of the screen */
    refresh();

    uint32_t c = l->src.section(&l->src, l->sel);
    char t[8] = "#";
    if (c >= 'a' && c <= 'z') {
        t[0] = (char)(c - 32);
    } else if (c >= 0x80 && c < 0x800) {        /* another alphabet: the character itself */
        t[0] = (char)(0xc0 | c >> 6);
        t[1] = (char)(0x80 | (c & 0x3f));
        t[2] = 0;
    } else if (c >= 0x800) {
        t[0] = '.';
        t[1] = '.';
        t[2] = 0;
    }
    lv_label_set_text(letter, t);
    lv_obj_remove_flag(letter_box, LV_OBJ_FLAG_HIDDEN);
    if (letter_timer)
        lv_timer_delete(letter_timer);
    letter_timer = lv_timer_create(letter_done, 700, NULL);
    lv_timer_set_repeat_count(letter_timer, 1);
}

static void on_key(lv_event_t *e)
{
    struct level *l = &stack[depth - 1];
    uint32_t key = lv_event_get_key(e);

    switch (key) {
    case LV_KEY_UP:
        move(-1);
        break;
    case LV_KEY_DOWN:
        move(1);
        break;
    case LV_KEY_LEFT:                   /* a page up, or a section */
        if (l->src.section)
            jump(-1);
        else
            move(-ROWS);
        break;
    case LV_KEY_RIGHT:                  /* a page down, or a section */
        if (l->src.section)
            jump(1);
        else
            move(ROWS);
        break;
    case LV_KEY_ENTER:
        if (l->src.open && l->src.count(&l->src))
            l->src.open(&l->src, l->sel);
        break;
    case LV_KEY_ESC:
        vl_pop();
        if (depth == 1 && vl_on_root)
            vl_on_root();
        break;
    default:
        if (vl_on_key)
            vl_on_key(key);
        break;
    }
}

void vl_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    list_scr = scr;
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* the top bar, painted (what plays, Bluetooth, the volume, the battery) */
    top_obj = lv_obj_create(scr);
    lv_obj_remove_style_all(top_obj);
    lv_obj_set_size(top_obj, SCR_W, PAD_BAR);
    lv_obj_add_event_cb(top_obj, paint_top, LV_EVENT_DRAW_MAIN, NULL);
    /* under it: the list's name, and the place in it */
    bar_title = lv_label_create(scr);
    lv_obj_set_style_text_color(bar_title, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_text_font(bar_title, &ap30_font_12, 0);
    lv_label_set_long_mode(bar_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(bar_title, SCR_W - 28 - 80);
    lv_obj_set_height(bar_title, lv_font_get_line_height(&ap30_font_12));      /* one line: a long title ends in dots */
    lv_obj_set_pos(bar_title, 14, PAD_TOP + 2);
    bar_right = lv_label_create(scr);
    lv_obj_set_style_text_color(bar_right, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_text_font(bar_right, &ap30_font_12, 0);
    lv_obj_set_width(bar_right, 76);
    lv_obj_set_style_text_align(bar_right, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(bar_right, SCR_W - 14 - 76, PAD_TOP + 2);

    /* the bottom bar, painted (the keys, or a message); its label, drawn in no colour, says as
     * text what it showed before: the simulator's tests read it */
    keys_obj = lv_obj_create(scr);
    lv_obj_remove_style_all(keys_obj);
    lv_obj_set_size(keys_obj, SCR_W, PAD_BAR);
    lv_obj_set_pos(keys_obj, 0, PAD_BOTTOM);
    lv_obj_add_event_cb(keys_obj, paint_keys, LV_EVENT_DRAW_MAIN, NULL);
    foot_text = lv_label_create(keys_obj);
    lv_obj_set_style_text_opa(foot_text, LV_OPA_TRANSP, 0);
    lv_label_set_long_mode(foot_text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(foot_text, SCR_W - 2 * BAR_PAD);
    lv_obj_set_style_text_font(foot_text, &ap30_font_12, 0);
    lv_obj_set_height(foot_text, lv_font_get_line_height(&ap30_font_12));
    lv_obj_align(foot_text, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(foot_text, "");
    pad_on_change(bars);

    for (int r = 0; r < ROWS; r++) {
        row[r] = lv_obj_create(scr);
        lv_obj_remove_style_all(row[r]);
        lv_obj_set_size(row[r], SCR_W - 4, ROW_H);
        lv_obj_set_pos(row[r], 0, LIST_Y + r * ROW_H);
        lv_obj_set_style_bg_color(row[r], lv_color_hex(C_SEL), 0);
        lv_obj_set_style_radius(row[r], 3, 0);
        row_main[r] = lv_label_create(row[r]);
        lv_obj_align(row_main[r], LV_ALIGN_LEFT_MID, 6, 0);
        lv_label_set_long_mode(row_main[r], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_height(row_main[r], lv_font_get_line_height(lv_obj_get_style_text_font(row_main[r], 0)));
        row_sub[r] = lv_label_create(row[r]);
        lv_obj_align(row_sub[r], LV_ALIGN_RIGHT_MID, -6, 0);
    }
    thumb = lv_obj_create(scr);
    lv_obj_remove_style_all(thumb);
    lv_obj_set_style_bg_color(thumb, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_bg_opa(thumb, LV_OPA_COVER, 0);
    empty = lv_label_create(scr);
    lv_label_set_text(empty, "Nothing here");
    lv_obj_set_style_text_color(empty, lv_color_hex(C_DIM), 0);
    lv_obj_align(empty, LV_ALIGN_CENTER, 0, 10);

    /* the initial shown during a jump */
    letter_box = lv_obj_create(scr);
    lv_obj_remove_style_all(letter_box);
    lv_obj_set_size(letter_box, 60, 52);
    lv_obj_center(letter_box);
    lv_obj_set_style_bg_color(letter_box, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(letter_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(letter_box, 8, 0);
    lv_obj_set_style_border_width(letter_box, 2, 0);
    lv_obj_set_style_border_color(letter_box, lv_color_hex(C_SEL), 0);
    letter = lv_label_create(letter_box);
    lv_obj_set_style_text_font(letter, &ap30_font_20, 0);
    lv_obj_set_style_text_color(letter, lv_color_hex(C_TEXT), 0);
    lv_obj_center(letter);
    lv_obj_add_flag(letter_box, LV_OBJ_FLAG_HIDDEN);

    /* one object takes the keys of the whole screen */
    root = lv_obj_create(scr);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 0, 0);
    lv_obj_add_event_cb(root, on_key, LV_EVENT_KEY, NULL);
    lv_group_add_obj(lv_group_get_default(), root);
    lv_group_focus_obj(root);
}

int vl_push(const struct vl_source *s, const char *title)
{
    if (depth >= DEPTH)
        return -1;
    if (letter_box)
        lv_obj_add_flag(letter_box, LV_OBJ_FLAG_HIDDEN);
    struct level *l = &stack[depth++];
    forget();
    l->src = *s;
    l->sel = l->top = 0;
    lv_snprintf(l->title, sizeof l->title, "%s", title ? title : s->title ? s->title : "");
    refresh();
    return 0;
}

void vl_refresh(void)
{
    forget();
    if (depth)
        refresh();
}

void vl_select(uint32_t i)
{
    if (depth) {
        stack[depth - 1].sel = i;
        refresh();
    }
}

void vl_pop(void)
{
    if (depth > 1) {
        depth--;
        forget();
        refresh();
    }
}

static char foot_idle[64];

static void paint_keys(lv_event_t *e)
{
    struct pad_hints h = { "Open", "Back", depth ? stack[depth - 1].src.select : 0, 0 };
    pad_paint_keys(lv_event_get_layer(e), &h, vl_msg);
}

static void msg_done(lv_timer_t *t)
{
    (void)t;
    msg_timer = NULL;
    vl_msg[0] = 0;
    lv_label_set_text(foot_text, foot_idle);
    bars();
}

/* A line in the bottom bar for a moment; then the keys come back */
void vl_message(const char *text)
{
    lv_label_set_text(foot_text, text);
    lv_snprintf(vl_msg, sizeof vl_msg, "%s", text);
    bars();
    if (msg_timer)
        lv_timer_delete(msg_timer);
    msg_timer = lv_timer_create(msg_done, 1500, NULL);
    lv_timer_set_repeat_count(msg_timer, 1);
}

/* What the bottom bar shows when nothing else does (what plays, later) */
void vl_status(const char *text)
{
    lv_snprintf(foot_idle, sizeof foot_idle, "%s", text);
    if (!msg_timer)
        lv_label_set_text(foot_text, foot_idle);
}

/* The keys come back to the lists (another screen had them) */
void vl_focus(void)
{
    lv_screen_load(list_scr);
    lv_group_focus_obj(root);
    forget();
    refresh();
}

const struct vl_source *vl_top(void)
{
    return depth ? &stack[depth - 1].src : 0;
}

int vl_depth(void)
{
    return depth;
}

uint32_t vl_selected(void)
{
    return depth ? stack[depth - 1].sel : 0;
}
