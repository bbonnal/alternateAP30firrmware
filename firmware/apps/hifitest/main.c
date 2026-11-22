/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Second core, first step: each of our codec images loaded from the container into core B's
 * memory, core B released, its runtime's "ready" waited for. No audio output is involved. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "hifi.h"
#include "hifi_proto.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

int main(void)
{
    static const struct { uint8_t id; const char *name; } codecs[] = {
        { 2, "FLAC" }, { 1, "PCM" }, { 3, "MP3" }, { 4, "Vorbis" }, { 5, "Opus" }, { 7, "AAC" }, { 8, "ALAC" },
        { 9, "Musepack" }, { 10, "WavPack" },
    };
    dev_start("AP30 core B " BUILD_ID, 1);
    int ok = 0;
    for (unsigned i = 0; i < sizeof codecs / sizeof codecs[0]; i++) {
        uint32_t t0 = ticks();
        int l = hifi_load_own(codecs[i].id), s = l ? -1 : hifi_start_own();
        volatile struct hp_ctl *c = HP_CTL;
        dlog("coreb: %s: load %d, start %d in %u us; state %u, codec %u, core B at %u Hz", codecs[i].name, l, s,
             ticks() - t0, l ? 0 : c->state, l ? 0 : c->codec, hifi_hz);
        dev_line(1 + (int)i, !l && !s ? DEV_GREEN : DEV_RED, "%s: load %d start %d", codecs[i].name, l, s);
        ok += !l && !s;
        hifi_stop();
        wdt_kick();
    }
    hifi_sleep();
    dlog("coreb: %d of %u codec images started", ok, (unsigned)(sizeof codecs / sizeof codecs[0]));
    dev_end();
}
