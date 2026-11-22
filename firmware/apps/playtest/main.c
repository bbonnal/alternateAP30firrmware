/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Playback dry run: a track of the library decoded by core B and consumed by the I2S and its
 * DMA at the real pace, with no DAC and no pin driven (svc/dac.h, "none"). The player's state
 * goes to the log every second; then the output is paused and the PCM ring (what core B wrote)
 * is saved to /AP30/pcmring.bin, to be compared on a PC with a reference decoder. */
#include "audio.h"
#include "board_ap30.h"
#include "dac.h"
#include "devapp.h"
#include "emmc.h"
#include "fat.h"
#include "ff.h"
#include "hifi.h"
#include "lcd.h"
#include "hifi_proto.h"
#include "libopen.h"
#include "library.h"
#include "player.h"
#include "sd.h"
#include "svcport.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef PLAY_TRACK
#define PLAY_TRACK 0            /* index in the library's track table */
#endif
#ifndef PLAY_SWEEP
#define PLAY_SWEEP 0            /* 1: several tracks of different kinds instead of one */
#endif
#ifndef PLAY_SECONDS
#define PLAY_SECONDS 8
#endif

int main(void)
{
    dev_start("AP30 play " BUILD_ID, 1);
    int sr = sd_present() ? sd_init() : -1;
    int mi = fat_mount(svc_int_base()), ms = sd.ready ? fat_mount_sd() : -1, lib = mi ? -9 : svc_library_open();
    dlog("play: card %d, volumes %d %d, library %d", sr, mi, ms, lib);
    if (lib)
        dev_end();

#if PLAY_SWEEP
    /* One track of each kind found in the library, a few seconds each: the first FLAC, M4A, MP3,
     * Ogg Vorbis and WAV, and the first FLAC files at each sample rate met among the first 400 */
    static const uint8_t kinds[] = { HP_CODEC_FLAC, HP_CODEC_AAC, HP_CODEC_MP3, HP_CODEC_VORBIS, HP_CODEC_WAV };
    static uint32_t rates_seen[8];
    unsigned nrates = 0, played = 0;
    uint32_t total = lib_count(LIB_TRACKS);
    for (unsigned pass = 0; pass < sizeof kinds + 400 && played < 14; pass++) {
        struct lib_track t;
        uint32_t idx = 0;
        if (pass < sizeof kinds) {
            for (idx = 0; idx < total; idx++)
                if (!lib_track(idx, &t) && t.codec == kinds[pass])
                    break;
            if (idx >= total)
                continue;
        } else {
            idx = (pass - sizeof kinds) * (total / 400 ? total / 400 : 1);
            if (idx >= total || lib_track(idx, &t) || t.codec != HP_CODEC_FLAC)
                continue;
        }
        static char title[96];
        lib_str(t.title, title, sizeof title);
        struct fat_file f = { .vol = (uint8_t)t.vol, .contig = (uint8_t)t.contig, .cluster = t.cluster, .size = t.size };
        uint32_t t0 = millis();
        int r = player_open(&f, t.codec, 0);
        if (pass >= sizeof kinds && !r) {       /* a rate already heard: skip it */
            int seen = 0;
            for (unsigned k = 0; k < nrates; k++)
                seen |= rates_seen[k] == (player.rate << 8 | player.bps);
            if (seen || nrates >= 8) {
                player_close(1);
                continue;
            }
            rates_seen[nrates++] = player.rate << 8 | player.bps;
        } else if (!r && nrates < 8) {
            rates_seen[nrates++] = player.rate << 8 | player.bps;
        }
        uint32_t open_ms = millis() - t0, t_end = millis() + PLAY_SECONDS * 1000u, peak = 0, sum = 0, n = 0, t_s = millis();
        int s = r;
        while (!r && (int32_t)(t_end - millis()) > 0 && (s = player_service()) == 0) {
            wdt_kick();
            if (millis() - t_s >= 500) {
                t_s = millis();
                peak = player.b_mhz10 > peak ? player.b_mhz10 : peak;
                sum += player.b_mhz10;
                n++;
            }
        }
        dlog("sweep: track %u codec %u '%s': open %d in %u ms, %u Hz %u bit %u ch; end %d, heard %u ms; core B mean %u.%u"
             " MHz peak %u.%u; underruns %u/%u; error %d why %u", idx, player.codec, title, r, open_ms, player.rate,
             player.bps, player.channels, s, player.time_ms, n ? sum / n / 10 : 0, n ? sum / n % 10 : 0, peak / 10,
             peak % 10, audio.ring_ur, audio.i2s_ur, player.error, player.why);
        dev_line(1 + (int)(played % 10), r || s < 0 ? DEV_RED : DEV_GREEN, "%u Hz %u bit c%u: %d", player.rate, player.bps,
                 player.codec, r ? r : s);
        if (!r)
            player_close(1);
        played++;
    }
    dlog("sweep: %u tracks played", played);
    audio_stop();
    hifi_sleep();
    dev_end();
#else
    struct lib_track t;
    static char title[96], file[128];
    if (lib_track(PLAY_TRACK, &t))
        dev_end();
    lib_str(t.title, title, sizeof title);
    lib_str(t.file, file, sizeof file);
    struct fat_file f = { .vol = (uint8_t)t.vol, .contig = (uint8_t)t.contig, .cluster = t.cluster, .size = t.size };
    dlog("play: track %u '%s' [%s], codec %u, volume %u, cluster %u, %u bytes", (unsigned)PLAY_TRACK, title, file,
         t.codec, t.vol, t.cluster, t.size);
    dev_line(1, DEV_WHITE, "%s", title);

    uint32_t t0 = millis();
    int r = player_open(&f, t.codec, 0);
    dlog("play: open %d in %u ms: %u Hz, %u channels, %u bits, %u ms long, dac '%s'", r, millis() - t0, player.rate,
         player.channels, player.bps, player.length_ms, dac->name);
    dev_line(2, r ? DEV_RED : DEV_GREEN, "open %d  %u Hz %u bit", r, player.rate, player.bps);
    if (r)
        dev_end();

    uint32_t t_log = millis(), t_end = millis() + PLAY_SECONDS * 1000u;
    int s = 0;
    while ((int32_t)(t_end - millis()) > 0 && (s = player_service()) == 0) {
        wdt_kick();
        if (lcd_dma_mode)                       /* the screen's DMA channel kept busy next to the audio's */
            lcd_fill(0, 100, LCD_W, 140, (uint16_t)(millis() >> 4));
        if (millis() - t_log >= 1000) {
            t_log += 1000;
            dlog("play: %u ms heard, %u frames, core B load %u per mille (%u.%u MHz at %u MHz), ring fill %d, underruns %u/%u",
                 player.time_ms, player.frames, player.b_load, player.b_mhz10 / 10, player.b_mhz10 % 10,
                 hifi_hz / 1000000, (int)audio_fill(), audio.ring_ur, audio.i2s_ur);
            dev_line(3, DEV_WHITE, "%u ms  load %u/1000", player.time_ms, player.b_load);
        }
    }
    dlog("play: service ended with %d after %u ms; heard %u ms; error %d why %u", s, millis() - t0, player.time_ms,
         player.error, player.why);

    /* what core B wrote, as it stands: pause (the DMA waits in place), give core B a moment to
     * fill the ring, then save it with the positions */
    audio_pause(1);
    mdelay(300);
    audio_update();
    static uint32_t head[8];
    head[0] = 0x474e5250;                       /* "PRNG" */
    head[1] = audio.ring_size;
    head[2] = audio.rd % audio.ring_size;
    head[3] = HP_CTL->pcm_wr % audio.ring_size;      /* core B owns the write position */
    head[4] = audio.frame_bytes;
    head[5] = audio.rate;
    head[6] = player.time_ms;
    head[7] = player.bps;
    static FATFS fs;
    static FIL out;
    UINT bw;
    FRESULT fr = f_mount(&fs, "0:", 1);
    if (!fr)
        fr = f_open(&out, "0:/AP30/pcmring.bin", FA_WRITE | FA_CREATE_ALWAYS);
    if (!fr) {
        f_write(&out, head, sizeof head, &bw);
        fr = f_write(&out, (const void *)(uintptr_t)audio.ring, audio.ring_size, &bw);
        f_close(&out);
    }
    f_mount(0, "0:", 0);
    dlog("play: ring %u bytes at %08x saved: %d (read %u, written %u, %u-byte frames)", audio.ring_size, audio.ring, fr,
         head[2], head[3], audio.frame_bytes);
    player_close(1);
    audio_stop();
    hifi_sleep();
    dev_end();
#endif
}
