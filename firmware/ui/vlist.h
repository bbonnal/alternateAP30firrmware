/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The list screen: a title bar and a fixed set of rows recycled over a list of any length
 * (the library has thousands of entries; LVGL objects are made for nine). A list is described
 * by a source; lists are stacked as the user goes in, and B goes back. */
#ifndef VLIST_H
#define VLIST_H

#include <stdint.h>

#define VL_TEXT_MAX 128

struct vl_source {
    const char *title;                  /* shown in the bar (copied) */
    uint32_t (*count)(const struct vl_source *s);
    /* fills main (and sub, shown at the right, may stay empty) for item i */
    void (*item)(const struct vl_source *s, uint32_t i, char *main, char *sub);
    /* A or D-pad Right on item i: usually vl_push() of the list below, or an action */
    void (*open)(const struct vl_source *s, uint32_t i);
    uint32_t a, b;                      /* for the source's own use (a list id, its parameter) */
    /* Optional, for a long sorted list: the section of item i (its initial: a folded character,
     * 0 for what comes before the letters), never smaller for a later item. Left and Right then
     * jump from one section to the next instead of a page. */
    uint32_t (*section)(const struct vl_source *s, uint32_t i);
    const char *select;                 /* optional: what Select does here, in the key bar (vl_on_key does it) */
};

void vl_init(void);                     /* builds the screen */
int vl_push(const struct vl_source *s, const char *title);    /* 0, or -1: too deep */
void vl_pop(void);
void vl_refresh(void);                  /* the list shown changed: its rows are read again */
void vl_select(uint32_t i);             /* the list shown: item i selected (the last one if there are fewer) */
void vl_message(const char *text);      /* a line shown in the bottom bar for a moment */
void vl_status(const char *text);       /* what the bottom bar shows otherwise */
extern void (*vl_on_key)(uint32_t key); /* keys the list does not use (Start, Select) */
extern void (*vl_on_root)(void);        /* B brought the lists back to the first one (or was pressed there) */
void vl_focus(void);                    /* shows the lists again and gives them the keys */
int vl_depth(void);
const struct vl_source *vl_top(void);   /* the list shown (a copy of its source), or 0 */
uint32_t vl_selected(void);

#endif
