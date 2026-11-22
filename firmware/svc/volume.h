/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The volume the user sets (0 to 100) as the DAC's attenuation, for the player and the games */
#ifndef VOLUME_H
#define VOLUME_H

/* Half dB of attenuation, 0xff = mute: the stock firmware's mapping (DAC_SetVolume,
 * 0x0306242E): n = v * 6 / 5; 122 - n, with four softer steps at the bottom */
static inline int volume_att(int v)
{
    static const unsigned char low[5] = { 0xff, 200, 177, 157, 137 };
    v = v > 100 ? 100 : v;
    int n = v * 6 / 5;
    if (v <= 0)
        return 0xff;
    return n <= 4 ? low[n] : 122 - n;
}

#endif
