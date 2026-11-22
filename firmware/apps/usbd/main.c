/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The player as a USB disk with two units (internal memory, card).
 * Ends when the host sends the "back to the loader" vendor command, when both units were
 * ejected, when the cable goes, or after USBD_SECONDS without any command.
 * Started from the player's Settings (argument "back"): read-write, no time limit, the wheel
 * pushed ends it too, and it goes back to the player, through the library's build when
 * something was written. */
#include <string.h>
#include "board_ap30.h"
#include "shim.h"
#include "devapp.h"
#include "emmc.h"
#include "msc.h"
#include "sd.h"
#include "usb.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
#ifndef USBD_SECONDS
#define USBD_SECONDS 60
#endif
#ifndef USBD_WRITABLE
#define USBD_WRITABLE 0
#endif

int main(void)
{
    dev_quiet = BOOT_BLOCK->magic == BOOT_MAGIC && !memcmp(BOOT_BLOCK->arg, "back", 5);
    dev_start("AP30 usb " BUILD_ID, 1);
    int sr = sd_present() ? sd_init() : -1;
    dev_line(1, DEV_WHITE, "card: %s, %u MiB", sr ? "none" : "ready", sd.ready ? sd.sectors / 2048 : 0);
    int back = BOOT_BLOCK->magic == BOOT_MAGIC && !memcmp(BOOT_BLOCK->arg, "back", 5);
    if (back)
        dev_card("USB disk", "Copy music and games now", -1, "Push the wheel when done");
    msc_start(USBD_WRITABLE || back);
    usb_start();
    dlog("usb: started, rx fifo %u words, writable %d", usb.rx_fifo, USBD_WRITABLE);

    uint32_t last_cmds = 0, t_idle = millis(), t_draw = 0;
    int was_conf = 0;
    const char *why = "idle";
    for (;;) {
        msc_poll();
        wdt_kick();
        uint32_t now = millis();
        if (usb.configured != was_conf) {
            was_conf = usb.configured;
            dlog("usb: configured %d, %s speed, resets %u", was_conf, usb.high_speed ? "high" : "full", usb.resets);
        }
        if (msc.commands != last_cmds) {
            last_cmds = msc.commands;
            t_idle = now;
        }
        if (now - t_draw >= 250) {
            t_draw = now;
            dev_line(2, DEV_WHITE, "USB %s %s  resets %u", usb.configured ? "configured" : "waiting",
                     usb.high_speed ? "HS" : "FS", usb.resets);
            dev_line(3, DEV_WHITE, "cmds %u  rd %u  wr %u  err %u", msc.commands, msc.read_sectors,
                     msc.written_sectors, msc.errors);
        }
        if (msc.reboot_loader) {
            why = "host asked for the loader";
            break;
        }
        if (msc.unit[0].ejected && (msc.unit[1].ejected || !msc.unit[1].count)) {
            why = "ejected";
            break;
        }
        if (!vbus()) {
            why = "cable out";
            break;
        }
        if (back && gpio_get(PIN_WHEEL_PUSH)) {
            why = "the wheel";
            break;
        }
        if (!back && now - t_idle > USBD_SECONDS * 1000u) {
            why = "no command for a while";
            break;
        }
    }
    mdelay(50);                                 /* the last status is on its way */
    usb_stop();
    dlog("usb: end (%s): %u commands, %u sectors read, %u written, %u errors, last op %02x", why,
         msc.commands, msc.read_sectors, msc.written_sectors, msc.errors, msc.last_op);
    if (back && !msc.reboot_loader) {
        while (gpio_get(PIN_WHEEL_PUSH))        /* (held on: it must not reach the player as "off") */
            wdt_kick();
        if (msc.written_sectors)
            dev_chain("libscan", "back");      /* what was copied is put into the library */
        dev_chain("main", "usb");
    }
    dev_end();
}
