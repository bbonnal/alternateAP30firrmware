/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Game Boy / Game Boy Color emulator on the device (ADR 0009), first step: a ROM from the
 * card's /ROMS folder, the picture scaled 1.5 times to 240 x 216 in the middle of the panel,
 * the eight keys, timings in the development log, the save file, the sound as an option.
 *
 * Keys: the D-pad, A, B, Start, Select as on a Game Boy; the wheel push opens a menu (back to
 * the game, the picture's size: fit, fill, 1:1, save now, start again, leave); the wheel is the
 * volume when the build has the sound.
 *
 * Two files next to the ROM: NAME.sav, the cartridge's own save memory (what the game's "save"
 * writes, the file other emulators read), and NAME.state, the whole machine as it stood when
 * the game was left or "Save now" was chosen. A game with a state starts from it: the player
 * goes on exactly where he was, each game from its own place. */
#include "audio.h"
#include "dac.h"
#include "volume.h"
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "fat.h"
#include "ff.h"
#include "gbe.h"
#include "scale.h"
#include "lcd.h"
#include "sd.h"
#include "settings.h"
#include "shim.h"
#include "stats.h"
#include "svcport.h"
#include "text.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef EMU_BACK
#define EMU_BACK 0
#endif
#ifndef EMU_FRAMES
#define EMU_FRAMES 0            /* > 0 (tests): run this many frames with scripted keys, then leave */
#endif
#ifndef EMU_SHOT_FRAME
#define EMU_SHOT_FRAME 900      /* tests: the frame kept and written to /AP30/emushot.bin */
#endif

#ifndef EMU_WAIT
#define EMU_WAIT 0              /* 1 (comparison): core A's RAMs with the extra response cycle */
#endif
#ifndef EMU_MODE
#define EMU_MODE 0              /* the picture's size at start: 0 fit, 1 fill, 2 1:1 */
#endif
#ifndef EMU_PROFILE
#define EMU_PROFILE 0           /* tests, every frame drawn: 1 = lines dropped, 2 = scaled but not sent,
                                 * 3 = scaled and sent */
#endif

#ifndef EMU_SOUND
#define EMU_SOUND 0             /* 1: the game's sound is computed and sent to the audio output */
#endif

#define FRAME_US 16742u         /* 59.73 frames per second */

static struct fat_file romf;
static struct fat_cursor romc;
static char rom_name[FAT_NAME_MAX];

static int rom_read(uint32_t off, void *buf, uint32_t n)
{
    uint8_t *b = buf;
    if (off >= romf.size) {
        for (uint32_t i = 0; i < n; i++)
            b[i] = 0xff;
        return 0;
    }
    uint32_t k = romf.size - off < n ? romf.size - off : n;
    for (uint32_t i = k; i < n; i++)
        b[i] = 0xff;
    return fat_pread(&romf, &romc, off, buf, k) == (int)k ? 0 : -1;
}

/* ---- the picture: three sizes, chosen while playing (the wheel, for now) ----
 * fit: 240 x 216 (1.5 times, the whole picture with its proportions); fill: the whole panel,
 * 296 x 240 (slightly stretched; the bezel's round corners hide a little); 1:1: 160 x 144.
 * Nearest neighbour: emu/scale.c widens each line; a table says how many output rows each
 * source line gives. */
enum { MODE_FIT, MODE_FILL, MODE_NATIVE, MODE_COUNT };
static const struct { uint16_t w, h; const char *name; } modes[MODE_COUNT] = {
    { 240, 216, "fit" }, { LCD_W, LCD_H, "fill" }, { GBE_W, GBE_H_, "1:1" },
};
static int mode = MODE_FIT, out_w, out_h, out_x, out_y;
static uint8_t rowrep[GBE_H_];
#if LCD_DMA
/* Lines are scaled into one of two sets of BATCH and sent by the DMA a set at a time (a line
 * shown on two rows is sent twice from the same place), while the next set is filled */
#define BATCH 8
static uint16_t lines[2][BATCH][LCD_W] __attribute__((aligned(4)));
static const uint16_t *rows[2 * BATCH];
static int set, nlines, nrows, row_y;
#else
static uint16_t out[LCD_W] __attribute__((aligned(4)));
#endif
#if EMU_FRAMES
/* (with the sound and the DMA's line sets the test build has no room for a whole picture) */
#define SHOT_ROWS (EMU_SOUND && LCD_DMA ? 1 : GBE_H_)
static uint16_t shotbuf[SHOT_ROWS][GBE_W];
static int shot_now;
static uint32_t pic_hash = 2166136261u;
#endif

static void set_mode(int m)
{
    mode = m;
    out_w = modes[m].w;
    out_h = modes[m].h;
    out_x = (LCD_W - out_w) / 2;
    out_y = (LCD_H - out_h) / 2;
    scale_set(out_w);
    for (int y = 0; y < GBE_H_; y++)
        rowrep[y] = (uint8_t)((y + 1) * out_h / GBE_H_ - y * out_h / GBE_H_);
    lcd_fill(0, 0, LCD_W, LCD_H, 0);
}

static void on_line(const uint16_t *px, int y)
{
#if EMU_FRAMES
    if (EMU_PROFILE == 1)                       /* every frame is drawn: the run's pictures as one number */
        for (int x = 0; x < GBE_W; x++)
            pic_hash = (pic_hash ^ px[x]) * 16777619u;
#endif
    if (EMU_PROFILE == 1)
        return;
#if EMU_FRAMES
    if (shot_now && y < SHOT_ROWS)
        for (int x = 0; x < GBE_W; x++)
            shotbuf[y][x] = px[x];
#endif
#if LCD_DMA
    if (y == 0) {
        nlines = nrows = 0;
        row_y = out_y;
    }
    uint16_t *l = lines[set][nlines++];
    scale_line(l, px);
    for (int r = rowrep[y]; r; r--)
        rows[nrows++] = l;
    if (nlines == BATCH || y == GBE_H_ - 1) {
        if (EMU_PROFILE != 2 && nrows)
            lcd_blit_rows(out_x, row_y, out_w, rows, nrows);
        row_y += nrows;
        nlines = nrows = 0;
        set ^= 1;
    }
    return;
#else
    if (y == 0)
        lcd_window(out_x, out_y, out_x + out_w - 1, out_y + out_h - 1);
    scale_line_swapped(out, px);                /* high byte first, the order of the bus */
    if (EMU_PROFILE != 2)
        for (int r = rowrep[y]; r; r--)
            lcd_bytes((const uint8_t *)out, (uint32_t)out_w * 2);
#endif
}

/* ---- the first ROM of /ROMS on the card (a file chooser comes with the player's screen) ---- */
struct pick {
    const char *want;           /* a name to find, or 0: the first .gb / .gbc */
    struct fat_dirent e;
    int found;
};

static int ends_with(const char *s, const char *ext)
{
    int n = 0, m = 0;
    while (s[n])
        n++;
    while (ext[m])
        m++;
    if (n < m)
        return 0;
    for (int i = 0; i < m; i++) {
        char c = s[n - m + i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != ext[i])
            return 0;
    }
    return 1;
}

static int same_name(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
}

static int pick_cb(const struct fat_dirent *e, void *ctx)
{
    struct pick *p = ctx;
    if (p->want ? !same_name(e->name, p->want) : (e->attr & FAT_ATTR_DIR) || !(ends_with(e->name, ".gbc") ||
                                                                               ends_with(e->name, ".gb")))
        return 0;
    p->e = *e;
    p->found = 1;
    return 1;
}

static int from_player;         /* started with a ROM's name: the player's Games list */

static int find_rom(void)
{
    static struct pick p;
    struct fat_dir d;

    fat_root(FAT_VOL_SD, &d);
    p.want = "ROMS";
    p.found = 0;
    if (fat_list(&d, pick_cb, &p) < 0 || !p.found || !(p.e.attr & FAT_ATTR_DIR))
        return -1;
    fat_dir_of(&p.e, &d);
    from_player = BOOT_BLOCK->magic == BOOT_MAGIC && BOOT_BLOCK->arg[0];
    p.want = from_player ? BOOT_BLOCK->arg : 0;
#ifdef EMU_ROM
    if (!from_player)
        p.want = EMU_ROM;                       /* tests: this file of /ROMS */
#endif
    p.found = 0;
    if (fat_list(&d, pick_cb, &p) < 0 || !p.found)
        return -2;
    fat_file_of(&p.e, &romf);
    for (unsigned i = 0; i < sizeof rom_name; i++)
        rom_name[i] = p.e.name[i];
    return 0;
}

/* ---- the cartridge's save RAM: a .sav file next to the ROM, written with FatFs ---- */
static FATFS sdfs;
static char sav_path[FAT_NAME_MAX + 16], sta_path[FAT_NAME_MAX + 16];
static int sd_mounted = -1, sav_ready;

static void sav_name(char *path, const char *ext)
{
    int n = ksnprintf(path, sizeof sav_path, "1:/ROMS/%s", rom_name), dot = -1;
    for (int i = n - 1; i > 8; i--)
        if (path[i] == '.') {
            dot = i;
            break;
        }
    ksnprintf(path + (dot > 0 ? dot : n), 9, "%s", ext);
}

static void sav_load(void)
{
    static FIL f;
    uint32_t size;
    uint8_t *ram = gbe_sram(&size);
    UINT br = 0;

    if (sd_mounted < 0) {
        sav_name(sav_path, ".sav");
        sav_name(sta_path, EMU_FRAMES ? ".tstate" : ".state");   /* (a test run leaves the player's alone) */
        sd_mounted = !f_mount(&sdfs, "1:", 1);
    }
    sav_ready = size && sd_mounted;
    if (!sav_ready)
        return;
    FRESULT r = f_open(&f, sav_path, FA_READ);
    if (!r) {
        f_read(&f, ram, size, &br);
        f_close(&f);
    }
    gbe_sram_changed();
    dlog("emu: save file %s: %s (%u of %u bytes)", sav_path, r ? "none yet" : "loaded", (unsigned)br, size);
}

static int sav_store(void)
{
    static FIL f;
    uint32_t size;
    uint8_t *ram = gbe_sram(&size);
    UINT bw = 0;

    if (!sav_ready)
        return -1;
    FRESULT r = f_open(&f, sav_path, FA_WRITE | FA_CREATE_ALWAYS);
    if (!r) {
        r = f_write(&f, ram, size, &bw);
        FRESULT c = f_close(&f);
        r = r ? r : c;
    }
    fat_forget();                               /* the FAT changed under the reader's cache */
    romc.index = romc.cluster = 0;
    return r || bw != size ? -2 : 0;
}

/* ---- the whole machine: a .state file next to the ROM ---- */
static int sta_write(void *f, void *buf, uint32_t n)
{
    UINT bw = 0;
    return f_write(f, buf, n, &bw) || bw != n ? -1 : 0;
}

static int sta_read(void *f, void *buf, uint32_t n)
{
    UINT br = 0;
    return f_read(f, buf, n, &br) || br != n ? -1 : 0;
}

/* 0: the game goes on from its state; 1: there is none (or not one of this game and build);
 * -2: a damaged one, and the machine with it: start the game again */
static int sta_load(void)
{
    static FIL f;

    if (sd_mounted <= 0)
        return 1;
    FRESULT r = f_open(&f, sta_path, FA_READ);
    int e = 1;
    if (!r) {
        e = gbe_state_load(sta_read, &f);
        f_close(&f);
    }
    dlog("emu: state file %s: %s", sta_path, r ? "none yet" : !e ? "loaded" : e == -1 ? "not this game's or this build's" :
         "DAMAGED");
    return e == -1 ? 1 : e;
}

/* A state cut short would be refused at the next start, but it is not left on the card */
static int sta_store(void)
{
    static FIL f;

    if (sd_mounted <= 0)
        return -1;
    uint32_t t0 = millis();
    FRESULT r = f_open(&f, sta_path, FA_WRITE | FA_CREATE_ALWAYS);
    if (!r) {
        r = gbe_state_save(sta_write, &f) ? FR_DISK_ERR : FR_OK;
        FRESULT c = f_close(&f);
        r = r ? r : c;
        if (r)
            f_unlink(sta_path);
    }
    fat_forget();
    romc.index = romc.cluster = 0;
    dlog("emu: state written: %d, %u ms", r, millis() - t0);
    return r ? -2 : 0;
}

/* ---- the sound: each frame's 738 samples go a little ahead of where the audio DMA reads ----
 * The ring is core B's output ring (core B sleeps here; the driver's other ring lies in this
 * image's memory). The game runs by the timer and the output by the audio clock: the distance
 * between writing and reading is held near SND_AHEAD by sending a few samples twice or not at
 * all (at most 4 of 738, 0.5 %). Behind what is written the ring is silent, so a frame that comes
 * late is a gap and not old sound. */
#if EMU_SOUND
#define SND_FRAME (GBE_AUDIO_FRAMES * 4u)       /* bytes a frame: 16-bit left and right */
#define SND_AHEAD (3 * SND_FRAME)               /* 50 ms */
static uint32_t snd_buf[GBE_AUDIO_FRAMES + 4];
static uint32_t snd_us, snd_aligns, snd_more, snd_less, snd_hash = 2166136261u;
static int32_t snd_min, snd_max, snd_avg;      /* snd_avg: the distance over the last frames, times 16 */
static int snd_on;

static void snd_resume(void)
{
    if (snd_on)                                 /* a frame more: the first one is written when it has
                                                 * been run, and the distance is counted then */
        audio_stream_align(SND_AHEAD + SND_FRAME);
    snd_avg = (int32_t)SND_AHEAD * 16;
}

/* The wheel: the same volume as the music's, kept in the settings when the game is left */
static void snd_volume(int steps)
{
    int v = (int)settings.volume + steps;
    stats.n[SN_WHEEL] += (uint32_t)(steps < 0 ? -steps : steps);
    settings.volume = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
    if (snd_on)
        audio_volume((uint8_t)volume_att(settings.volume), 0);
}

static void snd_start(void)
{
#ifdef EMU_DAC_AP30
    dac = &dac_ap30;
#endif
    /* The ring is core B's output ring, in HIGHRAM1. After music the player leaves core B asleep
     * with that memory's clocks gated (hifi_sleep), and a chain of applications resets no clock:
     * the first write to the ring then never came back, and no game started while music played
     * (the user, 2026-11-22). With no music before, the clocks were on as the loader left them. */
    highram_on();
    audio_ring_direct(1);
    int r = audio_start(GBE_RATE, 1);
    snd_on = audio.on;
    dlog("emu: sound: audio start %d, ring %x + %u, output stage '%s', volume %u", r, audio.ring, audio.ring_size,
         dac->name, settings.volume);
    snd_volume(0);
    snd_resume();
    snd_min = 0x7fffffff;
    snd_max = -0x7fffffff;
}

/* Before anything that holds the game (the menu, a save): silence all around the ring */
static void snd_hush(void)
{
    if (snd_on)
        audio_zero_ahead(audio.ring_size - 8 * SND_FRAME);
}

static void snd_frame(void)
{
    uint32_t t0 = ticks();
    int n = GBE_AUDIO_FRAMES;

    gbe_audio((int16_t *)snd_buf);
    if (!snd_on)
        return;
#if EMU_FRAMES
    for (int i = 0; i < GBE_AUDIO_FRAMES; i++) {    /* as ap30-gb --sound counts: left, then right */
        snd_hash = (snd_hash ^ (snd_buf[i] & 0xffff)) * 16777619u;
        snd_hash = (snd_hash ^ (snd_buf[i] >> 16)) * 16777619u;
    }
#endif
    audio_update();
    int32_t fill = audio_fill();
    if (fill <= 0 || fill > (int32_t)(8 * SND_FRAME)) {     /* lost each other: start again */
        snd_resume();
        snd_aligns++;
        fill = (int32_t)SND_AHEAD;
    }
    if (fill < snd_min)
        snd_min = fill;
    if (fill > snd_max)
        snd_max = fill;
    /* drawn and undrawn frames take 20 and 9 ms: the distance swings by a frame and more, so
     * it is its mean that is steered, one sample for every 64 it is off, and left alone within
     * a quarter of a frame */
    snd_avg += fill - snd_avg / 16;
    int32_t off = (int32_t)SND_AHEAD - snd_avg / 16;
    int d = off > -(int32_t)SND_FRAME / 4 && off < (int32_t)SND_FRAME / 4 ? 0 : off / (4 * 64);
    d = d > 4 ? 4 : d < -4 ? -4 : d;
    if (d > 0) {                                /* longer: from the end, some samples twice */
        n += d;
        for (int j = n - 1; j >= 0; j--)
            snd_buf[j] = snd_buf[j * GBE_AUDIO_FRAMES / n];
        snd_more += (uint32_t)d;
    } else if (d < 0) {                         /* shorter: some left out */
        n += d;
        for (int j = 0; j < n; j++)
            snd_buf[j] = snd_buf[j * GBE_AUDIO_FRAMES / n];
        snd_less += (uint32_t)-d;
    }
    audio_write(snd_buf, (uint32_t)n * 4);
    audio_zero_ahead(2 * SND_FRAME);
    snd_us += ticks() - t0;
}
#else
static void snd_start(void) {}
static void snd_volume(int steps) { (void)steps; }
static void snd_resume(void) {}
static void snd_hush(void) {}
static void snd_frame(void) {}
#endif

/* The keys are one voltage on a ladder, and it takes a moment to travel: pressing Right (the
 * lowest) passes through every other key's band on the way down, letting go passes through
 * them on the way up. A band counts once it is read on two frames in a row; until then the
 * key before stays. (Found by the user's first game: keys firing that nobody pressed.) */
static int ladder_now(void)
{
    static int cur = KEY_NONE, cand = KEY_NONE;
    int k = key_ladder(adc_read(ADC_KEYS));
    if (k == cand && k != KEY_GAP)
        cur = k;
    cand = k;
    return cur;
}

/* The wheel's two lines must be looked at much more often than once a frame, or its steps are
 * missed (the user: "I could not adjust the sound level"): every millisecond, from the tick */
static volatile int wheel_turned;

static void wheel_tick(void)
{
    wheel_turned += wheel_steps();
}

static int wheel_take(void)
{
    __asm volatile ("cpsid i");
    int n = wheel_turned;
    wheel_turned = 0;
    __asm volatile ("cpsie i");
    return n;
}

/* A key already down when the game starts (the A that chose it) or when its menu closes (the A
 * of "Back to the game") is not the game's: the keys count again once all of them were free */
static int keys_wait_free = 1;

static uint8_t keys_now(void)
{
    int k = ladder_now();
    if (keys_wait_free) {
        if (k != KEY_NONE || key_ladder(adc_read(ADC_KEYS)) != KEY_NONE)
            return 0;                           /* (ladder_now() lags a frame behind the keys) */
        keys_wait_free = 0;
    }
    switch (k) {
    case KEY_RIGHT:  return GBE_RIGHT;
    case KEY_LEFT:   return GBE_LEFT;
    case KEY_UP:     return GBE_UP;
    case KEY_DOWN:   return GBE_DOWN;
    case KEY_A:      return GBE_A;
    case KEY_B:      return GBE_B;
    case KEY_START:  return GBE_START;
    case KEY_SELECT: return GBE_SELECT;
    }
    return 0;
}

/* ---- the menu on the wheel push: the game waits ---- */
#define C_MENU_BG  0x18e3u      /* dark grey-blue */
#define C_MENU_SEL 0xe443u      /* the player's orange */
#define MENU_X 48
#define MENU_Y 46
#define MENU_W 200
#define MENU_H 148
enum { M_RESUME, M_PICTURE, M_SAVE, M_AGAIN, M_LEAVE, M_COUNT };

#if EMU_FRAMES
static const char *menu_script = "DAAADAUUA";  /* tests: picture three times (as it was), save now, back */
#endif

/* One key press (its code once, when it goes down), the wheel push as B; KEY_NONE meanwhile */
static int menu_key(void)
{
#if EMU_FRAMES
    mdelay(100);
    switch (*menu_script ? *menu_script++ : 'B') {
    case 'U': return KEY_UP;
    case 'D': return KEY_DOWN;
    case 'A': return KEY_A;
    }
    return KEY_B;
#else
    static int last = KEY_NONE, push_last = 1;
    int k = key_ladder(adc_read(ADC_KEYS)), push = gpio_get(PIN_WHEEL_PUSH), r = KEY_NONE;
    mdelay(10);
    if (k != key_ladder(adc_read(ADC_KEYS)) || k == KEY_GAP)    /* the same twice: no bounce */
        return KEY_NONE;
    if (k != last && k != KEY_NONE)
        r = k;
    else if (push && !push_last)
        r = KEY_B;
    last = k;
    push_last = push;
    return r;
#endif
}

static void menu_draw(int sel, const char *note)
{
    char line[40];
    lcd_fill(MENU_X, MENU_Y, MENU_W, MENU_H, C_MENU_BG);
    text_draw(MENU_X + 12, MENU_Y + 8, gbe_title(), MENU_X + MENU_W - 8, DEV_GREY, C_MENU_BG);
    for (int i = 0; i < M_COUNT; i++) {
        uint16_t bg = i == sel ? C_MENU_SEL : C_MENU_BG, fg = i == sel ? 0x0000 : DEV_WHITE;
        int y = MENU_Y + 32 + i * 20;
        if (i == M_PICTURE)
            ksnprintf(line, sizeof line, "Picture: %s", modes[mode].name);
        else
            ksnprintf(line, sizeof line, "%s", i == M_RESUME ? "Back to the game" : i == M_SAVE ? "Save now" : i == M_AGAIN ? "Start again" :
                      "Leave the game");
        lcd_fill(MENU_X + 6, y - 2, MENU_W - 12, 20, bg);
        text_draw(MENU_X + 12, y, line, MENU_X + MENU_W - 12, fg, bg);
    }
    if (note)
        text_draw(MENU_X + 12, MENU_Y + MENU_H - 18, note, MENU_X + MENU_W - 8, DEV_GREY, C_MENU_BG);
}

static int start_game(int with_state);

/* 1: leave the game; 0: back to it (the picture is drawn again by the next frame) */
static int menu(void)
{
    int sel = 0, again = 0;
    const char *note = 0;
#if !EMU_FRAMES
    while (gpio_get(PIN_WHEEL_PUSH))            /* the push that opened it: let go first */
        wdt_kick();
#endif
    menu_draw(sel, note);
    for (;;) {
        int k = menu_key(), leave = -1, sure = again;
        wdt_kick();
        if (k == KEY_NONE)
            continue;
        again = 0;
        note = 0;
        if (k == KEY_UP)
            sel = (sel + M_COUNT - 1) % M_COUNT;
        else if (k == KEY_DOWN)
            sel = (sel + 1) % M_COUNT;
        else if (k == KEY_B)
            leave = 0;
        else if (k == KEY_A) {
            if (sel == M_RESUME)
                leave = 0;
            else if (sel == M_LEAVE)
                leave = 1;
            else if (sel == M_PICTURE) {
                set_mode((mode + 1) % MODE_COUNT);      /* (clears the panel: the game shows at the next frame) */
                settings.emu_mode = (uint8_t)mode;      /* written when the game is left */
            } else if (sel == M_SAVE) {
                int r = sav_store(), t = sta_store();   /* (no save memory, -1, is no fault) */
                note = r == -2 || t ? "NOT saved: card error" : "Saved: the game starts from here";
                dlog("emu: menu: save now: %d, state %d", r, t);
            } else if (sel == M_AGAIN && !sure) {
                again = 1;                      /* asked twice: what was not saved is lost */
                note = "A again: from the beginning";
            } else if (sel == M_AGAIN) {
                dlog("emu: menu: start again: %d", start_game(0));
                leave = 0;
            }
        }
        dlog("emu: menu: key %d, item %d, picture %s", k, sel, modes[mode].name);
        if (leave >= 0) {
            set_mode(mode);                     /* the menu wiped off */
            return leave;
        }
        menu_draw(sel, note);
    }
}

#if EMU_FRAMES
/* The scripted keys of the test: Start at frame 1000, then A now and then */
static uint8_t keys_script(uint32_t f)
{
    static const uint16_t a_at[] = { 1300, 1500, 1800, 2100, 2400 };
    if (f >= 1000 && f <= 1010)
        return GBE_START;
    for (unsigned i = 0; i < sizeof a_at / sizeof a_at[0]; i++)
        if (f >= a_at[i] && f <= a_at[i] + 10u)
            return GBE_A;
    return 0;
}
#endif

/* The game from its state when it has one and with_state says so, else from its beginning with
 * the cartridge's save memory, as a console switched on. 0, or gbe_start()'s error. */
static int start_game(int with_state)
{
    static const struct gbe_host host = { rom_read, on_line };

    for (;;) {
        int e = gbe_start(&host);
        if (e)
            return e;
        sav_load();
        if (!with_state || sta_load() >= 0)
            return 0;
        with_state = 0;                         /* a damaged state: the machine set up again */
    }
}

int main(void)
{

    clock_core_a_wait = EMU_WAIT;
    gbe_fastline = !EMU_CORE_LINES;
    dev_quiet = 1;                              /* straight to the game */
    dev_start("AP30 emulator " BUILD_ID, 1);
    dlog("emu: GRF_INTER_CON0 %08x (core A RAM wait cycle %s)", *(volatile uint32_t *)0x500100c4u,
         clock_core_a_wait ? "on" : "off");
    int sr = sd_present() ? sd_init() : -1, ms = sd.ready ? fat_mount_sd() : -1, fr = ms ? -9 : find_rom();
    dlog("emu: card %d, volume %d, rom %d: %s, %u bytes", sr, ms, fr, fr ? "-" : rom_name, fr ? 0 : romf.size);
    if (fr) {
        dev_card("Games", "No game found", -1, "Put .gb or .gbc files in /ROMS");
        mdelay(3000);
        dev_end();
    }
    uint32_t t0 = ticks();
    int e = start_game(!EMU_FRAMES);            /* (a test run is the same run every time) */
    dlog("emu: start %d in %u us: '%s', %s", e, ticks() - t0, e ? "-" : gbe_title(),
         e ? "-" : gbe_is_color() ? "Game Boy Color" : "Game Boy");
    if (e) {
        dev_card("Games", "This game cannot be run", -1, rom_name);
        mdelay(3000);
        dev_end();
    }
    int se = settings_load();                   /* the picture's size is the user's choice */
    dlog("emu: settings %d, picture %u", se, settings.emu_mode);
    int st = stats_load();                      /* (svc/stats.h: the time in games, for Diagnostics) */
    stats_count(SN_GAMES);
    dlog("emu: statistics %d", st);
    set_mode(se ? EMU_MODE : settings.emu_mode);
    snd_start();
    lcd_backlight(1);
    tick_hook = wheel_tick;

    uint32_t frame = 0, drawn = 0, t_emu = 0, t_draw = 0, next = ticks(), late_max = 0, t_run = millis();
    uint32_t win_emu = 0, win_draw = 0, win_drawn = 0, win_t = millis(), push_t = 0;
    uint32_t sav_dirty_t = 0, sav_writes = 0, stats_t = millis(), stats_kept = millis();
    int sav_dirty = 0;
    int skip = 0;
    for (;;) {
        uint8_t keys = keys_now();
#if EMU_FRAMES
        keys |= keys_script(frame);
        shot_now = frame == EMU_SHOT_FRAME;
        if (frame >= EMU_FRAMES)
            break;
#endif
        int turned = wheel_take();
        if (turned)
            snd_volume(turned);
        int want_menu = 0;
        if (!gpio_get(PIN_WHEEL_PUSH))
            push_t = millis();
        else if (millis() - push_t > 60)
            want_menu = 1;
#if EMU_FRAMES
        want_menu = frame == 300;               /* tests: the menu by script */
#endif
        if (want_menu) {
            snd_hush();
            int leave = menu();
            snd_resume();
            if (leave)
                break;
            keys_wait_free = 1;
            push_t = millis();
            next = ticks();                     /* the game takes up where it was: no catching up */
        }

        /* a frame is drawn unless we are late; never more than 3 in a row undrawn */
        uint32_t now = ticks();
        int32_t late = (int32_t)(now - next);
        int draw = late < (int32_t)FRAME_US || skip >= 3 || EMU_PROFILE;
#if EMU_FRAMES
        draw |= shot_now;
#endif
        uint32_t f0 = ticks();
        gbe_frame(keys, draw);
        uint32_t dt = ticks() - f0;
        snd_frame();
        if (draw) {
            t_draw += dt;
            win_draw += dt;
            drawn++;
            win_drawn++;
            skip = 0;
        } else {
            t_emu += dt;
            win_emu += dt;
            skip++;
        }
        frame++;
        next += FRAME_US;
        late = (int32_t)(ticks() - next);
        if (late > (int32_t)late_max)
            late_max = (uint32_t)late;
        if (late < 0)
            while ((int32_t)(ticks() - next) < 0)       /* early: wait for the frame's time */
                ;
        else if (late > 5 * (int32_t)FRAME_US)
            next = ticks();                             /* hopelessly late: start counting again */
        /* the save RAM goes to its file once the game has left it alone for 2 s */
        if (gbe_sram_changed()) {
            sav_dirty = 1;
            sav_dirty_t = millis();
        } else if (sav_dirty && millis() - sav_dirty_t > 2000) {
            sav_dirty = 0;
            snd_hush();
            if (!sav_store())
                sav_writes++;
            sta_store();                        /* or a start from an older state would undo the game's save */
            snd_resume();
            next = ticks();                     /* (the write took a moment: no catching up) */
        }
        if (millis() - stats_t >= 500) {        /* the screen is lit all through a game; Bluetooth stays as
                                                 * the player left it (its link is not known here) */
            stats_t = millis();
            stats_tick(1u << ST_ON | 1u << ST_EMU | 1u << ST_SCREEN | (settings.bt_on ? 1u << ST_BT_ON : 0) |
                       (vbus() ? 1u << ST_CABLE | (!gpio_get(PIN_CHARGING) ? 1u << ST_CHARGING : 0) : 0), battery_mv(), stats_t);
            if (!EMU_FRAMES && stats_t - stats_kept >= 300000) {   /* every 5 minutes (a write is a hitch in the sound) */
                stats_kept = stats_t;
                snd_hush();
                stats_save();
                snd_resume();
                next = ticks();
            }
        }
        wdt_kick();
        if (frame % 600 == 0) {
            uint32_t ms_ = millis() - win_t, und = 600 - win_drawn;
            dlog("emu: frames %u-%u in %u ms (%u.%u fps), %u drawn at %u us, %u not drawn at %u us; banks %u loaded",
                 frame - 600, frame, ms_, 600000 / ms_, (6000000 / ms_) % 10, win_drawn,
                 win_drawn ? win_draw / win_drawn : 0, und, und ? win_emu / und : 0, gbe_bank_loads);
#if EMU_SOUND
            dlog("emu: sound: %u us a frame; distance %d to %d bytes; %u samples added, %u left out; started again %u "
                 "times; underruns: ring %u, i2s %u", snd_us / 600, (int)snd_min, (int)snd_max, snd_more, snd_less,
                 snd_aligns, audio.ring_ur, audio.i2s_ur);
            snd_us = snd_more = snd_less = 0;
            snd_min = 0x7fffffff;
            snd_max = -0x7fffffff;
#endif
            win_emu = win_draw = win_drawn = 0;
            win_t = millis();
        }
    }
#if EMU_SOUND
    audio_update();
    dlog("emu: sound: started again %u times; underruns: ring %u, i2s %u; every sample hashed: %08x", snd_aligns,
         audio.ring_ur, audio.i2s_ur, snd_hash);
    audio_stop();
#endif
    uint32_t total = millis() - t_run;
    dlog("emu: %u frames in %u ms: %u.%u fps; %u drawn (%u us each), %u not drawn (%u us each); worst lateness %u us",
         frame, total, frame * 1000 / (total + 1), (frame * 10000 / (total + 1)) % 10, drawn, drawn ? t_draw / drawn : 0,
         frame - drawn, frame - drawn ? t_emu / (frame - drawn) : 0, late_max);
    if (sav_dirty || gbe_sram_changed())
        if (!sav_store())
            sav_writes++;
    sta_store();                                /* where the player was: the next start is from here */
    dlog("emu: bank cache: %u loads, %u hits; save file written %u times", gbe_bank_loads, gbe_bank_hits, sav_writes);
#if EMU_FRAMES
    {
        static FATFS fs;
        static FIL f;
        UINT bw;
        FRESULT r = f_mount(&fs, "0:", 1);
        if (!r)
            r = f_open(&f, "0:/AP30/emushot.bin", FA_WRITE | FA_CREATE_ALWAYS);
        if (!r) {
            r = f_write(&f, shotbuf, sizeof shotbuf, &bw);
            f_close(&f);
        }
        f_mount(0, "0:", 0);
        dlog("emu: frame %u written to /AP30/emushot.bin: %d", (unsigned)EMU_SHOT_FRAME, r);
        if (EMU_PROFILE == 1)
            dlog("emu: every line of the run hashed: %08x (%s line drawing)", pic_hash, gbe_fastline ? "our" : "the core's");
    }
#endif
    if (!se)                                    /* (never over a file that could not be read) */
        dlog("emu: settings saved: %d", settings_save());
    if (!EMU_FRAMES)                            /* (a test run is not a game played) */
        dlog("emu: statistics saved: %d", stats_save());
    /* A game chosen in the player's list goes back to that list (a test run of EMU_FRAMES on
     * USB power ends in the loader instead, for its log, unless EMU_BACK asks for the way back) */
    if (BOOT_BLOCK->magic == BOOT_MAGIC && (!vbus() || (from_player && (!EMU_FRAMES || EMU_BACK))))
        dev_chain("main", from_player ? "games" : 0);
    dev_end();
}
