/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* M2 storage test: FatFs on the internal user volume. Mounts, lists the root, and writes,
 * reads back and renames one small file under /AP30. Everything goes to the development log. */
#include "board_ap30.h"
#include "devapp.h"
#include "emmc.h"
#include "ff.h"
#include "sd.h"
#include "text.h"

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

static FATFS fs;
static FIL fil;
static uint8_t big[16384];

DWORD get_fattime(void);
DWORD get_fattime(void)
{
    return (DWORD)(2026 - 1980) << 25 | 11u << 21 | 20u << 16;
}

static int check(const char *what, FRESULT r)
{
    dlog("%s: %d", what, r);
    return r != FR_OK;
}

int main(void)
{
    dev_start("AP30 stor " BUILD_ID, 1);

    FRESULT r = f_mount(&fs, "0:", 1);
    dev_line(1, r ? DEV_RED : DEV_GREEN, "mount 0: %d  type %d", r, fs.fs_type);
    dlog("mount: %d, fs_type %d, cluster %u sectors, %u clusters, fat at %u, data at %u", r,
         fs.fs_type, fs.csize, (unsigned)fs.n_fatent - 2, (unsigned)fs.fatbase, (unsigned)fs.database);
    if (r)
        dev_end();

    DWORD nclst;
    FATFS *pfs;
    uint32_t t0 = millis();
    r = f_getfree("0:", &nclst, &pfs);
    dlog("getfree: %d, %u free clusters (%u KiB), %u ms", r, (unsigned)nclst,
         (unsigned)(nclst * fs.csize / 2), millis() - t0);
    dev_line(2, DEV_WHITE, "free %u KiB", (unsigned)(nclst * fs.csize / 2));

    DIR dir;
    FILINFO fno;
    int n = 0;
    if (!check("opendir /", f_opendir(&dir, "0:/"))) {
        while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0] && n < 40) {
            dlog("  %c %9u  %s", fno.fattrib & AM_DIR ? 'd' : '-', (unsigned)fno.fsize, fno.fname);
            n++;
        }
        f_closedir(&dir);
    }
    dev_line(3, DEV_WHITE, "root: %d entries", n);

    r = f_mkdir("0:/AP30");
    dlog("mkdir /AP30: %d%s", r, r == FR_EXIST ? " (exists)" : "");

    /* write 256 KiB, read it back, compare; then rename over the old copy */
    UINT bw, br;
    int bad = 0;
    if (!check("open tmp", f_open(&fil, "0:/AP30/selftest.tmp", FA_WRITE | FA_CREATE_ALWAYS))) {
        t0 = millis();
        for (int k = 0; k < 16 && !bad; k++) {
            for (unsigned i = 0; i < sizeof big; i++)
                big[i] = (uint8_t)(i * 7 + (unsigned)k * 31 + (i >> 8));
            if (f_write(&fil, big, sizeof big, &bw) || bw != sizeof big)
                bad = 1;
        }
        r = f_close(&fil);
        dlog("write 256 KiB: bad %d close %d, %u ms", bad, r, millis() - t0);
        if (!check("open tmp for read", f_open(&fil, "0:/AP30/selftest.tmp", FA_READ))) {
            t0 = millis();
            for (int k = 0; k < 16 && !bad; k++) {
                if (f_read(&fil, big, sizeof big, &br) || br != sizeof big)
                    bad = 2;
                for (unsigned i = 0; i < sizeof big && !bad; i++)
                    if (big[i] != (uint8_t)(i * 7 + (unsigned)k * 31 + (i >> 8)))
                        bad = 3;
            }
            f_close(&fil);
            dlog("read back 256 KiB: bad %d, %u ms", bad, millis() - t0);
        }
        f_unlink("0:/AP30/selftest.bin");
        check("rename", f_rename("0:/AP30/selftest.tmp", "0:/AP30/selftest.bin"));
    }
    dev_line(4, bad ? DEV_RED : DEV_GREEN, "write/read 256 KiB: %s", bad ? "FAILED" : "ok");

    if (!check("open hello.txt", f_open(&fil, "0:/AP30/hello.txt", FA_WRITE | FA_CREATE_ALWAYS))) {
        static const char msg[] = "Written by the AP30 alternative firmware, build " BUILD_ID ".\r\n";
        f_write(&fil, msg, sizeof msg - 1, &bw);
        check("close hello.txt", f_close(&fil));
    }
    check("unmount", f_mount(0, "0:", 0));

    /* the microSD card: read only in this test */
    static FATFS sdfs;
    t0 = millis();
    r = f_mount(&sdfs, "1:", 1);
    dlog("card: present %d, mount %d in %u ms, fs_type %d, cluster %u sectors, %u MiB card", sd_present(),
         r, millis() - t0, sdfs.fs_type, sdfs.csize, sd.sectors / 2048);
    dev_line(5, r ? DEV_RED : DEV_GREEN, "card: mount %d type %d  %u MiB", r, sdfs.fs_type, sd.sectors / 2048);
    if (r && sd.ready) {                        /* what is on the card, then? */
        static uint32_t sec[128];
        const uint8_t *s = (const uint8_t *)sec;
        uint32_t at = 0;
        for (int pass = 0; pass < 2; pass++) {
            int rr = sd_read(at, 1, sec);
            dlog("card sector %u: r=%d sig %02x%02x jmp %02x oem %c%c%c%c%c%c%c%c", at, rr, s[510], s[511], s[0],
                 s[3], s[4], s[5], s[6], s[7], s[8], s[9], s[10]);
            dlog("  bps %u spc %u rsvd %u nfat %u rootent %u tot16 %u fatsz16 %u tot32 %u fatsz32 %u rootclus %u",
                 s[11] | s[12] << 8, s[13], s[14] | s[15] << 8, s[16], s[17] | s[18] << 8, s[19] | s[20] << 8,
                 s[22] | s[23] << 8, sec[8], sec[9], sec[11]);
            dlog("  fstype@82 %c%c%c%c%c  part0: type %02x lba %u size %u", s[82], s[83], s[84], s[85], s[86],
                 s[0x1c2], (unsigned)(s[0x1c6] | s[0x1c7] << 8 | s[0x1c8] << 16 | (uint32_t)s[0x1c9] << 24),
                 (unsigned)(s[0x1ca] | s[0x1cb] << 8 | s[0x1cc] << 16 | (uint32_t)s[0x1cd] << 24));
            at = s[0x1c6] | s[0x1c7] << 8 | s[0x1c8] << 16 | (uint32_t)s[0x1c9] << 24;
            if (!at || s[0] == 0xeb || s[0] == 0xe9)
                break;
        }
    }
    if (!r) {
        static char first[300];
        n = 0;
        first[0] = 0;
        if (!check("card opendir /", f_opendir(&dir, "1:/"))) {
            while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
                if (n < 25)
                    dlog("  %c %9u  %s", fno.fattrib & AM_DIR ? 'd' : '-', (unsigned)fno.fsize, fno.fname);
                if (!first[0] && !(fno.fattrib & AM_DIR) && fno.fsize > 2 * 1024 * 1024)
                    ksnprintf(first, sizeof first, "1:/%s", fno.fname);
                n++;
            }
            f_closedir(&dir);
        }
        dlog("card root: %d entries", n);
        dev_line(6, DEV_WHITE, "card root: %d entries", n);
        if (first[0] && !check("card open file", f_open(&fil, first, FA_READ))) {
            uint32_t total = 0;
            t0 = millis();
            while (total < 2 * 1024 * 1024 && f_read(&fil, big, sizeof big, &br) == FR_OK && br)
                total += br;
            uint32_t ms = millis() - t0;
            f_close(&fil);
            dlog("card read %u KiB of %s in %u ms: %u KiB/s", total / 1024, first, ms, ms ? total / ms * 1000 / 1024 : 0);
            dev_line(7, DEV_WHITE, "card read %u KiB/s", ms ? total / ms * 1000 / 1024 : 0);
        }
        f_mount(0, "1:", 0);
    }
    mdelay(1500);
    dev_end();
}
