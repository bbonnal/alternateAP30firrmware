/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The library's index built from the internal volume and the card, as its own application:
 * the build takes the work memory the player uses. Started by the player (Settings) with the
 * argument "back", it returns there with what it did ("lib:<error>:<tracks>"); alone, it also
 * tests core B's memory and ends as the development images do. */
#include <string.h>
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "fat.h"
#include "libbuild.h"
#include "library.h"
#include "sd.h"
#include "shim.h"
#include "text.h"
#include "svcport.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

static uint32_t rd_bench(volatile uint32_t *p, uint32_t words)
{
    uint32_t t0 = ticks(), s = 0;
    for (int k = 0; k < 8; k++)
        for (uint32_t i = 0; i < words; i++)
            s += p[i];
    (void)s;
    return ticks() - t0;
}

static int last_phase = -1;
static uint32_t phase_t0;

static int progress(int phase, uint32_t done, uint32_t total)
{
    static uint32_t t_draw;
    static const char *const name[] = { "count", "scan", "sort", "write" };
    if (phase != last_phase) {
        dlog("lib: phase %s starts (%u of %u), %u ms after the last", name[phase & 3], done, total,
             millis() - phase_t0);
        last_phase = phase;
        phase_t0 = millis();
    }
    if (millis() - t_draw > 300) {
        t_draw = millis();
        dev_line(4, DEV_WHITE, "%s  %u / %u", name[phase & 3], done, total);
        if (dev_quiet) {                        /* from the player: one plain screen */
            static const char *const says[] = { "Looking for music", "Reading the songs", "Sorting", "Saving" };
            static char n[40];
            n[0] = 0;
            if ((phase & 3) == 1 && total)
                ksnprintf(n, sizeof n, "%u of %u", done, total);
            dev_card("Updating the library", says[phase & 3], total ? (int)((uint64_t)done * 1000 / total) : -1, n);
        }
    }
    wdt_kick();
    return 0;
}

int main(void)
{
    int back = BOOT_BLOCK->magic == BOOT_MAGIC && !memcmp(BOOT_BLOCK->arg, "back", 5);
    dev_quiet = back;
    dev_start("AP30 library " BUILD_ID, 1);
    if (back)
        dev_card("Updating the library", "Looking for music", -1, "");
    int sr = sd_present() ? sd_init() : -1;
    dlog("card: %d, %u MiB", sr, sd.ready ? sd.sectors / 2048 : 0);

    highram_on();
    if (back)
        goto build;
    volatile uint32_t *hr = (volatile uint32_t *)0x01000000u;
    uint32_t bad = 0;
    for (uint32_t i = 0; i < 0x60000 / 4; i++)
        hr[i] = i * 2654435761u;
    for (uint32_t i = 0; i < 0x60000 / 4; i++)
        if (hr[i] != i * 2654435761u)
            bad++;
    static uint32_t sys[4096];
    uint32_t t_hr = rd_bench(hr, 4096), t_sys = rd_bench(sys, 4096);
    dlog("highram: 384 KiB pattern test: %u bad words; read of 128 KiB: HIGHRAM %u us, SYSRAM %u us", bad,
         t_hr, t_sys);
    dev_line(1, bad ? DEV_RED : DEV_GREEN, "HIGHRAM: %u bad  %u/%u us", bad, t_hr, t_sys);
    if (bad)
        dev_end();

build:;
    int mi = fat_mount(svc_int_base()), ms = sd.ready ? fat_mount_sd() : -1;
    dlog("fat reader: internal %d (%u clusters), card %d (%u clusters, %u sectors each, exfat %d)", mi,
         vol.clusters, ms, sdvol.clusters, sdvol.spc, sdvol.exfat);
    dev_line(2, DEV_WHITE, "volumes: internal %d  card %d", mi, ms);
    if (mi && back)
        dev_chain("main", "lib:-9:0");
    if (mi)
        dev_end();

    struct lb_hooks h = { progress };
    static struct lb_result res;
    phase_t0 = millis();
    uint32_t t0 = millis();
    int e = lib_build(&h, &res);
    dlog("lib_build: %d in %u ms: %u tracks (%u read, %u reused), %u artists, %u albums, %u genres, %u bytes",
         e, millis() - t0, res.tracks, res.read, res.reused, res.artists, res.albums, res.genres, res.bytes);
    dev_line(5, e ? DEV_RED : DEV_GREEN, "index: %d  %u tracks  %u s", e, res.tracks, (millis() - t0) / 1000);
    dev_line(6, DEV_WHITE, "%u artists  %u albums  %u genres", res.artists, res.albums, res.genres);
    if (back) {
        static char m[48];
        ksnprintf(m, sizeof m, "lib:%d:%u", e, res.tracks);
        dlog("lib: back to the player with '%s'", m);
        static char n[40];
        ksnprintf(n, sizeof n, e ? "It could not be built (%d)" : "%u songs", e ? (unsigned)e : res.tracks);
        dev_card("Updating the library", e ? "" : "Done", e ? -1 : 1000, n);
        mdelay(e ? 2500 : 800);                 /* the result stays readable for a moment */
        dev_chain("main", m);
    }
    dev_end();
}
