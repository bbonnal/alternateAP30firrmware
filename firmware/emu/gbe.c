/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#include "gbe.h"

/* Sound: minigb_apu, compiled in here so that its settings sit in one place. The core calls
 * audio_read() and audio_write() for 0xFF10-0xFF3F; renamed, the firmware has an audio_write()
 * of its own. The registers always go through it (games read them back); the synthesis runs
 * only when gbe_audio() is called. */
#define MINIGB_APU_AUDIO_FORMAT_S16SYS
#define AUDIO_SAMPLE_RATE GBE_RATE
#include "minigb_apu.c"
#undef MAX
#undef MIN
_Static_assert(AUDIO_SAMPLES == GBE_AUDIO_FRAMES, "gbe.h: GBE_AUDIO_FRAMES");
static struct minigb_apu_ctx apu;
#define audio_read(a) minigb_apu_audio_read(&apu, (uint16_t)(a))
#define audio_write(a, v) minigb_apu_audio_write(&apu, (uint16_t)(a), (uint8_t)(v))

#define ENABLE_SOUND 1
#define ENABLE_LCD 1
struct gb_s;                    /* the header declares functions on it before it defines it */
static void draw_line(struct gb_s *gb);
#define WALNUT_GB_DRAW_LINE_HOOK draw_line
#include "walnut_cgb.h"
#include "gbline.h"

int gbe_fastline = 1;           /* 0: the core's own line drawing (comparison) */

static void draw_line(struct gb_s *g)
{
    if (gbe_fastline)
        gbline_draw(g);
    else
        __gb_draw_line_orig(g);
}

static struct gb_s gb;
static const struct gbe_host *host;
static uint8_t sram[GBE_SRAM_MAX];
static uint32_t sram_size;
static int sram_dirty, failed;

/* ---- the bank cache: bank 0 always in, the others least recently used out ---- */
static uint8_t bank_mem[GBE_BANKS][0x4000];
static uint16_t bank_of[GBE_BANKS];             /* which bank a slot holds, 0xffff: none */
static uint32_t bank_age[GBE_BANKS], age;
static uint8_t slot_of[512];                    /* bank -> slot + 1, 0: not in */
uint32_t gbe_bank_loads, gbe_bank_hits;
int gbe_dualfetch = 1;           /* the core's faster two-opcode dispatch */

static const uint8_t *bank(uint32_t b)
{
    b &= 511;
    uint32_t s = slot_of[b];
    if (s) {
        bank_age[s - 1] = ++age;
        gbe_bank_hits++;
        return bank_mem[s - 1];
    }
    uint32_t v = 1;                             /* slot 0 is bank 0's, never given away */
    for (uint32_t i = 2; i < GBE_BANKS; i++)
        if (bank_age[i] < bank_age[v])
            v = i;
    if (!b)
        v = 0;
    if (bank_of[v] != 0xffff)
        slot_of[bank_of[v]] = 0;
    if (host->rom_read(b << 14, bank_mem[v], 0x4000))
        failed = 1;
    bank_of[v] = (uint16_t)b;
    slot_of[b] = (uint8_t)(v + 1);
    bank_age[v] = ++age;
    gbe_bank_loads++;
    return bank_mem[v];
}

static uint8_t rom8(struct gb_s *g, const uint_fast32_t a)
{
    (void)g;
    return bank(a >> 14)[a & 0x3fff];
}

static uint16_t rom16(struct gb_s *g, const uint_fast32_t a)
{
    if ((a & 0x3fff) <= 0x3ffe) {
        const uint8_t *p = bank(a >> 14) + (a & 0x3fff);
        return (uint16_t)(p[0] | p[1] << 8);
    }
    return (uint16_t)(rom8(g, a) | rom8(g, a + 1) << 8);
}

static uint32_t rom32(struct gb_s *g, const uint_fast32_t a)
{
    if ((a & 0x3fff) <= 0x3ffc) {
        const uint8_t *p = bank(a >> 14) + (a & 0x3fff);
        return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
    }
    return rom16(g, a) | (uint32_t)rom16(g, a + 2) << 16;
}

static uint8_t ram_read(struct gb_s *g, const uint_fast32_t a)
{
    (void)g;
    return a < sram_size ? sram[a] : 0xff;
}

static void ram_write(struct gb_s *g, const uint_fast32_t a, const uint8_t v)
{
    (void)g;
    if (a < sram_size && sram[a] != v) {
        sram[a] = v;
        sram_dirty = 1;
    }
}

static void on_error(struct gb_s *g, const enum gb_error_e e, const uint16_t addr)
{
    (void)g;
    (void)e;
    (void)addr;
    failed = 1;
}

/* A line from the core: Color games give indexes into the 64 colours the core keeps ready in
 * RGB565; the others give a shade (0-3) and which of the three palettes it came from. */
static void on_line(struct gb_s *g, const uint8_t *pixels, const uint_fast8_t y)
{
    static const uint16_t grey[4] = { 0xe7da, 0x8e0e, 0x334a, 0x08c4 };     /* the old green tint */
    uint16_t px[GBE_W];

    if (g->cgb.cgbMode)
        for (int x = 0; x < GBE_W; x++)
            px[x] = g->cgb.fixPalette[pixels[x]];
    else
        for (int x = 0; x < GBE_W; x++)
            px[x] = grey[pixels[x] & 3];
    host->line(px, y);
}

int gbe_start(const struct gbe_host *h)
{
    host = h;
    failed = 0;
    age = 0;
    gbe_bank_loads = gbe_bank_hits = 0;
    for (int i = 0; i < GBE_BANKS; i++) {
        bank_of[i] = 0xffff;
        bank_age[i] = 0;
    }
    memset(slot_of, 0, sizeof slot_of);
    memset(sram, 0xff, sizeof sram);
    bank(0);
    if (failed)
        return -1;
    minigb_apu_audio_init(&apu);                /* before the core: its start-up writes a register */
    enum gb_init_error_e e = gb_init(&gb, rom8, rom16, rom32, ram_read, ram_write, on_error, 0);
    if (e == GB_INIT_CARTRIDGE_UNSUPPORTED)
        return -2;
    if (e != GB_INIT_NO_ERROR)
        return -3;
    size_t n = 0;
    if (gb_get_save_size_s(&gb, &n) || n > GBE_SRAM_MAX)
        return -4;
    sram_size = (uint32_t)n;
    gbline_init();
    gb_init_lcd(&gb, on_line);
    return 0;
}

void gbe_frame(uint8_t keys, int draw)
{
    gb.direct.joypad = (uint8_t)~keys;          /* the core wants 0 = held */
    gb.direct.frame_skip = 0;
    void (*keep)(struct gb_s *, const uint8_t *, const uint_fast8_t) = gb.display.lcd_draw_line;
    if (!draw)                                  /* run the frame without its lines */
        gb.display.lcd_draw_line = 0;
    if (gbe_dualfetch)
        gb_run_frame_dualfetch(&gb);
    else
        gb_run_frame(&gb);
    gb.display.lcd_draw_line = keep;
}

/* The chip's output sits on a steady level (the console had a capacitor behind it, the
 * headphones here have none): taken out with the console's own time constant, about 250
 * samples. */
static int32_t dc[2];                           /* the steady level, times 256 */

void gbe_audio(int16_t *out)
{
    minigb_apu_audio_callback(&apu, out);
    for (int i = 0; i < GBE_AUDIO_FRAMES * 2; i++) {
        int32_t *d = &dc[i & 1], v = out[i];
        *d += v - (*d >> 8);
        v -= *d >> 8;
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

const char *gbe_title(void)
{
    static char t[17];
    return gb_get_rom_name(&gb, t);
}

int gbe_is_color(void)
{
    return gb.cgb.cgbMode != 0;
}

uint8_t *gbe_sram(uint32_t *size)
{
    *size = sram_size;
    return sram;
}

int gbe_sram_changed(void)
{
    int d = sram_dirty;
    sram_dirty = 0;
    return d;
}

/* ---- the whole machine to a file and back ----
 * A head (what the state belongs to), the parts as they lie in memory, a sum over the parts.
 * The parts hold addresses of this program's functions: they are put back after a load, never
 * taken from the file. A state is good for the build that wrote it and the ROM it was made
 * with; anything else is refused before the machine is touched. */
#define STATE_MAGIC "AP30GBS1"
struct state_head {
    char magic[8];
    uint32_t gb_size, apu_size, sram_size, rom_id;
};
struct state_part {
    void *p;
    uint32_t n;
};

static uint32_t fnv(uint32_t h, const void *p, uint32_t n)
{
    for (const uint8_t *b = p; n; n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

static void state_head(struct state_head *h)
{
    memset(h, 0, sizeof *h);
    memcpy(h->magic, STATE_MAGIC, 8);
    h->gb_size = sizeof gb;
    h->apu_size = sizeof apu;
    h->sram_size = sram_size;
    h->rom_id = fnv(2166136261u, bank(0) + 0x100, 0x50);    /* the cartridge's header */
}

static int state_parts(struct state_part *pt)
{
    pt[0] = (struct state_part){ &gb, sizeof gb };
    pt[1] = (struct state_part){ &apu, sizeof apu };
    pt[2] = (struct state_part){ dc, sizeof dc };
    pt[3] = (struct state_part){ sram, sram_size };
    return 4;
}

int gbe_state_save(gbe_io write, void *ctx)
{
    struct state_head h;
    struct state_part pt[4];
    uint32_t sum = 2166136261u;
    int n = state_parts(pt);

    state_head(&h);
    if (write(ctx, &h, sizeof h))
        return -1;
    for (int i = 0; i < n; i++) {
        sum = fnv(sum, pt[i].p, pt[i].n);
        if (pt[i].n && write(ctx, pt[i].p, pt[i].n))
            return -1;
    }
    return write(ctx, &sum, sizeof sum) ? -1 : 0;
}

int gbe_state_load(gbe_io read, void *ctx)
{
    struct state_head h, mine;
    struct state_part pt[4];
    uint32_t sum = 2166136261u, theirs = 0;
    int n = state_parts(pt), bad = 0;

    state_head(&mine);
    if (read(ctx, &h, sizeof h) || memcmp(&h, &mine, sizeof h))
        return -1;
    struct gb_s *k = &gb;                       /* this program's functions, kept over the load */
    __typeof__(k->gb_serial_tx) tx = k->gb_serial_tx;
    __typeof__(k->gb_serial_rx) rx = k->gb_serial_rx;
    __typeof__(k->gb_bootrom_read) boot = k->gb_bootrom_read;
    __typeof__(k->display.lcd_draw_line) draw = k->display.lcd_draw_line;
    void *priv = k->direct.priv;
    for (int i = 0; i < n && !bad; i++) {
        bad = pt[i].n && read(ctx, pt[i].p, pt[i].n);
        sum = fnv(sum, pt[i].p, pt[i].n);
    }
    bad = bad || read(ctx, &theirs, sizeof theirs) || theirs != sum;
    k->gb_rom_read = rom8;
    k->gb_rom_read_16bit = rom16;
    k->gb_rom_read_32bit = rom32;
    k->gb_cart_ram_read = ram_read;
    k->gb_cart_ram_write = ram_write;
    k->gb_error = on_error;
    k->gb_serial_tx = tx;
    k->gb_serial_rx = rx;
    k->gb_bootrom_read = boot;
    k->display.lcd_draw_line = draw;
    k->direct.priv = priv;
    sram_dirty = 0;
    return bad ? -2 : 0;
}
