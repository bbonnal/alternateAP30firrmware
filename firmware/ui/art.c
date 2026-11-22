/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "art.h"
#include <string.h>
#include "library.h"
#include "src/libs/tjpgd/tjpgd.h"

#define T        ART_SIZE
#define ACC_ROWS 10             /* target rows open at once when averaging (a 16-line MCU row,
                                 * reduced by two or more, touches nine) */
#define BIGRAM   __attribute__((section(".screenram")))     /* not the BSS (apps/main.ld) */

void (*art_yield)(void);
int (*art_cancel)(void);
static int cancelled;

/* Between reads: the caller's turn, and its word on whether to go on */
static int stop(void)
{
    if (art_yield)
        art_yield();
    if (!cancelled && art_cancel && art_cancel())
        cancelled = 1;
    return cancelled;
}

/* ---- the file ---- */
static struct {
    const struct fat_file *f;
    struct fat_cursor c;
    uint32_t pos, end;
    uint8_t buf[512];           /* byte reads (the progressive decoder, the marker walk) */
    uint32_t have, at;
    int bad;
} in;

static int rd_at(uint32_t pos, void *buf, uint32_t n)
{
    if (pos > in.f->size || n > in.f->size - pos)
        return -1;
    return fat_pread(in.f, &in.c, pos, buf, n) == (int)n ? 0 : -1;
}

static void in_open(const struct fat_file *f, uint32_t pos, uint32_t end)
{
    memset(&in, 0, sizeof in);
    in.f = f;
    in.pos = pos;
    in.end = end > f->size ? f->size : end;
}

static int byte(void)           /* the next byte; past the end or on an error: 0 and in.bad */
{
    if (in.at == in.have) {
        uint32_t n = in.end - in.pos < sizeof in.buf ? in.end - in.pos : sizeof in.buf;
        if (stop() || !n || rd_at(in.pos, in.buf, n)) {
            in.bad = 1;
            return 0;
        }
        in.pos += n;
        in.have = n;
        in.at = 0;
    }
    return in.buf[in.at++];
}

static void skip(uint32_t n)
{
    uint32_t left = in.have - in.at;
    if (n <= left) {
        in.at += n;
        return;
    }
    n -= left;
    in.at = in.have = 0;
    if (n > in.end - in.pos) {
        in.bad = 1;
        n = in.end - in.pos;
    }
    in.pos += n;
}

static uint32_t be16(void)
{
    uint32_t a = (uint32_t)byte();
    return a << 8 | (uint32_t)byte();
}

static uint32_t be(const uint8_t *p, int n)
{
    uint32_t v = 0;
    while (n--)
        v = v << 8 | *p++;
    return v;
}

/* ---- where the picture is ---- */
static int find_flac(uint32_t pos, uint32_t *off, uint32_t *len)
{
    uint8_t h[4], b[32];
    int found = ART_ENONE;
    for (int k = 0; k < 64; k++) {
        if (rd_at(pos, h, 4))
            return found;
        uint32_t n = be(h + 1, 3), p = pos + 4;
        if ((h[0] & 0x7f) == 6 && n > 32) {     /* PICTURE: type, MIME, description, sizes, data */
            uint32_t type, l;
            if (rd_at(p, b, 8))
                return ART_EREAD;
            type = be(b, 4);
            p += 8 + be(b + 4, 4);
            if (rd_at(p, b, 4))
                return ART_EREAD;
            p += 4 + be(b, 4) + 16;
            if (rd_at(p, b, 4))
                return ART_EREAD;
            l = be(b, 4);
            p += 4;
            if (p >= pos + 4 && p - (pos + 4) <= n && l <= n - (p - (pos + 4)) && (found || type == 3)) {
                *off = p;
                *len = l;
                found = 0;
                if (type == 3)                  /* the front cover: no need to look further */
                    return 0;
            }
        }
        if (h[0] & 0x80)
            break;
        pos += 4 + n;
    }
    return found;
}

static uint32_t syncsafe(const uint8_t *p)
{
    return (uint32_t)(p[0] & 0x7f) << 21 | (uint32_t)(p[1] & 0x7f) << 14 | (uint32_t)(p[2] & 0x7f) << 7 | (p[3] & 0x7f);
}

/* ID3v2.2 to 2.4: the first picture frame; *after: where the tag ends */
static int find_id3(uint32_t *off, uint32_t *len, uint32_t *after)
{
    uint8_t h[10], b[256];
    if (rd_at(0, h, 10))
        return ART_EREAD;
    uint32_t ver = h[3], end = 10 + syncsafe(h + 6), pos = 10, hl = ver == 2 ? 6 : 10;
    *after = end + ((h[5] & 0x10) ? 10 : 0);
    if (ver < 2 || ver > 4 || (h[5] & 0x80))    /* unsynchronised as a whole: not read */
        return ART_ENONE;
    if (h[5] & 0x40) {                          /* an extended header */
        if (rd_at(pos, b, 4))
            return ART_EREAD;
        pos += ver == 4 ? syncsafe(b) : 4 + be(b, 4);
    }
    for (int k = 0; k < 256 && pos + hl < end; k++) {
        if (rd_at(pos, h, hl))
            return ART_EREAD;
        if (!h[0])
            break;
        uint32_t n = ver == 2 ? be(h + 3, 3) : ver == 4 ? syncsafe(h + 4) : be(h + 4, 4);
        int pic = ver == 2 ? !memcmp(h, "PIC", 3) : !memcmp(h, "APIC", 4);
        pos += hl;
        if (n > end - pos)
            break;
        if (pic && n > 16) {                    /* text encoding, MIME, type, description, data: */
            uint32_t m = n < sizeof b ? n : sizeof b;       /* the JPEG starts where FF D8 FF is */
            if (rd_at(pos, b, m))
                return ART_EREAD;
            for (uint32_t i = 2; i + 3 <= m; i++)
                if (b[i] == 0xff && b[i + 1] == 0xd8 && b[i + 2] == 0xff) {
                    *off = pos + i;
                    *len = n - i;
                    return 0;
                }
        }
        pos += n;
    }
    return ART_ENONE;
}

/* MP4 (M4A): moov / udta / meta / ilst / covr / data. One box named 'name' among those lying
 * in [pos, end): its content's place, or 0 */
static uint32_t mp4_box(uint32_t pos, uint32_t end, const char *name, uint32_t *box_end)
{
    uint8_t h[16];
    for (int k = 0; k < 4096 && pos + 8 <= end; k++) {
        if (rd_at(pos, h, 8))
            return 0;
        uint32_t size = be(h, 4), head = 8;
        if (size == 1) {                        /* a 64-bit size (a large mdat) */
            if (rd_at(pos + 8, h + 8, 8) || be(h + 8, 4))
                return 0;                       /* 4 GiB or more: not a file we open */
            size = be(h + 12, 4);
            head = 16;
        } else if (!size) {
            size = end - pos;                   /* to the end of the file */
        }
        if (size < head || size > end - pos)
            return 0;
        if (!memcmp(h + 4, name, 4)) {
            *box_end = pos + size;
            return pos + head;
        }
        pos += size;
    }
    return 0;
}

static int find_mp4(uint32_t size, uint32_t *off, uint32_t *len)
{
    uint8_t h[4];
    uint32_t end = size, p;
    if (!(p = mp4_box(0, end, "moov", &end)) || !(p = mp4_box(p, end, "udta", &end)) ||
        !(p = mp4_box(p, end, "meta", &end)) || !(p = mp4_box(p + 4, end, "ilst", &end)) ||
        !(p = mp4_box(p, end, "covr", &end)) || !(p = mp4_box(p, end, "data", &end)))
        return ART_ENONE;
    if (end - p <= 8 || rd_at(p, h, 4))         /* the kind (13 JPEG, 14 PNG) and a locale, then */
        return ART_ENONE;                       /* the picture; a PNG is refused by the decoder */
    *off = p + 8;
    *len = end - p - 8;
    return 0;
}

int art_find(const struct fat_file *f, uint32_t *off, uint32_t *len)
{
    uint8_t h[4];
    uint32_t after = 0;
    in_open(f, 0, f->size);
    if (rd_at(0, h, 4))
        return ART_EREAD;
    if (!memcmp(h, "ID3", 3)) {
        int r = find_id3(off, len, &after);
        if (r != ART_ENONE)
            return r;
        if (rd_at(after, h, 4))                 /* a FLAC behind an ID3 tag: it happens */
            return ART_ENONE;
    }
    if (!memcmp(h, "fLaC", 4))
        return find_flac(after + 4, off, len);
    uint8_t t[8];
    if (!after && !rd_at(0, t, 8) && !memcmp(t + 4, "ftyp", 4))
        return find_mp4(f->size, off, len);
    return ART_ENONE;
}

/* ---- the picture reduced into the square ---- */
static struct {
    uint16_t *px;
    uint32_t w, h;              /* the source */
    uint32_t ow, oh, ox, oy;    /* where it goes */
    uint32_t done;              /* averaging: target rows written */
    uint8_t box, sh;
    uint8_t bgr;                /* the blocks are B, G, R (LVGL's TJpgDec) */
} sc;
static struct acc { uint16_t r, g, b, n; } acc[ACC_ROWS][T] BIGRAM;

static int sc_begin(uint16_t *px, uint32_t w, uint32_t h)
{
    uint32_t m = w > h ? w : h;
    if (!w || !h)
        return ART_EFORMAT;
    sc.px = px;
    sc.w = w;
    sc.h = h;
    sc.ow = w * T / m ? w * T / m : 1;
    sc.oh = h * T / m ? h * T / m : 1;
    sc.ox = (T - sc.ow) / 2;
    sc.oy = (T - sc.oh) / 2;
    sc.done = 0;
    sc.box = m >= 2 * T;
    sc.sh = 0;
    sc.bgr = 0;
    if (sc.box) {                               /* the sums are 16 bits wide */
        uint32_t per = (w / sc.ow + 1) * (h / sc.oh + 1);
        if (per * 255 > 65535)
            sc.sh = 2;
        if (per * 63 > 65535)
            return ART_EBIG;
        memset(acc, 0, sizeof acc);
    }
    return 0;
}

static uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b)
{
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

static void sc_flush(uint32_t upto)
{
    for (; sc.done < upto && sc.done < sc.oh; sc.done++) {
        struct acc *a = acc[sc.done % ACC_ROWS];
        uint16_t *o = sc.px + (sc.oy + sc.done) * T + sc.ox;
        for (uint32_t x = 0; x < sc.ow; x++)
            if (a[x].n)
                o[x] = rgb565(((uint32_t)a[x].r << sc.sh) / a[x].n, ((uint32_t)a[x].g << sc.sh) / a[x].n,
                              ((uint32_t)a[x].b << sc.sh) / a[x].n);
        memset(a, 0, sizeof acc[0]);
    }
}

/* A block of the source, w by h pixels of three bytes at (left, top); blocks come in rows, top to bottom */
static void sc_put(uint32_t left, uint32_t top, uint32_t w, uint32_t h, const uint8_t *rgb)
{
    if (left >= sc.w || top >= sc.h)
        return;
    uint32_t cw = w > sc.w - left ? sc.w - left : w, ch = h > sc.h - top ? sc.h - top : h, ri = sc.bgr ? 2 : 0;
    if (sc.box) {
        sc_flush(top * sc.oh / sc.h);
        for (uint32_t y = 0; y < ch; y++) {
            uint32_t dy = (top + y) * sc.oh / sc.h;
            if (dy - sc.done >= ACC_ROWS)
                continue;
            struct acc *a = acc[dy % ACC_ROWS];
            const uint8_t *p = rgb + y * w * 3;
            for (uint32_t x = 0; x < cw; x++, p += 3) {
                struct acc *q = &a[(left + x) * sc.ow / sc.w];
                q->r = (uint16_t)(q->r + (p[ri] >> sc.sh));
                q->g = (uint16_t)(q->g + (p[1] >> sc.sh));
                q->b = (uint16_t)(q->b + (p[2 - ri] >> sc.sh));
                q->n++;
            }
        }
        return;
    }
    /* about the same size, or smaller than the square: each target pixel takes the nearest */
    for (uint32_t dy = (top * sc.oh + sc.h - 1) / sc.h; dy < sc.oh; dy++) {
        uint32_t sy = dy * sc.h / sc.oh;
        if (sy >= top + ch)
            break;
        if (sy < top)
            continue;
        for (uint32_t dx = (left * sc.ow + sc.w - 1) / sc.w; dx < sc.ow; dx++) {
            uint32_t sx = dx * sc.w / sc.ow;
            if (sx >= left + cw)
                break;
            if (sx < left)
                continue;
            const uint8_t *p = rgb + ((sy - top) * w + (sx - left)) * 3;
            sc.px[(sc.oy + dy) * T + sc.ox + dx] = rgb565(p[ri], p[1], p[2 - ri]);
        }
    }
}

static void sc_end(void)
{
    if (sc.box)
        sc_flush(sc.oh);
}

/* ---- baseline: TJpgDec ---- */
static uint8_t pool[4096] BIGRAM;
static JDEC jdec BIGRAM;

static size_t tj_in(JDEC *jd, uint8_t *buf, size_t n)
{
    (void)jd;
    if (n > in.end - in.pos)
        n = in.end - in.pos;
    if (stop() || (buf && n && rd_at(in.pos, buf, (uint32_t)n)))
        return 0;
    in.pos += (uint32_t)n;
    return n;
}

static int tj_out(JDEC *jd, void *bitmap, JRECT *r)
{
    (void)jd;
    sc_put(r->left, r->top, (uint32_t)(r->right - r->left + 1), (uint32_t)(r->bottom - r->top + 1), bitmap);
    return 1;
}

static int baseline(uint32_t off, uint32_t end, uint16_t *px)
{
    int r;
    in.pos = off;
    in.end = end;
    if (jd_prepare(&jdec, tj_in, pool, sizeof pool, 0) != JDR_OK)
        return ART_EFORMAT;
    if ((r = sc_begin(px, jdec.width, jdec.height)))
        return r;
    sc.bgr = 1;
    if (jd_decomp(&jdec, tj_out, 0) != JDR_OK)
        return ART_EFORMAT;
    sc_end();
    return 0;
}

/* ---- progressive: the first DC scan only (ITU-T T.81, G.1.2.1) ---- */
static struct {
    uint16_t q0[4];                             /* the DC step of each quantisation table */
    struct { uint8_t bits[17], val[16], set; } hd[4];   /* the DC Huffman tables */
    struct { uint8_t id, h, v, tq, td; int32_t pred; } c[3];
    uint32_t w, h, nf, ri;
    uint32_t reg, nbits, marker;
} pj;

static uint32_t bit(void)
{
    if (!pj.nbits) {
        uint32_t b = 0;
        if (!pj.marker) {
            b = (uint32_t)byte();
            if (b == 0xff) {
                uint32_t m = (uint32_t)byte();
                if (m) {                        /* a marker: the scan's data ended, zeros follow */
                    pj.marker = m;
                    b = 0;
                }
            }
        }
        pj.reg = b;
        pj.nbits = 8;
    }
    return pj.reg >> --pj.nbits & 1;
}

static int dc_diff(int t)
{
    uint32_t code = 0, first = 0, idx = 0, s = 0xff;
    for (int l = 1; l <= 16; l++) {
        code = code << 1 | bit();
        if (code - first < pj.hd[t].bits[l]) {
            s = pj.hd[t].val[idx + code - first];
            break;
        }
        idx += pj.hd[t].bits[l];
        first = (first + pj.hd[t].bits[l]) << 1;
    }
    if (s > 15) {
        in.bad = 1;
        return 0;
    }
    if (!s)
        return 0;
    uint32_t v = 0;
    for (uint32_t i = 0; i < s; i++)
        v = v << 1 | bit();
    return v < 1u << (s - 1) ? (int)v - (int)((1u << s) - 1) : (int)v;
}

static uint8_t clamp8(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static int dc_scan(uint16_t *px, uint32_t ns, const uint8_t *sel, uint32_t al)
{
    uint32_t hmax = 1, vmax = 1, bw, bh, r;
    uint8_t smp[3][16], rgb[16 * 3];

    for (uint32_t i = 0; i < pj.nf; i++) {
        hmax = pj.c[i].h > hmax ? pj.c[i].h : hmax;
        vmax = pj.c[i].v > vmax ? pj.c[i].v : vmax;
    }
    if (ns == 1) {                              /* one component: its blocks in rows */
        bw = ((pj.w * pj.c[sel[0]].h + hmax - 1) / hmax + 7) / 8;
        bh = ((pj.h * pj.c[sel[0]].v + vmax - 1) / vmax + 7) / 8;
        hmax = vmax = 1;
    } else {                                    /* all of them: MCU after MCU */
        bw = (pj.w + 7) / 8;
        bh = (pj.h + 7) / 8;
    }
    if ((r = (uint32_t)sc_begin(px, bw, bh)))
        return (int)r;
    uint32_t mw = (bw + hmax - 1) / hmax, mh = (bh + vmax - 1) / vmax, left = pj.ri;
    for (uint32_t my = 0; my < mh; my++)
        for (uint32_t mx = 0; mx < mw; mx++) {
            if (pj.ri && !left) {               /* a restart marker: the predictions start again */
                if (!pj.marker) {
                    byte();
                    byte();
                }
                pj.marker = pj.nbits = 0;
                for (uint32_t i = 0; i < 3; i++)
                    pj.c[i].pred = 0;
                left = pj.ri;
            }
            left--;
            for (uint32_t i = 0; i < ns; i++) {
                uint32_t k = sel[i], ch = ns == 1 ? 1 : pj.c[k].h, cv = ns == 1 ? 1 : pj.c[k].v;
                for (uint32_t b = 0; b < ch * cv; b++) {
                    pj.c[k].pred += dc_diff(pj.c[k].td);
                    smp[i][b] = clamp8((pj.c[k].pred * (1 << al)) * (int)pj.q0[pj.c[k].tq] / 8 + 128);
                }
            }
            if (in.bad)
                return ART_EFORMAT;
            for (uint32_t y = 0; y < vmax; y++)
                for (uint32_t x = 0; x < hmax; x++) {
                    int v[3] = { 0, 128, 128 };
                    for (uint32_t i = 0; i < ns; i++) {
                        uint32_t k = sel[i], ch = ns == 1 ? 1 : pj.c[k].h, cv = ns == 1 ? 1 : pj.c[k].v;
                        v[i] = smp[i][(y * cv / vmax) * ch + x * ch / hmax];
                    }
                    uint8_t *o = rgb + (y * hmax + x) * 3;
                    int cb = v[1] - 128, cr = v[2] - 128;
                    o[0] = clamp8(v[0] + (cr * 359 >> 8));
                    o[1] = clamp8(v[0] - ((cb * 88 + cr * 183) >> 8));
                    o[2] = clamp8(v[0] + (cb * 454 >> 8));
                }
            sc_put(mx * hmax, my * vmax, hmax, vmax, rgb);
        }
    sc_end();
    return 0;
}

static int progressive(uint32_t off, uint32_t end, uint16_t *px)
{
    memset(&pj, 0, sizeof pj);
    in_open(in.f, off + 2, end);
    while (!in.bad) {
        uint32_t m, n;
        if (byte() != 0xff)
            return ART_EFORMAT;
        do
            m = (uint32_t)byte();
        while (m == 0xff && !in.bad);
        n = be16();
        if (n < 2)
            return ART_EFORMAT;
        n -= 2;
        switch (m) {
        case 0xdb:                              /* DQT: the first value of each table */
            while (n >= 65 && !in.bad) {
                uint32_t pt = (uint32_t)byte(), wide = pt >> 4, len = wide ? 128 : 64;
                uint32_t q = wide ? be16() : (uint32_t)byte();
                if (len + 1 > n)
                    return ART_EFORMAT;
                pj.q0[pt & 3] = (uint16_t)q;
                skip(len - (wide ? 2 : 1));
                n -= len + 1;
            }
            skip(n);
            break;
        case 0xc2:                              /* the frame */
            if (n < 6 || byte() != 8)
                return ART_EFORMAT;
            pj.h = be16();
            pj.w = be16();
            pj.nf = (uint32_t)byte();
            if ((pj.nf != 1 && pj.nf != 3) || n < 6 + 3 * pj.nf)
                return ART_EFORMAT;
            for (uint32_t i = 0; i < pj.nf; i++) {
                pj.c[i].id = (uint8_t)byte();
                uint32_t hv = (uint32_t)byte();
                pj.c[i].h = (uint8_t)(hv >> 4);
                pj.c[i].v = (uint8_t)(hv & 15);
                pj.c[i].tq = (uint8_t)(byte() & 3);
                if (!pj.c[i].h || pj.c[i].h > 4 || !pj.c[i].v || pj.c[i].v > 4)
                    return ART_EFORMAT;
            }
            skip(n - 6 - 3 * pj.nf);
            break;
        case 0xc4:                              /* DHT: the DC tables are kept */
            while (n >= 17 && !in.bad) {
                uint32_t ct = (uint32_t)byte(), sum = 0, keep = !(ct >> 4) && (ct & 15) < 4, t = ct & 3;
                uint8_t bits[17];
                for (int l = 1; l <= 16; l++)
                    sum += bits[l] = (uint8_t)byte();
                if (sum + 17 > n)
                    return ART_EFORMAT;
                keep = keep && sum <= 16;
                if (keep) {
                    memcpy(pj.hd[t].bits, bits, 17);
                    pj.hd[t].set = 1;
                }
                for (uint32_t i = 0; i < sum; i++) {
                    uint8_t v = (uint8_t)byte();
                    if (keep)
                        pj.hd[t].val[i] = v;
                }
                n -= 17 + sum;
            }
            skip(n);
            break;
        case 0xdd:
            if (n < 2)
                return ART_EFORMAT;
            pj.ri = be16();
            skip(n - 2);
            break;
        case 0xda: {                            /* the first scan: it must be the DC one */
            uint8_t sel[3];
            uint32_t ns = (uint32_t)byte();
            if (!pj.w || (ns != 1 && ns != pj.nf) || n < 4 + 2 * ns)
                return ART_EFORMAT;
            for (uint32_t i = 0; i < ns; i++) {
                uint32_t id = (uint32_t)byte(), tt = (uint32_t)byte(), k;
                for (k = 0; k < pj.nf && pj.c[k].id != id; k++)
                    ;
                if (k == pj.nf || !pj.hd[tt >> 4 & 3].set)
                    return ART_EFORMAT;
                pj.c[k].td = (uint8_t)(tt >> 4 & 3);
                sel[i] = (uint8_t)k;
            }
            uint32_t ss = (uint32_t)byte(), se = (uint32_t)byte(), a = (uint32_t)byte();
            skip(n - 4 - 2 * ns);
            if (ss || se || a >> 4 || in.bad || (ns == 1 && sel[0]))
                return ART_EFORMAT;
            return dc_scan(px, ns, sel, a & 15);
        }
        case 0xd9:
            return ART_EFORMAT;
        default:
            skip(n);
        }
    }
    return ART_EREAD;
}

static int decode(const struct fat_file *f, uint32_t off, uint32_t len, uint16_t *px, uint16_t bg)
{
    uint32_t end = off + len, kind = 0;
    for (uint32_t i = 0; i < T * T; i++)
        px[i] = bg;
    if (end < off || end > f->size)
        end = f->size;
    in_open(f, off, end);
    if (byte() != 0xff || byte() != 0xd8)
        return ART_EFORMAT;                     /* (a PNG, most often) */
    while (!in.bad && !kind) {                  /* which kind of frame */
        uint32_t m, n;
        if (byte() != 0xff)
            return ART_EFORMAT;
        do
            m = (uint32_t)byte();
        while (m == 0xff && !in.bad);
        if (m == 0xc0 || m == 0xc2)
            kind = m;
        else if (m == 0xda || m == 0xd9 || (n = be16()) < 2)
            return ART_EFORMAT;
        else
            skip(n - 2);
    }
    if (in.bad)
        return ART_EREAD;
    return kind == 0xc0 ? baseline(off, end, px) : progressive(off, end, px);
}

int art_decode(const struct fat_file *f, uint32_t off, uint32_t len, uint16_t *px, uint16_t bg)
{
    cancelled = 0;
    int r = decode(f, off, len, px, bg);
    return cancelled ? ART_ECANCEL : r;
}

int art_track(uint32_t track, uint16_t *px, uint16_t bg)
{
    struct lib_track t;
    uint32_t off, len;
    if (lib_track(track, &t))
        return ART_ENONE;
    struct fat_file f = { .vol = (uint8_t)t.vol, .contig = (uint8_t)t.contig, .cluster = t.cluster, .size = t.size };
    int r = art_find(&f, &off, &len);
    return r ? r : art_decode(&f, off, len, px, bg);
}
