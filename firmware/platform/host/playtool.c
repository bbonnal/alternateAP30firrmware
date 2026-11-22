/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* A file through the device's own decoder glue and equaliser, on the PC, into a WAV file: to
 * hear what a curve does before the device can play, and to test the decoders' glue.
 *
 *   ap30-play IN.flac|IN.mp3|IN.m4a|IN.opus|IN.ogg|IN.wv|IN.wav|IN.aiff OUT.wav [--eq NAME | --own a,b,c,d,e]
 *             [--at HZ,HZ,...] [--from MS]
 *
 * What is the device's: hifi/codec_flac.c, codec_mp3.c, codec_aac.c, codec_alac.c, codec_opus.c,
 * codec_vorbis.c (with hifi/oggpage.c and hifi/heap.c), codec_wavpack.c and codec_pcm.c with the decoders core B links (without the hardware filters and the assembly:
 * the decoders' portable C), svc/mp4.c reading the M4A container and making the packet stream
 * as core A does, svc/oggseek.c finding an Ogg file's length and the page of a seek, hifi/eqo.c and svc/eq_run.c in the output, svc/eq_feed.c and
 * svc/eq_design.c for the chain (the budget by rate included: a curve the device would leave
 * out at this rate is left out here). What is not: the input (the whole stream is there at
 * once), the ring (everything written goes to the file) and the upsampler of unusual rates.
 * The control block and the input ring (mp4.c writes into it) are memory at the addresses the
 * device has them. --from starts where a seek to that time would.
 * 16-bit sources give a 16-bit WAV, the others a 32-bit one (the ring's words). */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include "../../hifi/rt.h"
#include "eq.h"
#include "eq_feed.h"
#include "fat.h"
#include "mp4.h"
#include "oggseek.h"

#define DECODER(n) int n##_open(void); int n##_run(void);
DECODER(flac) DECODER(pcm) DECODER(mp3) DECODER(aac) DECODER(alac) DECODER(opus) DECODER(vorbis) DECODER(wavpack)
extern uint32_t heap_peak;              /* hifi/heap.c: Vorbis's memory */
static const struct decoder {
    const char *name;
    int (*open)(void), (*run)(void);
} decoders[] = {
    { "PCM", pcm_open, pcm_run }, { "FLAC", flac_open, flac_run }, { "MP3", mp3_open, mp3_run },
    { "AAC", aac_open, aac_run }, { "ALAC", alac_open, alac_run }, { "Opus", opus_open, opus_run },
    { "Vorbis", vorbis_open, vorbis_run }, { "WavPack", wavpack_open, wavpack_run },
};
enum { D_PCM, D_FLAC, D_MP3, D_AAC, D_ALAC, D_OPUS, D_VORBIS, D_WAVPACK };

/* ---- the input: the file ---- */
static uint8_t *file;
static uint32_t file_size;

uint32_t in_avail(void)
{
    return ctl->in_rd < file_size ? file_size - ctl->in_rd : 0;
}

int in_ended(void)
{
    return 1;
}

uint32_t in_peek_ahead(uint32_t off, void *dst, uint32_t n)
{
    uint32_t a = in_avail();
    a = a > off ? a - off : 0;
    n = n < a ? n : a;
    memcpy(dst, file + ctl->in_rd + off, n);
    return n;
}

uint32_t in_peek(void *dst, uint32_t n)
{
    return in_peek_ahead(0, dst, n);
}

uint32_t in_read(void *dst, uint32_t n)
{
    n = in_peek(dst, n);
    ctl->in_rd += n;
    return n;
}

uint32_t in_read_wait(void *dst, uint32_t n)
{
    return in_read(dst, n);
}

void in_skip(uint32_t n)
{
    uint32_t a = in_avail();
    ctl->in_rd += n < a ? n : a;
}

int in_seek(uint32_t pos)
{
    if (pos > file_size)
        return -1;
    ctl->in_rd = pos;
    return 0;
}

/* ---- what svc/mp4.c asks of core A: the file, and a log ---- */
int fat_pread(const struct fat_file *f, struct fat_cursor *c, uint32_t pos, void *buf, uint32_t n)
{
    (void)c;
    if (pos > f->size || n > f->size - pos)
        return -1;
    memcpy(buf, file + pos, n);
    return (int)n;
}

void *mp4_memcpy(void *d, const void *s, unsigned n);
void *mp4_memcpy(void *d, const void *s, unsigned n)       /* (mp4.c declares memcpy the device's way) */
{
    return memcpy(d, s, n);
}

void svc_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* The packet stream of an M4A file, whole: mp4.c writes it into the ring as on the device,
 * and it is taken from there piece by piece. 0, or mp4.c's refusal. */
static int m4a_stream(uint32_t seek_ms, struct mp4_track *t)
{
    static struct fat_file ff;
    void *ring = mmap((void *)(uintptr_t)HP_IN_BASE, HP_IN_SIZE, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (ring != (void *)(uintptr_t)HP_IN_BASE) {
        fprintf(stderr, "ap30-play: no memory at the input ring's address\n");
        exit(3);
    }
    ff.size = file_size;
    int r = mp4_open(&ff, seek_ms, t);
    if (r)
        return r;
    uint8_t *s = 0;
    uint32_t wr = 0, cap = 0, nr;
    while (!mp4_done()) {
        uint32_t n = mp4_feed(wr, HP_IN_SIZE / 2, &nr);     /* (from a place in the ring that moves) */
        if (!n && !mp4_done()) {
            fprintf(stderr, "ap30-play: the container's reader gives nothing and is not done\n");
            exit(3);
        }
        if (wr + n > cap && !(s = realloc(s, cap = 2 * cap + n)))
            exit(3);
        for (uint32_t i = 0; i < n; i++)
            s[wr + i] = ((const uint8_t *)ring)[(wr + i) % HP_IN_SIZE];
        wr += n;
    }
    free(file);                         /* (mp4.c does not read the file after it is done) */
    file = s;
    file_size = wr;
    return 0;
}

void rt_wait(void)
{
    fprintf(stderr, "ap30-play: the decoder waits, and nothing more can come\n");
    exit(3);
}

/* ---- the decoder's memory: as much as core B's smallest image leaves ---- */
#define HEAP (128 * 1024)
static uint64_t heap[HEAP / 8];
static uint32_t heap_next;
uint32_t rt_heap_peak;

void rt_heap_reset(void)
{
    heap_next = 0;
}

void *rt_alloc(uint32_t n)
{
    n = (n + 7) & ~7u;
    if (n > HEAP - heap_next)
        return 0;
    void *p = (uint8_t *)heap + heap_next;
    heap_next += n;
    if (heap_next > rt_heap_peak)
        rt_heap_peak = heap_next;
    return p;
}

/* ---- the output: every word, through the equaliser's layer ---- */
static uint32_t *out;
static uint32_t out_n, out_cap;

static uint32_t eqo_raw_space(void) { return 1 << 16; }
static void eqo_raw_word(uint32_t w)
{
    if (out_n == out_cap) {
        out_cap = out_cap ? 2 * out_cap : 1 << 20;
        out = realloc(out, (size_t)out_cap * 4);
        if (!out)
            exit(3);
    }
    out[out_n++] = w;
}
static void eqo_raw_write(const uint32_t *w, uint32_t words)
{
    while (words--)
        eqo_raw_word(*w++);
}
static void eqo_wait(void) {}
static uint32_t eqo_ctl_seq(void) { return ctl->eq_seq; }
static void eqo_ctl_copy(struct eq_coefs *k)
{
    memcpy(k, (const void *)&ctl->eq, sizeof *k);
}

#include "../../hifi/eqo.c"

uint32_t out_space(void) { return fin_space(); }
void out_word(uint32_t w) { fin_word(w); }
void out_write(const uint32_t *w, uint32_t words) { fin_write(w, words); }
void out_done(uint32_t frames) { ctl->frames += frames; }

static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); }

static int usage(void)
{
    fprintf(stderr, "usage: ap30-play IN.flac|IN.mp3|IN.m4a|IN.opus|IN.ogg|IN.wv|IN.wav|IN.aiff OUT.wav [--eq NAME | --own a,b,c,d,e]\n"
            "                 [--at HZ,HZ,...] [--from MS]\n"
            "curves:");
    for (unsigned i = 0; i < eq_preset_count; i++)
        fprintf(stderr, " \"%s\"", eq_presets[i].name);
    fprintf(stderr, "\n--own: the gains in dB (-12 to 12) at");
    for (unsigned i = 0; i < EQ_CUSTOM_BANDS; i++)
        fprintf(stderr, " %u", eq_custom_hz[i]);
    fprintf(stderr, " Hz\n--at: says what the chain does at these frequencies\n"
            "--from: starts where a seek to that time (milliseconds) would\n");
    return 2;
}

int main(int argc, char **argv)
{
    struct eq_curve curve = { 0 };
    const char *name = "none", *at = 0;
    uint32_t from = 0;
    if (argc < 3)
        return usage();
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--eq") && i + 1 < argc) {
            unsigned p = 0;
            while (p < eq_preset_count && strcasecmp(eq_presets[p].name, argv[i + 1]))
                p++;
            if (p == eq_preset_count)
                return usage();
            curve = eq_presets[p].curve;
            name = eq_presets[p].name;
            i++;
        } else if (!strcmp(argv[i], "--own") && i + 1 < argc) {
            int g[EQ_CUSTOM_BANDS] = { 0 };        /* (bands not given stay at 0 dB) */
            int8_t g8[EQ_CUSTOM_BANDS];
            if (sscanf(argv[++i], "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", g, g + 1, g + 2, g + 3, g + 4, g + 5, g + 6, g + 7, g + 8,
                       g + 9) < 1)
                return usage();
            for (int b = 0; b < EQ_CUSTOM_BANDS; b++) {
                if (g[b] < -12 || g[b] > 12)
                    return usage();
                g8[b] = (int8_t)g[b];
            }
            eq_custom_curve(g8, &curve);
            name = "own";
        } else if (!strcmp(argv[i], "--at") && i + 1 < argc)
            at = argv[++i];
        else if (!strcmp(argv[i], "--from") && i + 1 < argc)
            from = (uint32_t)strtoul(argv[++i], 0, 10);
        else
            return usage();
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f || fseek(f, 0, SEEK_END) || ftell(f) <= 0 || ftell(f) > 0x7fffffff) {
        fprintf(stderr, "ap30-play: cannot read %s\n", argv[1]);
        return 1;
    }
    file_size = (uint32_t)ftell(f);
    file = malloc(file_size);
    rewind(f);
    if (!file || fread(file, 1, file_size, f) != file_size)
        return 1;
    fclose(f);

    void *page = mmap((void *)(uintptr_t)HP_CTL_ADDR, 4096, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (page != (void *)(uintptr_t)HP_CTL_ADDR) {
        fprintf(stderr, "ap30-play: no memory at the control block's address\n");
        return 3;
    }
    int d = D_PCM;
    uint32_t tag = 0;                   /* an ID3v2 tag before the stream */
    if (file_size >= 10 && !memcmp(file, "ID3", 3))
        tag = 10 + ((file[6] & 0x7fu) << 21 | (file[7] & 0x7fu) << 14 | (file[8] & 0x7fu) << 7 | (file[9] & 0x7fu));
    const char *ext = strrchr(argv[1], '.');
    if (file_size >= 4 && !memcmp(file, "fLaC", 4))
        d = D_FLAC;
    else if (tag && tag + 4 <= file_size && !memcmp(file + tag, "fLaC", 4)) {
        d = D_FLAC;                     /* core A starts the stream after the tag */
        memmove(file, file + tag, file_size -= tag);
    } else if (file_size >= 12 && !memcmp(file + 4, "ftyp", 4)) {
        struct mp4_track t;
        int r = m4a_stream(from, &t);
        if (r) {
            fprintf(stderr, "ap30-play: the container's reader refuses the file (error %d, reason %u)\n", -r, (unsigned)t.why);
            return 1;
        }
        d = t.codec == HP_CODEC_ALAC ? D_ALAC : D_AAC;
    } else if (file_size >= 64 && !memcmp(file, "OggS", 4)) {
        /* the first packet says which; the length and the page a seek starts from are core A's
         * to find (svc/oggseek.c) */
        d = !memcmp(file + 28, "OpusHead", 8) ? D_OPUS : D_VORBIS;
        static struct fat_file ff;
        ff.size = file_size;
        uint64_t end = ogg_end_granule(&ff);
        ctl->end_granule_lo = (uint32_t)end;
        ctl->end_granule_hi = (uint32_t)(end >> 32);
        uint32_t rate = ogg_rate(&ff), reads = 0;
        uint64_t g = (uint64_t)from * rate / 1000;
        if (d == D_OPUS)                    /* (as svc/player.c) */
            g = g > OPUS_PREROLL ? g - OPUS_PREROLL : 0;
        if (rate && g)                      /* (the page where the comments end: not looked for here) */
            ctl->seek_offset = ogg_page_before(&ff, g, end, 0, &reads);
    } else if (file_size >= 32 && !memcmp(file, "wvpk", 4))
        d = D_WAVPACK;
    else if (tag || (ext && !strcasecmp(ext, ".mp3")))
        d = D_MP3;                      /* (its glue skips the tag itself) */
    ctl->in_end = ctl->in_wr = file_size;
    ctl->seek_ms = d == D_AAC || d == D_ALAC ? 0 : from;    /* (M4A: the stream starts there already) */

    int r;
    while ((r = decoders[d].open()) == 1 && in_avail())
        ;
    if (r) {
        fprintf(stderr, "ap30-play: the decoder refuses the file (error %d, reason %u)\n", r < 0 ? -r : r, (unsigned)ctl->why);
        return 1;
    }
    uint32_t fb = ctl->frame_bytes, rate = ctl->rate;
    eqf_target(&ctl->eq_seq, &ctl->eq);
    eqf_curve(&curve);
    eqf_track(rate);
    eqo_start(fb);
    while ((r = decoders[d].run()) == 1)
        ;
    if (r != 2) {
        fprintf(stderr, "ap30-play: the decoder stopped (%d) after %u frames\n", r, (unsigned)ctl->frames);
        return 1;
    }
    fin_flush();

    printf("%s: %u Hz, %u channels, %u bits, %u frames from %u of %u, decoder memory %u bytes, %u errors\n",
           decoders[d].name, (unsigned)rate, (unsigned)ctl->channels, (unsigned)ctl->bits, (unsigned)ctl->frames,
           (unsigned)ctl->start_frame, (unsigned)ctl->total_frames, (unsigned)(d == D_VORBIS ? heap_peak : d == D_WAVPACK ? ctl->error_info & 0xffffff : rt_heap_peak),
           /* (Vorbis keeps its memory's peak there, WavPack the peak and its errors above it) */
           (unsigned)(d == D_VORBIS ? 0 : d == D_WAVPACK ? ctl->error_info >> 24 : ctl->error_info));
    static const char *const says[] = { "nothing to do, the samples are untouched", "at work",
                                        "left out at this rate (the device would too), the samples are untouched" };
    printf("curve %s: %s", name, says[eqf_state()]);
    if (eqf_state() == EQF_ON)
        printf(", %u filters, level %+.2f dB to make room", (unsigned)eqo.k.n,
               eq_response_db(&eqo.k, rate, 1000, 1) - eq_response_db(&eqo.k, rate, 1000, 0));
    printf("\n");
    for (const char *p = at; p && *p;) {
        char *e;
        double hz = strtod(p, &e);
        if (e == p)
            break;
        printf("at %g Hz: %+.3f dB\n", hz, eqf_state() == EQF_ON ? eq_response_db(&eqo.k, rate, hz, 1) : 0.0);
        p = *e == ',' ? e + 1 : e;
    }

    uint32_t frames = out_n / (fb / 4), bytes = fb == 4 ? 2 : 4;
    f = fopen(argv[2], "wb");
    if (!f) {
        fprintf(stderr, "ap30-play: cannot write %s\n", argv[2]);
        return 1;
    }
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + frames * 2 * bytes);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 2);
    put32(f, rate);
    put32(f, rate * 2 * bytes);
    put16(f, 2 * bytes);
    put16(f, 8 * bytes);
    fwrite("data", 1, 4, f);
    put32(f, frames * 2 * bytes);
    for (uint32_t i = 0; i < out_n; i++)        /* a 4-byte frame is left then right already */
        put32(f, out[i]);
    if (fclose(f))
        return 1;
    free(out);
    free(file);
    return 0;
}
