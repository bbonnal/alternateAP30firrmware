/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "bt_store.h"
#include <string.h>
#include "fat.h"
#include "ff.h"

#define PATH "0:/AP30/BT.TXT"

/* Written at the top of the file each time: the file is where it is set up */
static const char head[] =
    "# Bluetooth devices for the AP30: an address, then a name, one per line.\r\n"
    "# The first is called when Bluetooth is switched on; a device connected moves to the top.\r\n"
    "# Addresses: phone: Settings > About phone > Status > Bluetooth address.\r\n"
    "#            Windows: \"ipconfig /all\", \"Bluetooth Network Connection\", Physical Address.\r\n"
    "# For example:  80:84:89:38:18:6D Laptop\r\n";

static FATFS fs;
static FIL fp;                  /* (its own sector buffer: a line at a time costs no more RAM) */

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* "80:84:89:38:18:6D Laptop" ('-' or nothing between the bytes as well); 0: not a device */
static int parse(const char *p, const char *end, struct bt_dev *d)
{
    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    for (int i = 5; i >= 0; i--) {              /* written highest byte first, kept lowest first */
        if (end - p < 2 || hex(p[0]) < 0 || hex(p[1]) < 0)
            return 0;
        d->addr[i] = (uint8_t)(hex(p[0]) << 4 | hex(p[1]));
        p += 2;
        if (i && p < end && (*p == ':' || *p == '-'))
            p++;
    }
    if (p < end && *p != ' ' && *p != '\t')
        return 0;
    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    uint32_t n = (uint32_t)(end - p) < BT_NAME_MAX ? (uint32_t)(end - p) : BT_NAME_MAX;
    memcpy(d->name, p, n);
    d->name[n] = 0;
    return 1;
}

int bt_store_load(struct bt_dev *d, int max)
{
    char line[18 + BT_NAME_MAX + 8];
    uint32_t n = 0;
    int k = 0;
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r && !(r = f_open(&fp, PATH, FA_READ))) {
        for (;;) {
            char c;
            UINT got = 0;
            if ((r = f_read(&fp, &c, 1, &got)) || !got || c == '\n') {
                if (n && k < max)
                    k += parse(line, line + n, &d[k]);
                n = 0;
                if (r || !got)
                    break;
            } else if (n < sizeof line)
                line[n++] = c;                  /* (a longer line: its name cut) */
        }
        f_close(&fp);
    }
    f_mount(0, "0:", 0);
    if (r == FR_NO_FILE)
        return bt_store_save(d, 0);
    return r ? -100 - (int)r : k;
}

int bt_store_save(const struct bt_dev *d, int n)
{
    static const char digit[] = "0123456789ABCDEF";
    UINT w = 0;
    FRESULT r = f_mount(&fs, "0:", 1);
    if (!r) {
        f_mkdir("0:/AP30");
        if (!(r = f_open(&fp, PATH, FA_WRITE | FA_CREATE_ALWAYS))) {
            r = f_write(&fp, head, sizeof head - 1, &w);
            if (!r && w != sizeof head - 1)
                r = FR_DENIED;                  /* the volume full */
            for (int i = 0; i < n && !r; i++) {
                char line[18 + BT_NAME_MAX + 2];
                uint32_t k = 0, m = (uint32_t)strlen(d[i].name);
                for (int b = 5; b >= 0; b--) {
                    line[k++] = digit[d[i].addr[b] >> 4];
                    line[k++] = digit[d[i].addr[b] & 15];
                    line[k++] = b ? ':' : ' ';
                }
                memcpy(line + k, d[i].name, m);
                k += m;
                line[k++] = '\r';
                line[k++] = '\n';
                if (!(r = f_write(&fp, line, k, &w)) && w != k)
                    r = FR_DENIED;
            }
            FRESULT c = f_close(&fp);
            r = r ? r : c;
        }
    }
    f_mount(0, "0:", 0);
    fat_forget();                               /* the read-only reader's cached sectors */
    return r ? -100 - (int)r : 0;
}
