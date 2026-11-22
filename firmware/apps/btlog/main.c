/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Bluetooth logging tool (plan 7.3): everything the module says and everything we send,
 * with its time, on the screen and in /AP30/btlog.txt on the internal memory. No time-out of
 * ours: a pairing may take as long as it takes. Works on battery, away from a PC.
 *
 *   Select  start / stop a search          Up, Down  choose a device found
 *   A       connect to it (CL06)           B         disconnect (CT00)
 *   Start   stream on / off (CY0)          Left      send CC00
 *   Right   state poll now (CQ00)          wheel push  leave (module off)
 * A state poll goes out every 3 s, as the stock Bluetooth screen does. */
#include <stdarg.h>
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "ff.h"
#include "lcd.h"
#include "shim.h"
#include "text.h"
#include "uart1.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

#ifndef BTLOG_SECONDS
#define BTLOG_SECONDS 0         /* > 0 (tests): leave by itself after this long without a key */
#endif

#define MAXDEV 8
struct dev {
    uint8_t addr[6];
    char name[40];
};
static struct dev devs[MAXDEV];
static int ndev, sel, scanning, stream;

static FATFS fs;
static FIL logf;
static int log_open, log_dirty;
static uint32_t log_sync_t;

static char recent[5][44];

static void logline(const char *s)
{
    UINT bw;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 44; j++)
            recent[i][j] = recent[i + 1][j];
    int j = 0;
    for (; s[j] && j < 43; j++)
        recent[4][j] = s[j];
    recent[4][j] = 0;
    dlog("%s", s);
    if (log_open) {
        unsigned n = 0;
        while (s[n])
            n++;
        f_write(&logf, s, n, &bw);
        f_write(&logf, "\r\n", 2, &bw);
        log_dirty = 1;
    }
}

static void logf_(const char *fmt, ...)
{
    char s[220];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    logline(s);
}

static void send(const char *name, const uint8_t *p, uint32_t n)
{
    logf_("%7u > %s", millis(), name);
    uart1_write(p, n);
}

static void cmd4(const char *c)
{
    uint8_t f[5] = { (uint8_t)c[0], (uint8_t)c[1], (uint8_t)c[2], (uint8_t)c[3], 0 };
    send(c, f, 5);
}

/* A scan result inside a burst: "CS" + two digits (the length) + 6 address bytes + the name */
static void harvest(const uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i + 4 <= n; i++) {
        if (b[i] != 'C' || b[i + 1] != 'S' || b[i + 2] < '0' || b[i + 2] > '9' || b[i + 3] < '0' || b[i + 3] > '9')
            continue;
        uint32_t len = (uint32_t)(b[i + 2] - '0') * 10 + (uint32_t)(b[i + 3] - '0');
        if (len < 6 || i + 4 + len > n)
            continue;
        const uint8_t *a = b + i + 4;
        int known = 0;
        for (int d = 0; d < ndev; d++) {
            int same = 1;
            for (int k = 0; k < 6; k++)
                same &= devs[d].addr[k] == a[k];
            known |= same;
        }
        if (!known && ndev < MAXDEV) {
            struct dev *d = &devs[ndev++];
            for (int k = 0; k < 6; k++)
                d->addr[k] = a[k];
            uint32_t m = len - 6 < sizeof d->name - 1 ? len - 6 : sizeof d->name - 1;
            for (uint32_t k = 0; k < m; k++)
                d->name[k] = a[6 + k] >= 0x20 && a[6 + k] < 0x7f ? (char)a[6 + k] : '?';
            d->name[m] = 0;
        }
        i += 3 + len;
    }
}

static uint8_t rx[160];
static uint32_t rx_n, rx_t0, rx_last;

static void rx_flush(void)
{
    static const char hex[] = "0123456789abcdef";
    harvest(rx, rx_n);
    for (uint32_t i = 0; i < rx_n; i += 24) {
        char s[160];
        uint32_t k = rx_n - i > 24 ? 24 : rx_n - i;
        int o = ksnprintf(s, sizeof s, "%7u < ", rx_t0);
        for (uint32_t j = 0; j < k; j++) {
            uint8_t c = rx[i + j];
            s[o++] = c >= 0x20 && c < 0x7f ? (char)c : '.';
        }
        s[o++] = ' ';
        s[o++] = '[';
        for (uint32_t j = 0; j < k; j++) {
            s[o++] = hex[rx[i + j] >> 4];
            s[o++] = hex[rx[i + j] & 15];
            if (j + 1 < k)
                s[o++] = ' ';
        }
        s[o++] = ']';
        s[o] = 0;
        logline(s);
    }
    rx_n = 0;
}

static void pump(void)
{
    int c;
    while ((c = uart1_getc()) >= 0) {
        if (!rx_n)
            rx_t0 = millis();
        rx[rx_n++] = (uint8_t)c;
        rx_last = millis();
        if (rx_n == sizeof rx)
            rx_flush();
    }
    if (rx_n && millis() - rx_last >= 20)
        rx_flush();
}

static void draw(void)
{
    dev_line(0, DEV_WHITE, "Sel search  A connect  B disc.  Start stream");
    dev_line(1, scanning ? DEV_GREEN : DEV_GREY, "%s   stream %s   %u devices", scanning ? "SEARCHING" : "not searching",
             stream ? "ON" : "off", (unsigned)ndev);
    for (int i = 0; i < 6; i++) {
        if (i < ndev)
            dev_line(2 + i, i == sel ? DEV_GREEN : DEV_WHITE, "%c %02x%02x%02x%02x%02x%02x %s", i == sel ? '>' : ' ',
                     devs[i].addr[0], devs[i].addr[1], devs[i].addr[2], devs[i].addr[3], devs[i].addr[4],
                     devs[i].addr[5], devs[i].name);
        else
            dev_line(2 + i, DEV_GREY, "%s", "");
    }
    for (int i = 0; i < 5; i++)
        text_draw(4, 28 + (8 + i) * FONT_H, recent[i], LCD_W - 4, DEV_GREY, 0);
}

int main(void)
{
    dev_start("Bluetooth log " BUILD_ID, 1);
    if (!f_mount(&fs, "0:", 1)) {
        f_mkdir("0:/AP30");
        if (!f_open(&logf, "0:/AP30/btlog.txt", FA_WRITE | FA_OPEN_APPEND))
            log_open = 1;
    }
    logf_("---- Bluetooth log, build " BUILD_ID ", battery %u mV, file %s", battery_mv(), log_open ? "open" : "NOT open");

    iomux(PIN_BT_POWER, 0);
    gpio_set(PIN_BT_POWER, 0);
    gpio_dir(PIN_BT_POWER, 1);
    uart1_close();
    mdelay(100);
    uart1_open();
    gpio_set(PIN_BT_POWER, 1);
    logf_("%7u module powered", millis());

    uint32_t t_poll = millis() + 4000, t_draw = 0, t_key = millis();
    for (;;) {
        pump();
        wdt_kick();
        uint32_t now = millis();
        int k = key_pressed();
        if (k != KEY_NONE)
            t_key = now;
        if (k == KEY_PUSH || (BTLOG_SECONDS && vbus() && now - t_key > BTLOG_SECONDS * 1000u))
            break;
        if (k == KEY_SELECT) {
            scanning = !scanning;
            if (scanning)
                ndev = sel = 0;
            cmd4(scanning ? "CS00" : "CP00");
        } else if (k == KEY_UP && sel > 0) {
            sel--;
        } else if (k == KEY_DOWN && sel + 1 < ndev) {
            sel++;
        } else if (k == KEY_A && ndev) {
            uint8_t f[10] = { 'C', 'L', '0', '6' };
            for (int i = 0; i < 6; i++)
                f[4 + i] = devs[sel].addr[i];
            if (scanning) {
                scanning = 0;
                cmd4("CP00");
                mdelay(200);
                pump();
            }
            logf_("%7u > CL06 %s", millis(), devs[sel].name);
            uart1_write(f, sizeof f);
        } else if (k == KEY_B) {
            cmd4("CT00");
        } else if (k == KEY_START) {
            uint8_t f[4] = { 'C', 'Y', '0', 0 };
            stream = !stream;
            f[3] = stream ? 0x14 : 0x00;
            send(stream ? "CY0 14 (stream on)" : "CY0 00 (stream off)", f, 4);
        } else if (k == KEY_LEFT) {
            cmd4("CC00");
        } else if (k == KEY_RIGHT) {
            cmd4("CQ00");
            t_poll = now + 3000;
        }
        if ((int32_t)(now - t_poll) >= 0) {
            t_poll = now + 3000;
            cmd4("CQ00");
        }
        if (now - t_draw >= 200) {
            t_draw = now;
            draw();
        }
        if (log_dirty && now - log_sync_t >= 2000) {
            log_sync_t = now;
            log_dirty = 0;
            f_sync(&logf);
        }
    }
    cmd4("CT00");
    mdelay(300);
    pump();
    gpio_set(PIN_BT_POWER, 0);
    uart1_close();
    logf_("%7u module off, %u line errors", millis(), uart1_errors());
    if (log_open)
        f_close(&logf);
    f_mount(0, "0:", 0);
    if (BOOT_BLOCK->magic == BOOT_MAGIC && !vbus())
        dev_chain("main", 0);                  /* back to the player */
    dev_end();
}
