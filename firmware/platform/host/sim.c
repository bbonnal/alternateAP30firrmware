/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* PC simulator of the AP30's screen and controls: the same UI code and the same LVGL port as
 * the device, with the panel, the key ladder, the wheel and the clock replaced here.
 *
 * Headless and deterministic: time only moves when the script says so. Commands, one per line
 * on stdin or in the file given as argument:
 *     key <UP|DOWN|LEFT|RIGHT|A|B|START|SELECT> [ms]   press for ms (default 80), then release
 *     wheel <n>                                        n steps, negative = counter-clockwise
 *     wait <ms>
 *     push                                             the wheel pushed briefly: screen off / on
 *     offnote <1|0>                                    the wheel held a second: "Powering off" shown, or gone
 *     shot <file.ppm>                                  the screen as a PPM picture
 *     text                                             the texts on the screen, one per line, to stdout
 *     bt <frame>                                       the made-up Bluetooth module says this (CP, CC, CA, CB...)
 *     bt drop | bt incoming | bt dead                  its link drops; a device connects to it; it stops answering
 *     mem                                              LVGL's memory: free now, largest free piece, least ever free
 *     eq                                               the curve the "player" was last given, to stdout
 *     bt state                                         the link's state and what the module was sent, to stdout
 * Options: --int IMAGE and --card IMAGE give the two volumes as disk images (the library is
 * read from them).
 * The bezel's round corners are drawn over the picture (--no-bezel: the whole panel).
 * With --window the screen is also shown in an SDL window, scaled, in real time, and the PC
 * keyboard drives it: arrows, X = A, Z = B, Enter = Start, Backspace = Select, +/- = wheel,
 * P = the wheel pushed briefly. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board_ap30.h"
#include "app.h"
#include "pad.h"
#include "bt_link.h"
#include "btui.h"
#include "eqscreen.h"
#include "eq_feed.h"
#include "lvgl.h"
#include "screen.h"
#include "settings.h"
#include "stats.h"
#include "diagpage.h"
#include "fat.h"
#include "host_port.h"
#include "libopen.h"
#include "svcport.h"
#include "lcd.h"
#include "lv_port.h"
#ifdef SIM_SDL
#include <SDL2/SDL.h>
#endif

/* ---- the panel: a frame memory with a window, as the JD9853 ---- */
static uint16_t fb[LCD_H][LCD_W];
static int wx0, wy0, wx1, wy1, wx, wy, hi_byte = -1;

void lcd_window(int x0, int y0, int x1, int y1)
{
    wx0 = wx = x0;
    wy0 = wy = y0;
    wx1 = x1;
    wy1 = y1;
    hi_byte = -1;
}

void lcd_bytes(const uint8_t *p, uint32_t n)
{
    while (n--) {
        if (hi_byte < 0) {
            hi_byte = *p++;
            continue;
        }
        uint16_t px = (uint16_t)(hi_byte << 8 | *p++);
        hi_byte = -1;
        if (wy <= wy1 && wx >= 0 && wx < LCD_W && wy >= 0 && wy < LCD_H)
            fb[wy][wx] = px;
        if (++wx > wx1) {
            wx = wx0;
            wy++;
        }
    }
}

/* ---- time, keys, wheel ---- */
static uint32_t now_ms;
static int use_app;

/* A stand-in for the player: it only counts time, three minutes a track */
static uint32_t fq[512], fq_n, fq_pos, f_t0, f_paused_at;
static int f_state;
uint32_t millis(void);

static int f_start(const uint32_t *t, uint32_t n, uint32_t at)
{
    fq_n = n > 512 ? 512 : n;
    memcpy(fq, t, fq_n * 4);
    fq_pos = at;
    f_t0 = millis();
    f_state = 1;
    return 0;
}

static void f_toggle(void)
{
    if (f_state == 1) {
        f_state = 2;
        f_paused_at = millis();
    } else if (f_state == 2) {
        f_state = 1;
        f_t0 += millis() - f_paused_at;
    }
}

static void f_next(void)
{
    if (f_state && fq_n) {
        fq_pos = fq_pos + 1 < fq_n ? fq_pos + 1 : 0;
        f_t0 = millis();
        f_state = 1;
    }
}

static void f_prev(void)
{
    if (f_state) {
        if (fq_n && millis() - f_t0 < 3000)
            fq_pos = fq_pos ? fq_pos - 1 : fq_n - 1;
        f_t0 = millis();
        f_state = 1;
    }
}

static void f_volume(int v) { (void)v; }

static void f_get(int *state, uint32_t *track, uint32_t *ms, uint32_t *len)
{
    uint32_t t = f_state == 2 ? f_paused_at - f_t0 : millis() - f_t0;
    if (f_state == 1 && t >= 180000 && fq_pos + 1 < fq_n)      /* (at its end the queue does not go round) */
        f_next();
    *state = f_state;
    *track = fq_n ? fq[fq_pos] : 0;
    *ms = f_state ? t : 0;
    *len = 180000;
}

static void f_info(uint32_t *pos, uint32_t *count, uint32_t *rate, uint32_t *bps)
{
    *pos = fq_pos;
    *count = fq_n;
    *rate = 44100;
    *bps = 16;
}

static void f_seek(int32_t d)
{
    uint32_t t = f_state == 2 ? f_paused_at - f_t0 : millis() - f_t0;
    int32_t to = (int32_t)t + d;
    to = to < 0 ? 0 : to > 178000 ? 178000 : to;
    f_t0 += t - (uint32_t)to;
}

static void f_mode(int m) { (void)m; }

static uint32_t f_next_track(void)
{
    return f_state && fq_pos + 1 < fq_n ? fq[fq_pos + 1] : 0xffffffffu;
}

static const struct app_player fake_player = { f_start, f_toggle, f_next, f_prev, f_volume, f_get, f_info, f_seek,
                                               f_mode, f_next_track };


/* ---- a made-up Bluetooth module (as platform/host/bttest.c's: what stock expects and what the
 * real one answered): three devices to find; the headphones connect in 4 s, the car in 40 s (a
 * prompt to accept), the one without a name refuses ---- */
enum { M_IDLE, M_SCAN, M_LINK, M_CONN };
static const struct bt_dev m_devs[3] = {
    { { 0x11, 0x22, 0x43, 0x44, 0x55, 0x66 }, "WH-1000XM4" },
    { { 0xa0, 0xb1, 0xc2, 0xd3, 0xe4, 0xf5 }, "" },
    { { 0x00, 0x1e, 0xae, 0x10, 0x20, 0x30 }, "Car-Kit" },
};
static struct {
    int powered, state, dead, link_ok, peer;
    uint32_t link_at;
    char sent[400];
} mod;
static struct { uint32_t at; uint8_t b[80]; int n; } m_out[16];
static int m_outn;

static void m_reply_at(uint32_t at, const void *b, int n)
{
    if (m_outn < 16 && !mod.dead) {
        m_out[m_outn].at = at;
        memcpy(m_out[m_outn].b, b, (size_t)n);
        m_out[m_outn++].n = n;
    }
}

static void m_reply(uint32_t in_ms, const char *t)
{
    m_reply_at(millis() + in_ms, t, (int)strlen(t));
}

static void m_reply_dev(uint32_t in_ms, const char *head, const struct bt_dev *d, const char *tail)
{
    uint8_t b[80];
    int n = sprintf((char *)b, "%s%02d", head, 6 + (int)strlen(d->name));
    memcpy(b + n, d->addr, 6);
    n += 6;
    n += sprintf((char *)b + n, "%s%s", d->name, tail);
    m_reply_at(millis() + in_ms, b, n);
}

static void m_power(int on)
{
    if (on == 2)                                /* (asked whether it is still on: a process just started
                                                 * has a module that is off, and says nothing) */
        return;
    mod.powered = on != 0;
    mod.state = M_IDLE;
    m_outn = 0;
    if (on)
        m_reply(1300, "CV13");
    snprintf(mod.sent + strlen(mod.sent), sizeof mod.sent - strlen(mod.sent), on ? " on" : " off");
}

static void m_send(const uint8_t *p, uint32_t n)
{
    if (!mod.powered)
        return;
    if (p[1] != 'Q')                            /* (the polls would fill the record) */
        snprintf(mod.sent + strlen(mod.sent), sizeof mod.sent - strlen(mod.sent), " %c%c", p[1],
                 p[1] == 'Y' ? (p[3] ? '+' : '-') : n == 10 ? '6' : '0');
    switch (p[1]) {
    case 'Q':
        if (mod.state == M_CONN)
            m_reply_dev(100, "CQO", &m_devs[mod.peer], "OK");
        else
            m_reply(100, mod.state == M_SCAN ? "CQSOK" : mod.state == M_LINK ? "CQLOK" : "CQIOK");
        break;
    case 'S':
        mod.state = M_SCAN;
        m_reply(100, "CKKK");
        for (int i = 0; i < 3; i++)
            m_reply_dev(1500 + 1500 * (uint32_t)i, "CS", &m_devs[i], "");
        m_reply(12000, "CSEN");
        break;
    case 'P':
        mod.state = M_IDLE;
        m_outn = 0;
        m_reply(100, "CKKKCPOK");
        break;
    case 'L':
        mod.peer = 0;
        for (int i = 0; i < 3; i++)
            if (n == 10 && !memcmp(p + 4, m_devs[i].addr, 6))
                mod.peer = i;
        mod.state = M_LINK;
        mod.link_ok = mod.peer != 1;
        mod.link_at = millis() + (mod.peer == 2 ? 40000 : mod.peer == 1 ? 5000 : 4000);
        m_reply(100, "CKKK");
        break;
    case 'T':
        mod.state = M_IDLE;
        m_reply(100, "CKKKCTOK");
        break;
    case 'Y':
        m_reply(100, "CKKK");
        break;
    }
}

static const struct app_bt fake_bt = { m_power, m_send };

static void f_loader(void)
{
    printf("loader asked\n\n");
}

static void m_service(void)
{
    if (mod.powered && mod.state == M_LINK && millis() >= mod.link_at) {
        mod.state = mod.link_ok ? M_CONN : M_IDLE;
        m_reply(0, mod.link_ok ? "CLOK" : "CLER");
        if (mod.link_ok)
            m_reply(300, "CHOK");
    }
    for (int i = 0; i < m_outn;)
        if (m_out[i].at <= millis()) {
            int n = m_out[i].n;
            uint8_t b[80];
            memcpy(b, m_out[i].b, (size_t)n);
            memmove(&m_out[i], &m_out[i + 1], sizeof m_out[0] * (size_t)(m_outn - i - 1));
            m_outn--;
            btui_rx(b, (uint32_t)n);
        } else
            i++;
    btui_service();
}

static int m_script(const char *what)
{
    const struct bt_status *s = bt_get();
    if (!strcmp(what, "state")) {
        printf("bt %s error=%d peer=%s incoming=%d streaming=%d found=%d unknown=%u sent:%s\n\n", bt_state_name(s->state),
               (int)s->error, s->have_peer ? s->peer.name : "-", s->incoming, s->streaming, s->nfound,
               (unsigned)s->unknown, mod.sent);
        mod.sent[0] = 0;
    } else if (!strcmp(what, "drop")) {
        mod.state = M_IDLE;
    } else if (!strcmp(what, "incoming")) {     /* the car starts it; accepted on our side after 20 s */
        mod.state = M_LINK;
        mod.peer = 2;
        mod.link_ok = 1;
        mod.link_at = millis() + 20000;
    } else if (!strcmp(what, "dead")) {
        mod.dead = 1;
        m_outn = 0;
    } else if (what[0] == 'C' && mod.powered) {
        m_reply(0, what);
    } else {
        return -1;
    }
    return 0;
}

/* A stand-in for the equaliser in the sound path: it keeps the curve it was given */
static struct eq_curve eq_given;
static int eq_times;

static uint32_t eq_ctl_seq;                     /* the two fields of the control block */
static struct eq_coefs eq_ctl;

static void f_eq(const struct eq_curve *c)
{
    eq_given = *c;
    eq_times++;
    eqf_curve(c);
}

/* The texts of the labels on the screen, top to bottom as the objects were made */
static void texts(lv_obj_t *o)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return;
    if (lv_obj_check_type(o, &lv_label_class) && lv_label_get_text(o)[0])
        printf("| %s\n", lv_label_get_text(o));
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        texts(lv_obj_get_child(o, (int32_t)i));
}

static void wheel(int steps)
{
    if (use_app)
        app_wheel(steps);
}

static int key_down = KEY_NONE, wheel_a, wheel_b;

uint32_t millis(void) { return now_ms; }

unsigned adc_read(int ch)
{
    static const unsigned level[] = { 1023, 0, 122, 244, 369, 492, 616, 740, 864, 1023 };
    static const int order[] = { KEY_NONE, KEY_RIGHT, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_SELECT, KEY_START,
                                 KEY_B, KEY_A, KEY_GAP };
    if (ch != ADC_KEYS)
        return 0;
    for (unsigned i = 0; i < sizeof order / sizeof order[0]; i++)
        if (order[i] == key_down)
            return level[i];
    return 1023;
}

int gpio_get(int bank, int pin)
{
    if (bank == 2 && pin == 0)
        return wheel_a;
    if (bank == 2 && pin == 9)
        return wheel_b;
    return 0;
}

static void step(uint32_t ms)
{
    static uint32_t t_tick;
    while (ms) {
        uint32_t d = ms > 5 ? 5 : ms;
        now_ms += d;
        ms -= d;
        if (use_app > 0 && now_ms - t_tick >= 500) {
            t_tick = now_ms;
            app_tick();
        }
        if (use_app > 0)
            m_service();
        if (screen_service())
            lv_timer_handler();
    }
}

static int key_by_name(const char *s)
{
    static const char *const n[] = { "", "RIGHT", "UP", "LEFT", "DOWN", "START", "SELECT", "B", "A" };
    static const int k[] = { KEY_NONE, KEY_RIGHT, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_START, KEY_SELECT, KEY_B, KEY_A };
    for (unsigned i = 1; i < sizeof n / sizeof n[0]; i++)
        if (!strcmp(s, n[i]))
            return k[i];
    return -1;
}

static int show_bezel = 1;

/* Hidden by the bezel? (its corners: lcd.h) */
static int masked(int x, int y)
{
    int d = y < LCD_H - 1 - y ? y : LCD_H - 1 - y, e = x < LCD_W - 1 - x ? x : LCD_W - 1 - x;
    return show_bezel && e < lcd_corner_inset(d);
}

static int shot(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    fprintf(f, "P6\n%d %d\n255\n", LCD_W, LCD_H);
    for (int y = 0; y < LCD_H; y++)
        for (int x = 0; x < LCD_W; x++) {
            uint16_t p = fb[y][x];
            unsigned char rgb[3] = { (unsigned char)((p >> 11) * 255 / 31), (unsigned char)(((p >> 5) & 63) * 255 / 63),
                                     (unsigned char)((p & 31) * 255 / 31) };
            if (!screen_lit())
                rgb[0] = rgb[1] = rgb[2] = 0;           /* the light is off */
            if (masked(x, y))
                rgb[0] = rgb[1] = rgb[2] = 0x58;        /* the bezel */
            fwrite(rgb, 1, 3, f);
        }
    return fclose(f);
}

/* Diagnostics' readings: a battery on its own, the key held, the rest as on the device */
static void f_diag(struct diag_in *d)
{
    *d = (struct diag_in){ .mv = 3850, .key = key_down, .raw = key_down == KEY_NONE ? 1023 : 300, .card_slot = 1, .card_ok = 1,
                           .card_mib = 30436, .grf = { 1, 0x20, 0x40 }, .mhz = 200, .dma = 1, .tries = 1 };
}

/* "stats demo": counts of a few weeks and a battery 7 h 20 into a charge, to look at */
static void stats_demo(void)
{
    static const uint32_t t[ST_TIMES] = { 412345, 251020, 120400, 190777, 140321, 40211, 98012, 60122, 30400 };
    static const uint32_t n[SN_COUNTS] = { 57, 1834, 23410, 6021, 33, 12 };
    memcpy(stats.t, t, sizeof t);
    memcpy(stats.n, n, sizeof n);
    stats.log_step = 240;
    stats.log_n = 110;
    for (int i = 0; i < stats.log_n; i++) {     /* a quick first drop, a long plateau, a knee */
        int mv = 4150 - i * 5 - (i < 10 ? i * 6 : 60) - (i > 95 ? (i - 95) * (i - 95) : 0) + (i * 37 % 11) - 5;
        stats.log[i] = (uint16_t)mv;
        if (mv > stats.cyc_max_mv)
            stats.cyc_max_mv = (uint16_t)mv;
    }
    stats.cyc_on = 26400;
    stats.cyc_play = 15900;
    stats.prev_on = 50520;
    stats.prev_first_mv = 4146;
    stats.prev_last_mv = 3415;
}

static int run_line(char *line)
{
    char a[64] = "", b[256] = "";
    int n = sscanf(line, "%63s %255s", a, b);
    long v = 0;
    char *third = NULL;
    if (n >= 2 && (third = strstr(line, b)) && sscanf(third + strlen(b), "%ld", &v) != 1)
        v = 0;
    if (n < 1 || a[0] == '#')
        return 0;
    if (!strcmp(a, "key") && n == 2) {
        int k = key_by_name(b);
        if (k < 0) {
            fprintf(stderr, "sim: unknown key %s\n", b);
            return -1;
        }
        key_down = k;
        step(v > 0 ? (uint32_t)v : 80);
        key_down = KEY_NONE;
        step(60);
    } else if (!strcmp(a, "wheel") && n == 2) {
        int steps = atoi(b);
        wheel(steps);
        step(20);
    } else if (!strcmp(a, "offnote") && n == 2) {      /* the wheel held a second: "Powering off" (1), let go (0) */
        app_powering_off(atoi(b));
        step(20);
    } else if (!strcmp(a, "push") && n == 1) {  /* the wheel pushed briefly */
        screen_push();
        step(20);
    } else if (!strcmp(a, "wait") && n == 2) {
        step((uint32_t)atoi(b));
    } else if (!strcmp(a, "text") && n == 1) {
        texts(lv_screen_active());
        if (pad_visible()) {                    /* a page draws its texts itself: what it says it shows,
                                                 * its items one a line, "name=value" as two lines */
            static char d[1024];
            char *p, *q;
            pad_describe(d, sizeof d);
            printf("| (page)\n| (top bar)\n| (key bar)\n");      /* (three lines, as a list's bars give) */
            p = strrchr(d, '|');
            p = p ? p + 2 : d;
            while (*p) {
                q = p;
                while (*q && strncmp(q, " / ", 3) && strncmp(q, "] ", 2))
                    q++;
                if (*p == '[')
                    p++;
                printf("| ");
                for (; p < q; p++)
                    if (*p == '=')
                        printf("\n| ");
                    else
                        putchar(*p);
                printf("\n");
                p = *q == ']' ? q + 2 : *q ? q + 3 : q;
            }
        }
        printf("\n");
    } else if (!strcmp(a, "pad") && n == 1) {   /* the page shown (ui/pad.h), as text */
        static char d[1024];
        pad_describe(d, sizeof d);
        printf("%s\n\n", d);
    } else if (!strcmp(a, "mem") && n == 1) {
        lv_mem_monitor_t m;
        lv_mem_monitor(&m);
        printf("mem free %u, largest %u, used at most %u of %u\n\n", (unsigned)m.free_size, (unsigned)m.free_biggest_size,
               (unsigned)m.max_used, (unsigned)m.total_size);
    } else if (!strcmp(a, "eq") && n == 1) {
        printf("eq given %d times, %d bands:", eq_times, eq_given.n);
        for (int i = 0; i < eq_given.n; i++)
            printf(" %u/%d", eq_given.band[i].freq_hz, eq_given.band[i].gain_tdb);
        printf("\n");
        printf("eq chain: seq %u, %u filters, state %d\n\n", (unsigned)eq_ctl_seq, (unsigned)eq_ctl.n, eqf_state());
    } else if (!strcmp(a, "eq") && n == 2 && !strcmp(b, "rate")) {    /* a track of this rate plays (0: none) */
        eqf_track((uint32_t)v);
        step(600);
    } else if (!strcmp(a, "bt") && n == 2 && use_app > 0 && !m_script(b)) {
        step(20);
    } else if (!strcmp(a, "stats") && n == 2 && !strcmp(b, "demo")) {
        stats_demo();
        step(20);
    } else if (!strcmp(a, "shot") && n == 2) {
        if (shot(b))
            fprintf(stderr, "sim: cannot write %s\n", b);
    } else {
        fprintf(stderr, "sim: bad command: %s", line);
        return -1;
    }
    return 0;
}

#ifdef SIM_SDL
static int window_loop(int scale)
{
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window *w = SDL_CreateWindow("AP30 simulator", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                     LCD_W * scale, LCD_H * scale, 0);
    SDL_Renderer *r = SDL_CreateRenderer(w, -1, 0);
    SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, LCD_W, LCD_H);
    for (int run = 1; run;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT)
                run = 0;
            if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
                int k = KEY_NONE;
                switch (e.key.keysym.sym) {
                case SDLK_UP: k = KEY_UP; break;
                case SDLK_DOWN: k = KEY_DOWN; break;
                case SDLK_LEFT: k = KEY_LEFT; break;
                case SDLK_RIGHT: k = KEY_RIGHT; break;
                case SDLK_x: k = KEY_A; break;
                case SDLK_z: k = KEY_B; break;
                case SDLK_RETURN: k = KEY_START; break;
                case SDLK_BACKSPACE: k = KEY_SELECT; break;
                case SDLK_ESCAPE: run = 0; break;
                case SDLK_p:
                    if (e.type == SDL_KEYDOWN) screen_push();
                    break;
                case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS:
                    if (e.type == SDL_KEYDOWN) wheel(1);
                    break;
                case SDLK_MINUS: case SDLK_KP_MINUS:
                    if (e.type == SDL_KEYDOWN) wheel(-1);
                    break;
                }
                if (k != KEY_NONE)
                    key_down = e.type == SDL_KEYDOWN ? k : KEY_NONE;
            }
            if (e.type == SDL_MOUSEWHEEL)
                wheel(e.wheel.y);
        }
        step(5);
        static uint16_t view[LCD_H][LCD_W];
        for (int y = 0; y < LCD_H; y++)
            for (int x = 0; x < LCD_W; x++)
                view[y][x] = masked(x, y) ? 0x5acb : screen_lit() ? fb[y][x] : 0;
        SDL_UpdateTexture(t, NULL, view, LCD_W * 2);
        SDL_RenderClear(r);
        SDL_RenderCopy(r, t, NULL, NULL);
        SDL_RenderPresent(r);
        SDL_Delay(5);
    }
    SDL_Quit();
    return 0;
}
#endif

int main(int argc, char **argv)
{
    const char *script = NULL, *img_int = NULL, *img_card = NULL;
    int window = 0, scale = 3, rw = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--window"))
            window = 1;
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc)
            scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--int") && i + 1 < argc)
            img_int = argv[++i];
        else if (!strcmp(argv[i], "--card") && i + 1 < argc)
            img_card = argv[++i];
        else if (!strcmp(argv[i], "--rw"))     /* the internal image may be written (settings, favourites) */
            rw = 1;
        else if (!strcmp(argv[i], "--no-bezel"))
            show_bezel = 0;
        else
            script = argv[i];
    }
    lv_port_init();
    {
        int lib = -9;
        host_log_quiet = 1;
        if (img_int && !host_open_image(0, img_int, rw) && !fat_mount(svc_int_base())) {
            if (img_card && !host_open_image(1, img_card, 0))
                fat_mount_sd();
            lib = svc_library_open();
            settings_load();
        }
        if (img_int)
            fprintf(stderr, "sim: library %s (%d)\n", lib ? "not open" : "open", lib);
        use_app = 1;
        app_player = &fake_player;
        app_bt = &fake_bt;
        diag_read = f_diag;
        app_loader = f_loader;
        eqf_target(&eq_ctl_seq, &eq_ctl);
        app_eq = f_eq;
        app_eq_state = eqf_state;
        app_build = "simulator";
        app_start(lib == 0);
        app_battery(3850, 0);
    }
    step(100);
    if (window) {
#ifdef SIM_SDL
        return window_loop(scale);
#else
        fprintf(stderr, "sim: built without SDL2\n");
        return 2;
#endif
    }
    (void)scale;
    FILE *in = script ? fopen(script, "r") : stdin;
    if (!in) {
        perror(script);
        return 2;
    }
    char line[512];
    int bad = 0;
    while (fgets(line, sizeof line, in))
        bad |= run_line(line);
    return bad ? 1 : 0;
}
