/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The player application, as far as it goes: storage, the library's index, the list screens.
 * The wheel pushed briefly locks the screen (dark, the keys asleep) or brings it back; held for
 * 1.5 s it switches the player off, on any power. The loader's USB mode (new firmware) is asked
 * for in Settings. On battery it also goes off when nothing has played and nothing was touched
 * for IDLE_OFF_MS; a test build (PLAYER_SECONDS) ends by itself on USB power, into the loader. */
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "art.h"
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "fat.h"
#include "files.h"
#include "favs.h"
#include "lcd.h"
#include "libopen.h"
#include "library.h"
#include "lv_port.h"
#include "nowplay.h"
#include "screen.h"
#include "sd.h"
#include "settings.h"
#include "plays.h"
#include "stats.h"
#ifdef PLAYER_EQ
#include "eq_feed.h"
#include "eqscreen.h"
#endif
#include "svcport.h"
#include "perf.h"
#include "text.h"
#include "vlist.h"
#include "dac.h"
#include "play.h"
#include "resume.h"
#include "audio.h"
#include "shim.h"
#include "btui.h"
#include "diagpage.h"
#include "pad.h"
#include "uart1.h"
#include "regs.h"
#include "bt_link.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef PLAYER_SECONDS
#define PLAYER_SECONDS 0
#endif

#define IDLE_OFF_MS 600000u     /* on battery: off after this long with no music and no key */

static void light(int on)
{
    lcd_backlight(on);
    dlog("screen: %s", on ? "on" : "off");
}

static int wheel_a;             /* the wheel's A line as the main loop last saw it */

static int to_loader;            /* asked for in Settings: the main loop ends into the loader */

static void ask_loader(void)
{
    if (vbus())
        to_loader = 1;
    else
        pad_message("Plug in the USB cable first");
}

static int wheel_moved(void)
{
    return gpio_get(PIN_WHEEL_A) != wheel_a;
}

/* What the counters of svc/stats.h and svc/plays.h hold goes to their files: before another
 * application, at the end, and every minute */
static void keep_counts(void)
{
    const char *pp = perf_begin("plays flush");
    int p = plays_flush();
    perf_end(pp);
    pp = perf_begin("stats save");
    int s = stats_save();
    perf_end(pp);
    settings_save();                            /* what waited for a pause (nothing when unchanged) */
    favs_save();
    if (p || s)
        dlog("player: play times %d, statistics %d", p, s);
}

static void launch(const char *app, const char *arg)
{
    dlog("player: starting '%s' %s", app, arg ? arg : "");
    keep_counts();
    play_stop();
    highram_on();                               /* (core B's memory and bus as an application finds them
                                                 * at a cold start: play_stop() left them gated) */
    dev_chain(app, arg);
}

#ifdef PLAYER_BT
/* The Bluetooth module for ui/btui.c: its power, its bytes. The power sequence is the logging
 * tool's (apps/btlog); the bytes come through the ring the millisecond tick fills. */
static int bt_powered;

static void bt_power(int on)
{
    tick_hook = 0;
    uart1_ring(0);
    if (on != 2) {                              /* (2: a module that may have stayed on through a restart
                                                 * of ours keeps its power and its link; bt_link.h) */
        iomux(PIN_BT_POWER, 0);
        gpio_set(PIN_BT_POWER, 0);
        gpio_dir(PIN_BT_POWER, 1);
        uart1_close();
    }
    if (bt_powered)
        dlog("bt: module off, %u line errors", uart1_errors());
    bt_powered = on != 0;
    if (!on)
        return;
    if (on != 2)
        mdelay(100);
    uart1_open();
    uart1_ring(1);
    tick_hook = uart1_tick;
    gpio_set(PIN_BT_POWER, 1);
    gpio_dir(PIN_BT_POWER, 1);
    iomux(PIN_BT_POWER, 0);
    dlog(on == 2 ? "bt: asking a module that may still be on" : "bt: module powered, the UART holds %u bytes", uart1_fifo_depth());
}

/* What goes to the module and what comes from it, in the development log: text as it is,
 * other bytes as [hh]. A state poll and an answer equal to the one before are left out. */
static void bt_log(const char *dir, const uint8_t *p, uint32_t n)
{
    char s[100];
    uint32_t k = 0;
    for (uint32_t i = 0; i < n && k < sizeof s - 5; i++)
        if (p[i] >= 0x20 && p[i] < 0x7f)
            s[k++] = (char)p[i];
        else
            k += (uint32_t)ksnprintf(s + k, 5, "[%02x]", p[i]);
    s[k] = 0;
    dlog("bt %s %s", dir, s);
}

static void bt_send(const uint8_t *p, uint32_t n)
{
    if (!(n >= 2 && p[1] == 'Q'))
        bt_log(">", p, n);
    uart1_write(p, n);
}

static const struct app_bt bt_ops = { bt_power, bt_send };

static void bt_service(void)
{
    uint8_t b[64];
    uint32_t n = 0;
    int c;
    while (bt_powered && n < sizeof b && (c = uart1_getc()) >= 0)
        b[n++] = (uint8_t)c;
#ifdef PLAYER_BT_SWEEP
    /* The headset gets the module's stream with no music in it. While it streams, the output
     * stage's pins go through the states stock itself uses elsewhere (USB DAC, idle, its
     * unused branch) and the sister board's Bluetooth pattern, 7 s each, the number on the
     * screen and in the log: the user says at which number music comes. Do not turn the wheel
     * meanwhile (the volume puts GPIO2_1 back). */
    {
        static const struct { uint8_t p2_14, p2_1, p0_12, p0_14, pulls; const char *what; } st[] = {
            { 0, 0, 0, 1, 0, "as now" },
            { 1, 0, 0, 1, 0, "2_14 high" },
            { 0, 1, 0, 1, 0, "2_1 high" },
            { 1, 1, 0, 1, 0, "2_14 and 2_1 high" },
            { 1, 0, 1, 0, 0, "the USB DAC's pins" },
            { 0, 0, 1, 1, 0, "0_12 high" },
            { 0, 0, 0, 0, 0, "0_14 low" },
            { 0, 0, 0, 1, 1, "as now, jack pins without pulls" },
        };
        static uint32_t t_step;
        static int step = -1;
        const struct bt_status *bs = bt_get();
        if (bt_powered && bs->state == BT_CONNECTED && bs->streaming) {
            if (step < 0 || millis() - t_step >= 7000) {
                static char m[40];
                step = (step + 1) % (int)(sizeof st / sizeof st[0]);
                t_step = millis();
                gpio_set(2, 14, st[step].p2_14);
                gpio_set(2, 1, st[step].p2_1);
                gpio_set(0, 12, st[step].p0_12);
                gpio_set(0, 14, st[step].p0_14);
                if (st[step].pulls) {           /* stock's board set-up: 0x03053926, 0x03053962 */
                    REG(GRF_BASE + 0x54) = 0x00010001;
                    REG(GRF_BASE + 0x14) = 0x00200020;
                    REG(GRF_BASE + 0xc4) = 0x00010000;
                }
                ksnprintf(m, sizeof m, "Test %d", step + 1);
                np_message(m);
                vl_message(m);
                dlog("bt: test %d: %s; jack pins %d %d; GRF +54 %08x +14 %08x +c4 %08x", step + 1, st[step].what,
                     gpio_get(2, 8), gpio_get(0, 13), REG(GRF_BASE + 0x54), REG(GRF_BASE + 0x14), REG(GRF_BASE + 0xc4));
            }
        } else
            step = -1;
    }
#endif
    /* A reply comes through the ring in pieces: logged whole, once the line has been quiet for
     * 30 ms (bt_link's end of a burst); bytes past what a log line shows are left out. */
    static uint8_t burst[64], last[64];
    static uint32_t burst_n, last_n, t_rx;
    if (n)
        t_rx = millis();
    for (uint32_t i = 0; i < n && burst_n < sizeof burst; i++)
        burst[burst_n++] = b[i];
    if (burst_n && millis() - t_rx >= 30) {
        if (burst_n != last_n || memcmp(burst, last, burst_n)) {
            bt_log("<", burst, burst_n);
            memcpy(last, burst, burst_n);
            last_n = burst_n;
        }
        burst_n = 0;
    }
    if (n) {
        btui_rx(b, n);
    }
    btui_service();
    {
        static int linked;
        int now_linked = bt_powered && bt_get()->state == BT_CONNECTED;
        if (now_linked != linked) {
            linked = now_linked;
            play_bluetooth(linked);
            dlog("bt: %s: the output level %s", linked ? "connected" : "not connected", linked ? "raised as stock does" : "as set");
        }
        /* The board gives the DAC's sound to the jacks or to the module by the two jack-sense
         * lines (1: a plug is in). In the log at every change: a silent headset can be read then */
        static int jack = -1;
        int j = gpio_get(PIN_JACK_A) << 1 | gpio_get(PIN_JACK_B);
        if ((j | linked << 2) != jack) {         /* (and when the link changes: the registers then) */
            jack = j | linked << 2;
            dlog("jack: sense lines %d %d (GPIO2_8, GPIO0_13; 1: a plug is in), Bluetooth %s; GRF +54 %08x +14 %08x +c4 %08x", j >> 1, j & 1,
                 linked ? "connected" : "not connected", REG(GRF_BASE + 0x54), REG(GRF_BASE + 0x14), REG(GRF_BASE + 0xc4));
        }
    }
}
#endif

static void p_get(int *state, uint32_t *track, uint32_t *ms, uint32_t *len)
{
    struct play_info i;
    play_get(&i);
    *state = i.state;
    *track = i.track;
    *ms = i.time_ms;
    *len = i.length_ms;
}

static void p_info(uint32_t *pos, uint32_t *count, uint32_t *rate, uint32_t *bps)
{
    struct play_info i;
    play_get(&i);
    *pos = i.pos;
    *count = i.count;
    *rate = i.rate;
    *bps = i.bps;
}

/* The ST_* bits of svc/stats.h for what goes on now */
static uint32_t stat_flags(int playing)
{
    uint32_t f = 1u << ST_ON | (playing ? 1u << ST_PLAY : 0) | (screen_lit() ? 1u << ST_SCREEN : 0);
#ifdef PLAYER_BT
    int linked = bt_powered && bt_get()->state == BT_CONNECTED;
    f |= (bt_powered ? 1u << ST_BT_ON : 0) | (linked ? 1u << ST_BT_LINK : 0) | (linked && playing ? 1u << ST_PLAY_BT : 0);
#endif
    if (vbus())
        f |= 1u << ST_CABLE | (!gpio_get(PIN_CHARGING) ? 1u << ST_CHARGING : 0);
    return f;
}

/* Settings > Diagnostics' readings (ui/diagpage.h) */
static void read_diag(struct diag_in *d)
{
    unsigned mv = 0;
    for (int i = 0; i < 8; i++)                 /* (one reading jumps by tens of millivolts) */
        mv += battery_mv();
    d->mv = mv / 8;
    d->cable = vbus();
    d->charging = d->cable && !gpio_get(PIN_CHARGING);
    d->raw = adc_read(ADC_KEYS);
    d->key = key_ladder(d->raw);
    d->a = gpio_get(PIN_WHEEL_A);
    d->b = gpio_get(PIN_WHEEL_B);
    d->push = gpio_get(PIN_WHEEL_PUSH);
    d->card_slot = gpio_get(PIN_SD_DETECT);
    d->card_ok = sd.ready;
    d->card_mib = sd.ready ? sd.sectors / 2048 : 0;
    d->jack_a = gpio_get(PIN_JACK_A);
    d->jack_b = gpio_get(PIN_JACK_B);
    d->grf[0] = REG(GRF_BASE + 0x54);
    d->grf[1] = REG(GRF_BASE + 0x14);
    d->grf[2] = REG(GRF_BASE + 0xc4);
    d->mhz = cpu_hz / 1000000;
    d->dma = (unsigned)lcd_dma_mode;
    d->dma_fails = lcd_dma.fails;
    d->slot = BOOT_BLOCK->slot;
    d->tries = BOOT_BLOCK->starts;
}

static const struct app_player player_ops = { play_start, play_toggle, play_next, play_prev, play_volume, p_get, p_info,
                                              play_seek, play_mode, play_next_track };

int main(void)
{
    dev_quiet = 1;                              /* straight to Home: the light comes on with it */
    dev_start("AP30 player " BUILD_ID, 1);
    uint32_t t0 = millis();
    int sr = sd_present() ? sd_init() : -1;
    int mi = fat_mount(svc_int_base()), ms = sd.ready ? fat_mount_sd() : -1;
    int lib = mi ? -9 : svc_library_open();
    dlog("player: card %d, volumes %d %d, library %d (%u tracks) after %u ms", sr, mi, ms, lib,
         lib ? 0 : lib_count(LIB_TRACKS), millis() - t0);

    int se = mi ? -9 : settings_load();
    dlog("player: settings %d: volume %u, game picture %u, screen off after %s", se, settings.volume, settings.emu_mode,
         screen_timeout_name());
    int st = stats_load();                      /* (all 0 when the volume is not there: none written then) */
    dlog("player: statistics %d: %u s on, %u s of music", st, stats.t[ST_ON], stats.t[ST_PLAY]);
    app_build = BUILD_ID;

    lv_port_init();
    if (BOOT_BLOCK->magic == BOOT_MAGIC)
        app_launch = launch;
#ifdef PLAYER_DAC_AP30                          /* (not before the first-sound session: svc/dac_ap30.c) */
    dac = &dac_ap30;
#endif
    app_player = &player_ops;
    app_loader = ask_loader;
    diag_read = read_diag;
#ifdef PLAYER_BT                                /* (else the Bluetooth tile opens the logging tool) */
    app_bt = &bt_ops;
    if (!settings.bt_on)                        /* a restart of ours may have left the module on, with a
                                                 * link nobody shows: off when Bluetooth is meant to be off */
        bt_power(0);
    /* Stock holds this pin at 1 from its board set-up on, and at 0 only as a USB DAC; what it
     * switches is not known. Tried here because the headset got the module's stream with no
     * music in it (2026-11-22). */
    iomux(0, 14, 0);
    gpio_set(0, 14, 1);
    gpio_dir(0, 14, 1);
    dlog("bt: GPIO0_14 set to 1 (as stock)");
#endif
#ifdef PLAYER_EQ                                /* (core B's images are built with the filter then) */
    app_eq = eqf_curve;
    app_eq_state = eqf_state;
#endif
    screen_light = light;
    art_yield = play_service;                   /* the cover is decoded while the music goes on */
    plays_yield = play_service;                 /* and the most played are read (a rebuild) */
    play_volume(settings.volume);
    dlog("player: output stage '%s'", dac->name);
    app_start(lib == 0);
    if (!lib)                                   /* what played last time: back, paused */
        dlog("player: resume %d; %u favourites", resume_load(), favs_count());
    int back = 0;
    if (BOOT_BLOCK->magic == BOOT_MAGIC && !strncmp(BOOT_BLOCK->arg, "lib:", 4)) {
        static char m[64];                      /* back from the library's build: what it did */
        int e = atoi(BOOT_BLOCK->arg + 4);
        dlog("player: back from the library build: '%s'", BOOT_BLOCK->arg);
        if (e)
            ksnprintf(m, sizeof m, "The library was not built (%d)", e);
        else
            ksnprintf(m, sizeof m, "Library built: %u tracks", lib ? 0 : lib_count(LIB_TRACKS));
        vl_message(m);
        BOOT_BLOCK->arg[0] = 0;
        back = 1;
#ifdef PLAYER_AUTOSTART                         /* tests: a setting changed, to see it kept */
        app_wheel(1);
#endif
    }
    if (BOOT_BLOCK->magic == BOOT_MAGIC && !strcmp(BOOT_BLOCK->arg, "games")) {
        BOOT_BLOCK->arg[0] = 0;                 /* back from a game: its list again */
        dlog("player: back from a game, its list: %d", files_open_games());
        back = 1;
    }
    /* a start from off: the shim cleared the block (another application coming back names itself) */
    if (BOOT_BLOCK->magic != BOOT_MAGIC || !BOOT_BLOCK->arg[0])
        stats_count(SN_STARTS);
    if (BOOT_BLOCK->magic == BOOT_MAGIC)
        BOOT_BLOCK->arg[0] = 0;                 /* (so that a restart of ours counts as one) */
    lv_refr_now(NULL);
    lcd_sync();
    lcd_backlight(1);
#ifdef PLAYER_AUTOSTART                         /* tests: go straight to another application, once */
    if (!back) {
        mdelay(1500);
        launch(PLAYER_AUTOSTART, "back");
    }
#endif
    (void)back;
    dlog("player: first screen %u ms after the storage was ready, %u ms after power-on", millis() - t0, millis());
#ifdef PLAYER_KEYS                              /* tests: the screens driven by a script of keys */
    if (!back) {                                /* (once: not again when another application comes back) */
        lv_port_script = PLAYER_KEYS;
        dlog("keys: script '%s'", PLAYER_KEYS);
    }
#endif

    int a_prev = wheel_a = gpio_get(PIN_WHEEL_A), keys = 0;
    np_busy = wheel_moved;
    uint32_t a_time = 0, t_end = millis() + PLAYER_SECONDS * 1000u, worst = 0, last_sel = 0;
    int last_depth = 1;
    uint32_t push_t = 0, push_from = 0, busy_t = millis();
    int pushed = -1;                            /* -1: not seen released yet (held since power-on) */
    int off_note = 0;                           /* "Powering off" is shown */
#ifdef PLAYER_AUTOPLAY                          /* tests: an album played, skipped, paused, by script */
    static const uint32_t album[4] = { PLAYER_AUTOPLAY, PLAYER_AUTOPLAY + 1, PLAYER_AUTOPLAY + 2, PLAYER_AUTOPLAY + 3 };
    dlog("auto: start %d", play_start(album, 4, 0));
    {                                           /* the play screen and its cover, while it plays */
        uint32_t c0 = millis();
        np_show();
        dlog("auto: play screen after %u ms; cover: result %d in %u ms; underruns %u/%u", millis() - c0, np_art_result,
             np_art_ms, audio.ring_ur, audio.i2s_ur);
    }
#endif
#if defined(PLAYER_AUTOPLAY) || defined(PLAYER_AUTORESUME)
    uint32_t auto_t0 = millis(), auto_step = 0, auto_log = 0;
#endif
    /* On USB power (the development loop) it ends by itself after PLAYER_SECONDS without a key;
     * on battery it runs until the wheel is held for 1.5 s. */
    int off = 0;
    while (!to_loader && (!vbus() || !PLAYER_SECONDS || (int32_t)(t_end - millis()) > 0)) {
        if (!gpio_get(PIN_WHEEL_PUSH)) {
            push_t = millis();
            if (off_note) {                     /* let go after the note: nothing, not even a lock */
                off_note = 0;
                app_powering_off(0);
                if (screen_lit())
                    lv_refr_now(NULL);
                else
                    lcd_backlight(0);
            } else if (pushed > 0 && millis() - push_from >= 30) {    /* a short push: locked and dark, or back */
                screen_push();
                t_end = millis() + PLAYER_SECONDS * 1000u;
            }
            pushed = 0;
        } else if (millis() - push_t > 1500) {
            off = 1;                            /* held: off */
            break;
        } else if (pushed > 0 && !off_note && millis() - push_t > 1000) {
            off_note = 1;                       /* held a second: said, for the half second left */
            app_powering_off(1);
            lv_refr_now(NULL);
            lcd_sync();
            if (!screen_lit())
                lcd_backlight(1);
        }
        else if (!pushed) {
            pushed = 1;
            push_from = millis();
        }
        static uint32_t t_tick;
#if defined(PLAYER_AUTOPLAY) || defined(PLAYER_AUTORESUME)
        {
            uint32_t at = millis() - auto_t0;
#ifdef PLAYER_AUTORESUME                        /* what the last run left is started again, then sought in */
            static const struct { uint32_t when; char what; } script[] = { { 2000, 't' }, { 6000, 'f' }, { 9000, 'b' } };
#else
            static const struct { uint32_t when; char what; } script[] = {
                /* (the pause is longer than the 10 s after which the output is powered down) */
                { 3000, 'v' }, { 5000, 'n' }, { 7500, 't' }, { 20000, 't' }, { 23000, 'n' }, { 27000, 'p' }, { 29000, 'f' },
                { 32000, 's' }, { 33000, 'n' }, { 35000, 'n' },
            };
#endif
            if (auto_step < sizeof script / sizeof script[0] && at >= script[auto_step].when) {
                char w = script[auto_step++].what;
                if (w == 'n')
                    play_next();
                else if (w == 'p')
                    play_prev();
                else if (w == 't')
                    play_toggle();
                else if (w == 'f')
                    play_seek(30000);
                else if (w == 'b')
                    play_seek(-10000);
                else if (w == 'v') {            /* the track heard: a favourite, or no longer */
                    struct play_info pi;
                    play_get(&pi);
                    app_toggle_favourite(pi.track);
                    dlog("auto: favourite toggled for track %u: now %u of them", pi.track, favs_count());
                    continue;
                } else
                    play_mode(PLAY_SHUFFLE);
                dlog("auto: %s", w == 'n' ? "next" : w == 'p' ? "previous" : w == 't' ? "pause/resume" : w == 'f' ? "forwards 30 s" :
                     w == 'b' ? "back 10 s" : "shuffle");
            }
            if (at / 1000 != auto_log) {
                struct play_info pi;
                auto_log = at / 1000;
                play_get(&pi);
                dlog("auto: %u s: state %d, track %u (%u of %u), %u ms of %u, %u Hz %u bit, underruns %u/%u, error %d",
                     auto_log, pi.state, pi.track, pi.pos + 1, pi.count, pi.time_ms, pi.length_ms, pi.rate, pi.bps,
                     audio.ring_ur, audio.i2s_ur, pi.last_error);
            }
        }
#endif
        play_service();
#ifdef PLAYER_BT
        {
            const char *bp = perf_begin("bt");
            bt_service();
            perf_end(bp);
        }
#endif
        if (millis() - t_tick >= 500) {
            /* what plays is kept for the next start: when the track or the state changes, and
             * every minute of a track */
            static uint32_t kept_track = 0xffffffffu, kept_t, stats_t;
            static int kept_state, played;
            struct play_info pi;
            const char *pp = perf_begin("battery");
            unsigned mv = battery_mv();
            perf_end(pp);
            t_tick = millis();
            pp = perf_begin("app tick");
            app_tick();
            app_battery(mv, vbus() && !gpio_get(PIN_CHARGING));
            perf_end(pp);
            play_get(&pi);
            pp = perf_begin("stats tick");
            stats_tick(stat_flags(pi.state == PLAY_PLAYING), mv, t_tick);
            perf_end(pp);
            /* nothing written while music plays: a write holds this loop 0.2 to 0.6 s, longer
             * than core B's rings last at 192 kHz (the music first; a battery that dies while
             * it plays loses the counts since the last pause) */
            int playing = pi.state == PLAY_PLAYING;
            if (!playing && t_tick - stats_t >= 60000) {
                stats_t = t_tick;
                keep_counts();
            }
            if (pi.state == PLAY_PLAYING)
                busy_t = millis();
            if (!vbus() && millis() - busy_t > IDLE_OFF_MS && screen_idle_ms() > IDLE_OFF_MS) {
                dlog("player: nothing played or touched for %u s: off", IDLE_OFF_MS / 1000);
                break;
            }
            if (playing)
                played = 1;
            else if (pi.state && (pi.track != kept_track || pi.state != kept_state || millis() - kept_t > 60000)) {
                if (played) {
                    const char *rp = perf_begin("resume save");
                    int r = resume_save();
                    perf_end(rp);
                    if (r)
                        dlog("player: resume not saved (%d)", r);
                }
                kept_track = pi.track;
                kept_state = pi.state;
                kept_t = millis();
            }
        }
        uint32_t f0 = ticks();
        {
            static int was_lit = 1;
            const char *sp = perf_begin("screen");
            int now_lit = screen_service();
            if (now_lit)
                lv_timer_handler();
            perf_end(sp);
            if (now_lit != was_lit) {
                was_lit = now_lit;
                t_end = millis() + PLAYER_SECONDS * 1000u;
            }
        }
        uint32_t dt = ticks() - f0;
        if (dt > worst)
            worst = dt;
        int a = gpio_get(PIN_WHEEL_A);
        if (a != a_prev && millis() - a_time >= 2) {
            a_prev = wheel_a = a;
            a_time = millis();
            app_wheel(a == gpio_get(PIN_WHEEL_B) ? 1 : -1);
            t_end = millis() + PLAYER_SECONDS * 1000u;
        }
        if (vl_depth() != last_depth || vl_selected() != last_sel) {
            last_depth = vl_depth();
            last_sel = vl_selected();
            keys++;
            t_end = millis() + PLAYER_SECONDS * 1000u;
#ifdef PLAYER_KEYS
            dlog("keys: list level %d, item %u, this pass %u us", last_depth, last_sel, dt);
#endif
        }
#ifdef PLAYER_KEYS
        {
            static int was_np, was_state;
            struct play_info ki;
            play_get(&ki);
            if (np_visible() != was_np || ki.state != was_state) {
                was_np = np_visible();
                was_state = ki.state;
                dlog("keys: play screen %d, state %d, track %u (%u of %u), cover %d in %u ms (%u given up), this pass %u us", was_np,
                     ki.state, ki.track, ki.pos + 1, ki.count, np_art_result, np_art_ms, np_art_cancels, dt);
                t_end = millis() + PLAYER_SECONDS * 1000u;
            }
        }
#endif
        wdt_kick();
    }
    dlog("player: resume saved at the end: %d; screen off after %s", resume_save(), screen_timeout_name());
    keep_counts();
    play_stop();
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    dlog("player: %d list moves, worst pass %u us, LVGL heap peak %u of %u, flush %u ns per pixel", keys, worst,
         (unsigned)mon.max_used, (unsigned)mon.total_size,
         lv_port_flush_px ? lv_port_flush_us * 10 / (lv_port_flush_px / 100 + 1) : 0);
    if (off) {
        btui_off();                             /* (it stays "on" in the settings: back at the next start) */
        dev_off();
    }
    dev_end();
}
