/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* Bluetooth module link test, unattended: power the module, wait for its ready message, ask
 * for its state, run one scan, stop it, power the module off. Every byte in both directions
 * goes to the development log with its time. Nothing is connected and no audio path is touched.
 *
 * Frames, as the stock firmware V1.7.8 uses them (docs/research/ap30-bluetooth.md): the module
 * says "CV1" when ready; the host sends "CQ00", "CS00", "CP00", each followed by a zero byte. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "uart1.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

static uint8_t rx[96];
static uint32_t rx_n, rx_t0, rx_last, rx_total;

static void rx_flush(void)
{
    static const char hex[] = "0123456789abcdef";
    char h[3 * 32 + 1], a[33];
    for (uint32_t i = 0; i < rx_n; i += 32) {
        uint32_t k = rx_n - i > 32 ? 32 : rx_n - i;
        for (uint32_t j = 0; j < k; j++) {
            uint8_t b = rx[i + j];
            h[3 * j] = hex[b >> 4];
            h[3 * j + 1] = hex[b & 15];
            h[3 * j + 2] = ' ';
            a[j] = b >= 0x20 && b < 0x7f ? (char)b : '.';
        }
        h[3 * k] = a[k] = 0;
        dlog("bt rx @%u: %s| %s", rx_t0, h, a);
    }
    rx_n = 0;
}

/* Collects what arrives for ms; a pause of 20 ms or a full buffer ends a log line */
static void listen(uint32_t ms)
{
    uint32_t t0 = millis();
    while (millis() - t0 < ms) {
        int c = uart1_getc();
        if (c >= 0) {
            if (!rx_n)
                rx_t0 = millis();
            rx[rx_n++] = (uint8_t)c;
            rx_total++;
            rx_last = millis();
            if (rx_n == sizeof rx)
                rx_flush();
        } else if (rx_n && millis() - rx_last >= 20) {
            rx_flush();
        }
        wdt_kick();
    }
    if (rx_n)
        rx_flush();
}

static void send(const char *name, const uint8_t *p, uint32_t n)
{
    dlog("bt tx @%u: %s", millis(), name);
    uart1_write(p, n);
}

int main(void)
{
    static const uint8_t cq[] = { 'C', 'Q', '0', '0', 0 }, cs[] = { 'C', 'S', '0', '0', 0 },
                         cp[] = { 'C', 'P', '0', '0', 0 };

    dev_start("AP30 bt " BUILD_ID, 1);

    /* the three pins low, then the UART, then power: the stock order */
    iomux(PIN_BT_POWER, 0);
    gpio_set(PIN_BT_POWER, 0);
    gpio_dir(PIN_BT_POWER, 1);
    uart1_close();
    mdelay(100);
    uart1_open();
    gpio_set(PIN_BT_POWER, 1);
    dlog("bt: module powered at %u ms", millis());
    dev_line(1, DEV_WHITE, "module on, waiting for CV");

    listen(6000);                               /* stock waits up to 6 s for "CV1" */
    uint32_t after_boot = rx_total;
    dev_line(1, after_boot ? DEV_GREEN : DEV_RED, "after power-on: %u bytes", after_boot);

    send("CQ00", cq, sizeof cq);
    listen(1000);
#ifdef BT_PEER
    /* Pair and connect with one device whose address is known, and watch: no time-out of ours,
     * a state poll every 3 s as the stock Bluetooth screen does. BT_PEER = the six address
     * bytes in the order they are written (EC:91:... -> 0xec, 0x91, ...). */
    static const uint8_t peer[6] = { BT_PEER };
    uint8_t cl[10] = { 'C', 'L', '0', '6' };
    for (int i = 0; i < 6; i++)
        cl[4 + i] = BT_PEER_REVERSED ? peer[5 - i] : peer[i];
    dev_line(2, DEV_WHITE, "connecting, %d s", BT_WATCH_SECONDS);
    send(BT_PEER_REVERSED ? "CL06 + address, reversed" : "CL06 + address", cl, sizeof cl);
    for (int s = 0; s < BT_WATCH_SECONDS; s += 3) {
        listen(3000);
        send("CQ00", cq, sizeof cq);
    }
    listen(1000);
    static const uint8_t ct[] = { 'C', 'T', '0', '0', 0 };
    send("CT00", ct, sizeof ct);
    listen(2000);
    (void)cs;
    (void)cp;
#else
    dev_line(2, DEV_WHITE, "scanning 12 s");
    send("CS00", cs, sizeof cs);
    listen(5000);
    if (rx_total == after_boot) {               /* silent: stock sends it once more */
        send("CS00 (again)", cs, sizeof cs);
    }
    listen(7000);
    send("CP00", cp, sizeof cp);
    listen(1500);
    send("CQ00", cq, sizeof cq);
    listen(1000);
#endif

    gpio_set(PIN_BT_POWER, 0);
    uart1_close();
    dlog("bt: module off; %u bytes received in all, %u line errors", rx_total, uart1_errors());
    dev_line(3, rx_total ? DEV_GREEN : DEV_RED, "%u bytes in all, %u errors", rx_total, uart1_errors());
    dev_end();
}
