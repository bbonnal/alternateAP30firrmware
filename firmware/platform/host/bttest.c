/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth frame decoder and link (svc/bt_proto.c, svc/bt_link.c) against a scripted
 * module, in made-up time. The module's side follows what the stock firmware expects and what
 * the real module answered on the device (docs/hardware-log.md): "CV13" 1.3 s after power-on,
 * "CKKK" 100 ms after a command, "CQIOK" / "CQLOK" to a state poll.
 *   ap30-bttest [fuzz rounds [seed]] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bt_link.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

/* ---- the made-up module ---- */
enum { M_IDLE, M_SCAN, M_LINK, M_CONN };
static struct {
    int powered, state, answers, splits;
    uint32_t on_at;
    int link_ms, link_ok;       /* a connection attempt lasts this long, then succeeds or not */
    uint32_t link_at;
    uint8_t peer[6];
    char sent[8192][12];        /* commands received, as text ("CL06" and the address's ends in hex) */
    int nsent;
    int power_ons, power_offs;
    uint32_t deaf_until;        /* started by its pin alone: nothing is answered before it is ready */
} mod;
static uint32_t now;
static struct { uint32_t at; uint8_t b[80]; int n; } outq[32];
static int outn;
static int events[8], last_unknown_type;

static void reply_at(uint32_t at, const void *b, int n)
{
    if (outn < 32) {
        outq[outn].at = at;
        memcpy(outq[outn].b, b, (size_t)n);
        outq[outn++].n = n;
    }
}

static void reply(const char *s)
{
    reply_at(now + 100, s, (int)strlen(s));
}

static void reply_dev(const char *head, const uint8_t *addr, const char *name, const char *tail)
{
    uint8_t b[80];
    int n = sprintf((char *)b, "%s%02d", head, 6 + (int)strlen(name));
    memcpy(b + n, addr, 6);
    n += 6;
    n += sprintf((char *)b + n, "%s%s", name, tail);
    reply_at(now + 100, b, n);
}

static const uint8_t A1[6] = { 0x11, 0x22, 0x43, 0x44, 0x55, 0x66 };     /* (0x43 is 'C') */
static const uint8_t A2[6] = { 0xa0, 0xb1, 0xc2, 0xd3, 0xe4, 0xf5 };

static void m_power(int on)
{
    if (on == 2) {                              /* the lines only: a module that is on keeps what it has,
                                                 * one that is off starts (the pin is driven high) */
        if (!mod.powered && mod.answers) {
            reply_at(now + 1300, "CV13", 4);
            mod.deaf_until = now + 1300;
        }
        mod.powered = 1;
        return;
    }
    outn = 0;
    mod.deaf_until = 0;
    mod.powered = on;
    mod.state = M_IDLE;
    if (on) {
        mod.on_at = now;
        mod.power_ons++;
        if (mod.answers)
            reply_at(now + 1300, "CV13", 4);
    } else {
        mod.power_offs++;
        outn = 0;
    }
}

static void m_send(const uint8_t *p, uint32_t n)
{
    char *t = mod.sent[mod.nsent < 8191 ? mod.nsent++ : 8191];
    if (n == 10)
        sprintf(t, "C%c06%02x%02x", p[1], p[4], p[9]);
    else
        sprintf(t, "C%c%c%s", p[1], p[2], p[1] == 'Y' ? (p[3] ? "+" : "-") : "0");
    CHECK(mod.powered);
    CHECK(n == 10 || (n == 5 && p[4] == 0));
    if (!mod.answers || now < mod.deaf_until)
        return;
    switch (p[1]) {
    case 'Q':
        if (mod.state == M_CONN)
            reply_dev("CQO", mod.peer, "Car Kit C3", "OK");
        else
            reply(mod.state == M_SCAN ? "CQSOK" : mod.state == M_LINK ? "CQLOK" : "CQIOK");
        break;
    case 'S':
        mod.state = M_SCAN;
        reply("CKKK");
        break;
    case 'P':
        mod.state = M_IDLE;
        reply("CKKKCPOK");
        break;
    case 'L':
        mod.state = M_LINK;
        memcpy(mod.peer, p + 4, 6);
        mod.link_at = now + (uint32_t)mod.link_ms;
        reply("CKKK");
        break;
    case 'T':                                   /* (a device called is called on: the AP30, 2026-11-23) */
        if (mod.state == M_LINK) {
            reply("CKKK");
            break;
        }
        mod.state = M_IDLE;
        reply("CKKKCTOK");
        break;
    case 'Y':
        reply("CKKK");
        break;
    }
}

static void m_event(enum bt_event e, const struct bt_frame *f)
{
    events[e]++;
    if (e == BT_EV_UNKNOWN)
        last_unknown_type = f->type;
}

static const struct bt_io io = { m_power, m_send, m_event };

static void run(uint32_t ms)
{
    for (uint32_t end = now + ms; now < end; now += 10) {
        if (mod.powered && mod.state == M_LINK && now >= mod.link_at) {
            if (mod.link_ok) {
                mod.state = M_CONN;
                reply("CLOK");
                reply_at(now + 300, "CHOK", 4);
            } else {
                mod.state = M_IDLE;
                reply("CLER");
            }
        }
        for (int i = 0; i < outn;)
            if (outq[i].at <= now) {
                if (mod.splits)                         /* a byte at a time, 1 "ms" apart */
                    for (int k = 0; k < outq[i].n; k++)
                        bt_rx(outq[i].b + k, 1, now);
                else
                    bt_rx(outq[i].b, (uint32_t)outq[i].n, now);
                memmove(&outq[i], &outq[i + 1], sizeof outq[0] * (size_t)(outn - i - 1));
                outn--;
            } else
                i++;
        bt_tick(now);
    }
}

static int sent(const char *what)
{
    int n = 0;
    for (int i = 0; i < mod.nsent; i++)
        n += !strcmp(mod.sent[i], what);
    return n;
}

static void fresh(const struct bt_cfg *c, int answers)
{
    memset(&mod, 0, sizeof mod);
    memset(events, 0, sizeof events);
    outn = 0;
    mod.answers = answers;
    mod.link_ms = 40000;
    mod.link_ok = 1;
    bt_init(&io, c);
}

/* ---- the decoder alone ---- */
static struct bt_frame got[16];
static int ngot;
static void keep(const struct bt_frame *f, void *ctx)
{
    (void)ctx;
    if (ngot < 16)
        got[ngot++] = *f;
}

static void decoder_tests(void)
{
    struct bt_decoder d;
    static const uint8_t burst[] = "CKKKCS17\x11\x22\x43\x44\x55\x66" "Head CC One" "CS06\xa0\xb1\xc2\xd3\xe4\xf5" "CSENxxCQIOK";
    for (int split = 0; split < 2; split++) {
        ngot = 0;
        bt_dec_init(&d, keep, 0);
        if (split)
            for (unsigned i = 0; i < sizeof burst - 1; i++)
                bt_dec_feed(&d, burst + i, 1);
        else
            bt_dec_feed(&d, burst, sizeof burst - 1);
        bt_dec_idle(&d);
        CHECK(ngot == 5);
        CHECK(got[0].type == 'K' && !strcmp(got[0].text, "KK"));
        CHECK(got[1].type == 'S' && got[1].has_dev && !memcmp(got[1].addr, A1, 6) && !strcmp(got[1].name, "Head CC One"));
        CHECK(got[2].type == 'S' && got[2].has_dev && !memcmp(got[2].addr, A2, 6) && !got[2].name[0]);
        CHECK(got[3].type == 'S' && !got[3].has_dev && !strcmp(got[3].text, "ENxx"));
        CHECK(got[4].type == 'Q' && !got[4].has_dev && !strcmp(got[4].text, "IOK"));
        CHECK(d.stray == 0);
    }
    /* the connected state with its "OK" behind, a remote key, noise before a frame, a lone C */
    static const uint8_t b2[] = "\x00\xff" "CQO16\x11\x22\x43\x44\x55\x66" "Car Kit C3OKCCCP";
    ngot = 0;
    bt_dec_init(&d, keep, 0);
    bt_dec_feed(&d, b2, sizeof b2 - 1);
    bt_dec_idle(&d);
    CHECK(ngot == 3 && d.stray == 2);
    CHECK(got[0].type == 'Q' && got[0].has_dev && !strcmp(got[0].text, "O") && !strcmp(got[0].name, "Car Kit C3"));
    CHECK(got[1].type == 'C' && !got[1].text[0] && got[2].type == 'P' && !got[2].text[0]);
    ngot = 0;
    bt_dec_feed(&d, (const uint8_t *)"C", 1);
    bt_dec_idle(&d);
    CHECK(ngot == 0 && d.stray == 3);
    /* a result cut after its address is kept; cut inside the address it is not */
    ngot = 0;
    bt_dec_feed(&d, (const uint8_t *)"CS20\x11\x22\x43\x44\x55\x66" "Hea", 13);
    bt_dec_idle(&d);
    CHECK(ngot == 1 && got[0].has_dev && !strcmp(got[0].name, "Hea"));
    ngot = 0;
    bt_dec_feed(&d, (const uint8_t *)"CS20\x11\x22", 6);
    bt_dec_idle(&d);
    CHECK(ngot == 0);
    /* a name longer than we keep, and a length that cannot be one */
    ngot = 0;
    bt_dec_feed(&d, (const uint8_t *)"CS56\x11\x22\x43\x44\x55\x66" "0123456789012345678901234567890123456789012345678!", 60);
    bt_dec_feed(&d, (const uint8_t *)"CS03ab", 6);
    bt_dec_idle(&d);
    CHECK(ngot == 2 && strlen(got[0].name) == BT_NAME_MAX && !got[1].has_dev && !strcmp(got[1].text, "03ab"));
    uint8_t c[10];
    CHECK(bt_cmd(c, 'S') == 5 && !memcmp(c, "CS00\0", 5));
    CHECK(bt_cmd_addr(c, 'L', A1) == 10 && !memcmp(c, "CL06\x11\x22\x43\x44\x55\x66", 10));
    CHECK(bt_cmd_stream(c, 1) == 5 && !memcmp(c, "CY0\x14\0", 5) && bt_cmd_stream(c, 0) == 5 && c[3] == 0);
}

static void link_tests(int splits)
{
    const struct bt_status *s = bt_get();

    /* power-on, idle polls, a search with two devices in one burst and one twice */
    fresh(0, 1);
    mod.splits = splits;
    now = 1000;
    bt_on(now, 0);
    CHECK(s->state == BT_STARTING && mod.powered);
    run(1200);
    CHECK(s->state == BT_STARTING && mod.nsent == 0);       /* nothing is sent before "CV" */
    run(400);
    CHECK(s->state == BT_IDLE && !strcmp(s->version, "13"));
    run(10000);
    CHECK(sent("CQ00") >= 3 && sent("CQ00") <= 5 && s->state == BT_IDLE && s->unknown == 0);
    bt_scan(now);
    run(500);
    CHECK(s->state == BT_SCANNING && sent("CS00") == 1);
    {
        uint8_t b[80];
        int n = sprintf((char *)b, "CS17");
        memcpy(b + n, A1, 6);
        n += 6;
        n += sprintf((char *)b + n, "Head CC OneCS06");
        memcpy(b + n, A2, 6);
        n += 6;
        reply_at(now + 50, b, n);
        reply_at(now + 2000, b, 21);                    /* the first one again */
        reply_dev("CS", A2, "Named Later", "");
        reply_at(now + 4000, "CSEN", 4);
    }
    run(3000);
    CHECK(s->state == BT_SCANNING && s->nfound == 2 && !strcmp(s->found[0].name, "Head CC One"));
    CHECK(!strcmp(s->found[1].name, "Named Later") && events[BT_EV_FOUND] == 3);
    run(2000);
    CHECK(s->state == BT_IDLE && s->error == BT_OK && sent("CP00") == 0);
    mod.state = M_IDLE;

    /* a pairing that takes 40 s (stock gives up at 30 s and retries at 5 s): we wait */
    bt_connect(&s->found[0], now);
    CHECK(s->state == BT_CONNECTING && s->have_peer && !memcmp(s->peer.addr, A1, 6));
    run(39000);
    CHECK(s->state == BT_CONNECTING && sent("CT00") == 0 && sent("CH0611") == 0 && sent("CL061166") == 1);
    run(2000);
    CHECK(s->state == BT_CONNECTED && s->error == BT_OK && !strcmp(s->peer.name, "Head CC One"));
    run(4000);                                          /* a poll: the module's own name for it */
    CHECK(s->state == BT_CONNECTED && sent("CY0-") == 1 && sent("CY0+") == 0 && !s->streaming);
    bt_playing(1);
    run(500);
    CHECK(sent("CY0+") == 1 && s->streaming);
    reply("CP");
    run(300);
    reply("CC");
    run(300);
    reply("CACB");
    run(300);
    CHECK(events[BT_EV_PAUSE] == 1 && events[BT_EV_PLAY] == 1 && events[BT_EV_PREV] == 1 && events[BT_EV_NEXT] == 1);
    reply("CPOK\xff");                                  /* as the user's headset sends them, noise and all */
    run(300);
    reply("CCOK\xfe");
    run(300);
    reply("CBOK");
    run(300);
    CHECK(events[BT_EV_PAUSE] == 2 && events[BT_EV_PLAY] == 2 && events[BT_EV_PREV] == 1 && events[BT_EV_NEXT] == 2);
    CHECK(s->state == BT_CONNECTED);
    reply("CM\x01\x02" "CU");                           /* frames nobody knows: reported, nothing else */
    run(300);
    CHECK(s->unknown == 2 && events[BT_EV_UNKNOWN] == 2 && last_unknown_type == 'U' && s->state == BT_CONNECTED);
    bt_playing(0);
    run(500);
    CHECK(sent("CY0-") == 2 && !s->streaming);
    run(600000);                                        /* connected: never switched off for idleness */
    CHECK(s->state == BT_CONNECTED && mod.power_offs == 0);

    /* the link drops by itself */
    bt_playing(1);
    run(500);
    mod.state = M_IDLE;
    run(4000);
    CHECK(s->state == BT_IDLE && s->error == BT_E_LOST && !s->streaming && !s->have_peer);
    /* the other side connects to us (the car starts the pairing) */
    mod.state = M_LINK;
    mod.link_at = now + 20000;
    memcpy(mod.peer, A2, 6);
    run(4000);
    CHECK(s->state == BT_CONNECTING && s->incoming && !s->have_peer);
    run(21000);
    CHECK(s->state == BT_CONNECTED && s->have_peer && !memcmp(s->peer.addr, A2, 6) && !strcmp(s->peer.name, "Car Kit C3"));
    CHECK(s->streaming && sent("CY0+") == 3);           /* music was playing: the module is told */
    /* we disconnect */
    bt_disconnect(now);
    run(1000);
    CHECK(s->state == BT_IDLE && s->error == BT_OK && sent("CT00") == 1);
    /* unconnected for five minutes: off */
    run(299000);
    CHECK(s->state == BT_IDLE);
    run(2000);
    CHECK(s->state == BT_OFF && mod.power_offs == 1 && !mod.powered);
    int n = mod.nsent;
    run(10000);
    CHECK(mod.nsent == n);                              /* and silent */

    /* with four tries allowed (the screen's setting) a refusal is tried again 2.5 s later, and
     * the user is told only after the last; a device that accepts at the third try is connected */
    {
        struct bt_cfg c4 = bt_cfg_default;
        struct bt_dev car = { { 0 }, "Head CC One" };
        memcpy(car.addr, A1, 6);
        c4.connect_tries = 4;
        fresh(&c4, 1);
        mod.splits = splits;
        mod.link_ms = 3000;
        mod.link_ok = 0;
        bt_on(now, &car);
        run(2500);
        CHECK(s->state == BT_CONNECTING && s->attempt == 1 && sent("CL061166") == 1);
        run(4500);
        CHECK(s->state == BT_CONNECTING && s->attempt == 2);
        run(2500);
        CHECK(sent("CL061166") == 2);
        run(40000);
        CHECK(s->state == BT_IDLE && s->error == BT_E_REFUSED && sent("CL061166") == 4 && sent("CT00") == 0);
        fresh(&c4, 1);
        mod.splits = splits;
        mod.link_ms = 3000;
        mod.link_ok = 0;
        bt_on(now, &car);
        run(13000);                             /* two refusals, the third attempt under way */
        CHECK(s->state == BT_CONNECTING && s->attempt == 3);
        mod.link_ok = 1;
        run(8000);
        CHECK(s->state == BT_CONNECTED && sent("CL061166") == 3);
    }
    /* the device remembered is tried at power-on; it refuses */
    struct bt_dev last = { { 0 }, "Head CC One" };
    memcpy(last.addr, A1, 6);
    fresh(0, 1);
    mod.splits = splits;
    mod.link_ms = 8000;
    mod.link_ok = 0;
    bt_on(now, &last);
    run(2500);
    CHECK(s->state == BT_CONNECTING && sent("CL061166") == 1);
    run(9000);
    CHECK(s->state == BT_IDLE && s->error == BT_E_REFUSED && sent("CT00") == 0);
    /* a search we stop, then one the limit stops */
    bt_scan(now);
    run(1000);
    bt_scan_stop(now);
    run(1000);
    CHECK(s->state == BT_IDLE && sent("CP00") == 1);
    bt_scan(now);
    run(29000);
    CHECK(s->state == BT_SCANNING);
    run(2000);
    CHECK(s->state == BT_IDLE && sent("CP00") == 2);
    /* connecting from the list while the search still runs: it is stopped first */
    bt_scan(now);
    run(1000);
    mod.link_ok = 1;
    bt_connect(&last, now);
    run(700);                                   /* (the module is left a second after the stop) */
    CHECK(sent("CP00") == 3 && sent("CL061166") == 1 && s->state == BT_CONNECTING);
    run(800);
    CHECK(sent("CL061166") == 2 && s->state == BT_CONNECTING);
    /* giving the attempt up: the module is restarted, and does not call the device again */
    int ons = mod.power_ons;
    bt_disconnect(now);
    run(2000);
    CHECK(s->state == BT_IDLE && mod.power_ons == ons + 1 && mod.state == M_IDLE && s->error == BT_OK);
    CHECK(sent("CL061166") == 2);
    bt_off();
    CHECK(s->state == BT_OFF && !mod.powered);

    /* our own limit on an attempt, when set */
    struct bt_cfg c = bt_cfg_default;
    c.connect_ms = 20000;
    fresh(&c, 1);
    bt_on(now, &last);
    run(21000);
    CHECK(s->state == BT_CONNECTING);
    run(2500);                                  /* (the module restarted, ready again) */
    CHECK(s->state == BT_IDLE && s->error == BT_E_TIMEOUT && mod.power_ons == 2 && mod.state == M_IDLE);
    bt_scan(now);                               /* the search is free again */
    run(1000);
    CHECK(s->state == BT_SCANNING && sent("CS00") == 1);
    bt_off();

    /* after a restart of ours: a module still on with its link is taken as it is */
    fresh(0, 1);
    mod.powered = 1;
    mod.state = M_CONN;
    memcpy(mod.peer, A1, 6);
    bt_resume(now, &last);
    CHECK(s->state == BT_STARTING);
    run(600);
    CHECK(s->state == BT_CONNECTED && s->have_peer && !memcmp(s->peer.addr, A1, 6));
    CHECK(mod.power_ons == 0 && mod.power_offs == 0 && sent("CL061166") == 0);
    bt_playing(1);
    run(500);
    CHECK(s->streaming && sent("CY0+") == 1);
    bt_playing(0);
    bt_off();
    /* still on but with no link: the device remembered is asked for, the power not cut */
    fresh(0, 1);
    mod.powered = 1;
    mod.link_ms = 2000;
    bt_resume(now, &last);
    run(700);
    CHECK(s->state == BT_CONNECTING && sent("CL061166") == 1 && mod.power_ons == 0 && mod.power_offs == 0);
    run(3000);
    CHECK(s->state == BT_CONNECTED);
    bt_off();
    /* it was off: no answer, so it is started afresh and the device remembered is tried */
    fresh(0, 1);
    mod.link_ms = 2000;
    bt_resume(now, &last);
    run(700);
    CHECK(s->state == BT_STARTING && mod.power_ons == 0);
    run(2000);
    CHECK(mod.power_ons == 1 && s->state == BT_CONNECTING && sent("CL061166") == 1);
    run(3000);
    CHECK(s->state == BT_CONNECTED);
    bt_off();
    /* asked, and no module at all */
    fresh(0, 0);
    bt_resume(now, &last);
    run(9500);
    CHECK(s->state == BT_OFF && s->error == BT_E_NO_MODULE && !mod.powered);

    /* no module at all */
    fresh(0, 0);
    bt_on(now, 0);
    run(7900);
    CHECK(s->state == BT_STARTING);
    run(200);
    CHECK(s->state == BT_OFF && s->error == BT_E_NO_MODULE && !mod.powered && mod.nsent == 0);
    /* a module that stops answering */
    fresh(0, 1);
    bt_on(now, 0);
    run(5000);
    CHECK(s->state == BT_IDLE);
    mod.answers = 0;
    run(20000);
    CHECK(s->state == BT_OFF && s->error == BT_E_SILENT && !mod.powered);
    /* calls that make no sense in a state do nothing */
    n = mod.nsent;
    bt_scan(now);
    bt_connect(&last, now);
    bt_disconnect(now);
    bt_playing(1);
    bt_rx((const uint8_t *)"CHOK", 4, now);
    run(1000);
    CHECK(s->state == BT_OFF && mod.nsent == n);
}

int main(int argc, char **argv)
{
    decoder_tests();
    link_tests(0);
    link_tests(1);
    /* noise: whatever comes, in whatever state, nothing breaks (the sanitizers watch) and the
     * state stays one of the six */
    unsigned rounds = argc > 1 ? (unsigned)atoi(argv[1]) : 2000, seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    srand(seed);
    static const char *const bits[] = { "C", "CQ", "CQO", "CS", "CL", "CH", "CT", "OK", "ER", "06", "17", "99", "CV13", "KKK", "I", "L", "S" };
    for (unsigned r = 0; r < rounds; r++) {
        fresh(0, rand() & 1);
        bt_on(now, 0);
        for (int step = 0; step < 60; step++) {
            uint8_t b[80];
            int n = 0;
            while (n < 60 && (rand() & 3))
                if (rand() & 1)
                    b[n++] = (uint8_t)rand();
                else {
                    const char *s = bits[(unsigned)rand() % (sizeof bits / sizeof bits[0])];
                    n += sprintf((char *)b + n, "%s", s);
                }
            reply_at(now + (uint32_t)(rand() % 500), b, n);
            switch (rand() % 8) {
            case 0: bt_scan(now); break;
            case 1: bt_scan_stop(now); break;
            case 2: bt_connect(&bt_get()->found[0], now); break;
            case 3: bt_disconnect(now); break;
            case 4: bt_playing(rand() & 1); break;
            case 5: if (!(rand() & 15)) bt_off(); break;
            case 6: bt_on(now, rand() & 1 ? &bt_get()->peer : 0); break;
            }
            run((uint32_t)(rand() % 3000) + 10);
            CHECK(bt_get()->state <= BT_CONNECTED && bt_get()->nfound <= BT_FOUND_MAX);
            CHECK(mod.powered == (bt_get()->state != BT_OFF));
        }
        bt_off();
    }
    fails = fails > 0;                          /* (m_send's checks count too) */
    printf("bttest: %d checks, %s (%u rounds of noise, seed %u)\n", checks, fails ? "SOME FAILED" : "all hold", rounds, seed);
    return fails;
}
