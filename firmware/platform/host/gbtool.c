/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The emulator on a PC: runs a ROM for some frames, writes pictures, reports the speed and the
 * bank cache's work.
 *   ap30-gb ROM FRAMES [--shot N FILE.ppm]... [--key FROM TO KEYS]... [--sound] [--wav FILE.wav]
 * --sound: the sound is computed too and hashed; --wav: and written (16 bits, stereo, 44.1 kHz).
 * --save-state N FILE: the machine after frame N to a file; --load-state FILE: start from one.
 * KEYS: letters among a b s(elect) t(start) r l u d, held from frame FROM to frame TO. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "gbe.h"

static FILE *rom;
static uint32_t hash = 2166136261u;
static uint16_t fb[GBE_H_][GBE_W];

static int rom_read(uint32_t off, void *buf, uint32_t n)
{
    memset(buf, 0xff, n);
    fseek(rom, (long)off, SEEK_SET);
    return fread(buf, 1, n, rom) > 0 ? 0 : -1;
}

static void line(const uint16_t *px, int y)
{
    memcpy(fb[y], px, sizeof fb[y]);
    for (int x = 0; x < GBE_W; x++)             /* every line as it comes, a pixel at a time: the
                                                 * device's test builds count the same way */
        hash = (hash ^ px[x]) * 16777619u;
}

static int st_write(void *f, void *buf, uint32_t n)
{
    return fwrite(buf, 1, n, f) == n ? 0 : -1;
}

static int st_read(void *f, void *buf, uint32_t n)
{
    return fread(buf, 1, n, f) == n ? 0 : -1;
}

static void le(FILE *f, uint32_t v, int n)
{
    for (int i = 0; i < n; i++)
        fputc((int)(v >> (8 * i) & 0xff), f);
}

static void wav_head(FILE *f, uint32_t frames)
{
    fwrite("RIFF", 1, 4, f); le(f, 36 + frames * 4, 4); fwrite("WAVEfmt ", 1, 8, f);
    le(f, 16, 4); le(f, 1, 2); le(f, 2, 2); le(f, GBE_RATE, 4); le(f, GBE_RATE * 4, 4); le(f, 4, 2); le(f, 16, 2);
    fwrite("data", 1, 4, f); le(f, frames * 4, 4);
}

static void shot(const char *path)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", GBE_W, GBE_H_);
    for (int y = 0; y < GBE_H_; y++)
        for (int x = 0; x < GBE_W; x++) {
            uint16_t p = fb[y][x];
            unsigned char c[3] = { (unsigned char)((p >> 11) * 255 / 31), (unsigned char)(((p >> 5) & 63) * 255 / 63),
                                   (unsigned char)((p & 31) * 255 / 31) };
            fwrite(c, 1, 3, f);
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    static const struct gbe_host h = { rom_read, line };
    if (argc < 3 || !(rom = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: ap30-gb ROM FRAMES [--shot N FILE.ppm]... [--key FROM TO KEYS]...\n");
        return 2;
    }
    int sound = 0, peak = 0;
    uint32_t shash = 2166136261u, loud = 0;
    FILE *wav = 0;
    for (int i = 3; i < argc; i++)
        if (!strcmp(argv[i], "--classic"))
            gbe_dualfetch = 0;
        else if (!strcmp(argv[i], "--core-lines"))
            gbe_fastline = 0;
        else if (!strcmp(argv[i], "--sound"))
            sound = 1;
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) {
            sound = 1;
            if (!(wav = fopen(argv[i + 1], "wb"))) {
                perror(argv[i + 1]);
                return 1;
            }
            wav_head(wav, 0);
        }
    int frames = atoi(argv[2]), e = gbe_start(&h);
    if (e) {
        fprintf(stderr, "gbe_start: %d\n", e);
        return 1;
    }
    for (int i = 3; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--load-state")) {
            FILE *f = fopen(argv[i + 1], "rb");
            int r = f ? gbe_state_load(st_read, f) : -9;
            if (f)
                fclose(f);
            printf("state loaded: %d\n", r);
            if (r)
                return 1;
        }
    printf("title '%s', %s, save RAM ", gbe_title(), gbe_is_color() ? "Game Boy Color" : "Game Boy");
    uint32_t n;
    gbe_sram(&n);
    printf("%u bytes\n", n);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int f = 0; f < frames; f++) {
        uint8_t keys = 0;
        for (int i = 3; i + 3 < argc; i++)
            if (!strcmp(argv[i], "--key") && f >= atoi(argv[i + 1]) && f <= atoi(argv[i + 2]))
                for (const char *k = argv[i + 3]; *k; k++)
                    keys |= *k == 'a' ? GBE_A : *k == 'b' ? GBE_B : *k == 's' ? GBE_SELECT : *k == 't' ? GBE_START :
                            *k == 'r' ? GBE_RIGHT : *k == 'l' ? GBE_LEFT : *k == 'u' ? GBE_UP : *k == 'd' ? GBE_DOWN : 0;
        gbe_frame(keys, 1);
        if (sound) {
            int16_t pcm[GBE_AUDIO_FRAMES * 2];
            gbe_audio(pcm);
            for (int i = 0; i < GBE_AUDIO_FRAMES * 2; i++) {
                shash = (shash ^ (uint16_t)pcm[i]) * 16777619u;
                int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
                peak = a > peak ? a : peak;
                loud += a != 0;
                if (wav)
                    le(wav, (uint16_t)pcm[i], 2);
            }
        }
        for (int i = 3; i + 2 < argc; i++)
            if (!strcmp(argv[i], "--save-state") && atoi(argv[i + 1]) == f) {
                FILE *sf = fopen(argv[i + 2], "wb");
                int r = sf ? gbe_state_save(st_write, sf) : -9;
                if (sf)
                    fclose(sf);
                if (r) {
                    fprintf(stderr, "state not saved: %d\n", r);
                    return 1;
                }
            }
        for (int i = 3; i + 2 < argc; i++)
            if (!strcmp(argv[i], "--shot") && atoi(argv[i + 1]) == f)
                shot(argv[i + 2]);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double s = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("%d frames in %.2f s: %.0f frames per second here; bank cache: %u loads, %u hits; save RAM %s\n", frames,
           s, frames / s, gbe_bank_loads, gbe_bank_hits, gbe_sram_changed() ? "written" : "untouched");
    printf("pictures' hash %08x\n", hash);
    if (sound)
        printf("sound's hash %08x, peak %d, %u samples not zero of %u\n", shash, peak, loud,
               (unsigned)frames * GBE_AUDIO_FRAMES * 2);
    if (wav) {
        rewind(wav);
        wav_head(wav, (uint32_t)frames * GBE_AUDIO_FRAMES);
        fclose(wav);
    }
    return 0;
}
