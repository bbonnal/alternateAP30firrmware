/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The equaliser's curves: the presets (first guesses: nobody has heard them yet) and the
 * user's own curve, five bands at fixed places with a gain each. No mathematics here. */
#include "eq.h"

#define B(f, q, g, t) { f, q, g, t }
const struct eq_preset eq_presets[] = {
    { "Off", { 0, { B(0, 0, 0, 0) } } },
    { "Bass", { 2, { B(90, 71, 50, EQ_LOW_SHELF), B(250, 100, -10, EQ_PEAK) } } },
    { "More bass", { 2, { B(100, 71, 80, EQ_LOW_SHELF), B(300, 100, -15, EQ_PEAK) } } },
    { "Treble", { 1, { B(8000, 71, 40, EQ_HIGH_SHELF) } } },
    { "Bass and treble", { 3, { B(90, 71, 45, EQ_LOW_SHELF), B(900, 80, -15, EQ_PEAK), B(8000, 71, 40, EQ_HIGH_SHELF) } } },
    { "Voice", { 3, { B(120, 71, -30, EQ_LOW_SHELF), B(2500, 100, 30, EQ_PEAK), B(9000, 71, -10, EQ_HIGH_SHELF) } } },
    { "Soft", { 2, { B(3500, 90, -25, EQ_PEAK), B(9000, 71, -30, EQ_HIGH_SHELF) } } },
    { "Car", { 3, { B(70, 71, 40, EQ_LOW_SHELF), B(200, 120, -25, EQ_PEAK), B(6000, 71, 25, EQ_HIGH_SHELF) } } },
};
const unsigned eq_preset_count = sizeof eq_presets / sizeof eq_presets[0];

const uint16_t eq_custom_hz[EQ_CUSTOM_BANDS] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };

void eq_custom_curve(const int8_t *gain_db, struct eq_curve *out)
{
    out->n = EQ_CUSTOM_BANDS;
    for (int i = 0; i < EQ_CUSTOM_BANDS; i++) {
        int g = gain_db[i] < -12 ? -12 : gain_db[i] > 12 ? 12 : gain_db[i];
        out->band[i].freq_hz = eq_custom_hz[i];
        out->band[i].q_x100 = i == 0 || i == EQ_CUSTOM_BANDS - 1 ? 71 : 141;   /* (peaks an octave wide) */
        out->band[i].gain_tdb = (int16_t)(g * 10);
        out->band[i].type = i == 0 ? EQ_LOW_SHELF : i == EQ_CUSTOM_BANDS - 1 ? EQ_HIGH_SHELF : EQ_PEAK;
    }
}
