/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The key ladder's bands (board_ap30.h): no hardware access, shared with the simulator */
#include "board_ap30.h"

/* (Select is the left one of the two small keys and reads 442 to 559, Start the right one, 560
 * to 679: the user's hands, 2026-11-22. The first table had them the other way round.) */
int key_ladder(unsigned v)
{
    static const struct { uint16_t lo, hi; uint8_t key; } band[] = {
        { 0, 69, KEY_RIGHT }, { 100, 183, KEY_UP }, { 200, 309, KEY_LEFT }, { 320, 429, KEY_DOWN },
        { 442, 559, KEY_SELECT }, { 560, 679, KEY_START }, { 700, 849, KEY_B },
        { 850, 949, KEY_A }, { 950, 1023, KEY_NONE },
    };
    for (unsigned i = 0; i < sizeof band / sizeof band[0]; i++)
        if (v >= band[i].lo && v <= band[i].hi)
            return band[i].key;
    return KEY_GAP;
}

const char *key_name(int key)
{
    static const char *const n[] = { "-", "RIGHT", "UP", "LEFT", "DOWN", "START", "SELECT", "B", "A", "gap" };
    return n[key];
}
