/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The music pages (ui/pad.h): the artists with their initial in a column of its own, and an
 * artist's albums beside the songs of the album under the mark.
 *
 * Reading one name from the index costs about 10 ms on the device: the names shown are read
 * when the mark moves and kept; painting only draws what is kept. */
#include "music.h"
#include "app.h"
#include "library.h"
#include "libview.h"
#include "pad.h"

/* ---- artists ---- */
#define AROWS 5
#define AX    76
#define AW    (296 - 14 - AX)
#define AY    (PAD_TOP + 8)
#define AH    30

static uint32_t an, asel, atop, a_albums, a_sec = 0xffffffffu;
static char aname[AROWS][44], aletter[5], aprev[5], anext[5];
static uint32_t a_first(uint32_t want);

/* An initial as the column shows it: the letter, "#" for digits and signs, "" for none */
static void letter(char *out, uint32_t max, uint32_t k, int there)
{
    if (!there)
        out[0] = 0;
    else if (k >= 'a' && k <= 'z')
        lv_snprintf(out, max, "%c", (int)(k - 'a' + 'A'));
    else
        lv_snprintf(out, max, "%s", k ? "?" : "#");
}

static void name_of_artist(uint32_t id, char *out, uint32_t max)
{
    struct lib_artist a;
    out[0] = 0;
    if (lib_artist(id, &a) || lib_str(a.name, out, max) <= 0)
        lv_snprintf(out, max, "Unknown artist");
}

static void a_load(void)
{
    static char full[128];
    uint32_t id, k;
    if (asel >= an)
        asel = an ? an - 1 : 0;
    if (asel < atop)
        atop = asel;
    if (asel >= atop + AROWS)
        atop = asel - AROWS + 1;
    a_albums = 0;
    for (uint32_t r = 0; r < AROWS; r++) {
        aname[r][0] = 0;
        if (atop + r >= an || lbv_item(LBV_ARTISTS, 0, atop + r, &id))
            continue;
        name_of_artist(id, full, sizeof full);
        if (atop + r == asel)
            a_albums = lbv_count(LBV_ARTIST_ALBUMS, id);
        pad_fit(aname[r], sizeof aname[r], full, &ap30_font_14, atop + r == asel ? AW - 16 - 62 : AW - 16);
    }
    k = an ? app_lib_section(LBV_ARTISTS, 0, asel) : 0;
    if (k != a_sec) {                           /* another initial: the ones before and after it are looked
                                                 * for (some twenty names read: only when it changes) */
        uint32_t i = an ? a_first(k) : 0, j = an ? a_first(k + 1) : 0;
        a_sec = k;
        letter(aletter, sizeof aletter, k, 1);
        letter(aprev, sizeof aprev, i ? app_lib_section(LBV_ARTISTS, 0, i - 1) : 0, i > 0);
        letter(anext, sizeof anext, j < an ? app_lib_section(LBV_ARTISTS, 0, j) : 0, j < an);
    }
}

/* The first artist whose initial is not below 'want' (the initials only go up along the list) */
static uint32_t a_first(uint32_t want)
{
    uint32_t lo = 0, hi = an;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (app_lib_section(LBV_ARTISTS, 0, mid) < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void a_letter(int dir)
{
    uint32_t cur, i;
    if (!an)
        return;
    cur = app_lib_section(LBV_ARTISTS, 0, asel);
    if (dir > 0) {
        i = a_first(cur + 1);
        if (i < an)
            asel = i;
    } else {
        i = a_first(cur);                       /* the first of this initial, or of the one before */
        if (i == asel && i)
            i = a_first(app_lib_section(LBV_ARTISTS, 0, i - 1));
        asel = i;
    }
}

static void a_paint(lv_layer_t *l)
{
    char s[24];
    pad_fill(l, 0, PAD_TOP, 68, PAD_BOTTOM - PAD_TOP, P_BAR, 0);
    /* the initial before, this one between two arrows (Left and Right step it), the one after */
    pad_text(l, &ap30_font_14, 0x5e626d, 14, PAD_TOP + 42, 40, aprev, LV_TEXT_ALIGN_CENTER);
    pad_text(l, &ap30_font_20, P_ACCENT, 14, PAD_TOP + 70, 40, aletter, LV_TEXT_ALIGN_CENTER);
    pad_text(l, &ap30_font_14, 0x5e626d, 14, PAD_TOP + 105, 40, anext, LV_TEXT_ALIGN_CENTER);
    if (aprev[0]) {
        pad_line(l, 14, PAD_TOP + 77, 9, PAD_TOP + 83, 2, P_ACCENT);
        pad_line(l, 9, PAD_TOP + 83, 14, PAD_TOP + 89, 2, P_ACCENT);
    }
    if (anext[0]) {
        pad_line(l, 54, PAD_TOP + 77, 59, PAD_TOP + 83, 2, P_ACCENT);
        pad_line(l, 59, PAD_TOP + 83, 54, PAD_TOP + 89, 2, P_ACCENT);
    }
    if (!an) {
        pad_text(l, &ap30_font_14, P_DIM, AX, PAD_TOP + 70, AW, "No artists", LV_TEXT_ALIGN_LEFT);
        return;
    }
    for (uint32_t r = 0; r < AROWS && atop + r < an; r++) {
        int y = AY + (int)r * AH, here = atop + r == asel;
        if (here) {
            pad_fill(l, AX, y, AW, AH - 1, P_ACCENT, 8);
            lv_snprintf(s, sizeof s, a_albums == 1 ? "%u album" : "%u albums", (unsigned)a_albums);
            pad_text(l, &ap30_font_12, P_ON_ACC, AX + AW - 70, y + 6, 62, s, LV_TEXT_ALIGN_RIGHT);
        }
        pad_text(l, &ap30_font_14, here ? P_ON_ACC : P_TEXT, AX + 8, y + 5, AW - 16, aname[r], LV_TEXT_ALIGN_LEFT);
    }
}

static void a_hints(struct pad_hints *h)
{
    h->a = "Open";
    h->b = "Back";
    h->select = PAD_I_SHUFFLE;
}

static void albums_open(uint32_t artist);

/* Every song of the artist, in a queue played in no order */
static void a_shuffle(void)
{
    uint32_t *ids = app_ids(), n = 0, artist, album, na;
    if (!an || lbv_item(LBV_ARTISTS, 0, asel, &artist))
        return;
    na = lbv_count(LBV_ARTIST_ALBUMS, artist);
    for (uint32_t i = 0; i < na && n < APP_IDS; i++) {
        if (lbv_item(LBV_ARTIST_ALBUMS, artist, i, &album))
            continue;
        uint32_t nt = lbv_count(LBV_TRACKS, album);
        for (uint32_t j = 0; j < nt && n < APP_IDS; j++)
            if (!lbv_item(LBV_TRACKS, album, j, &ids[n]))
                n++;
    }
    if (n) {
        app_set_play_mode(1);                   /* (PLAY_SHUFFLE) */
        app_play(ids, n, 0);
    }
}

static int a_key(uint32_t k)
{
    uint32_t id;
    switch (k) {
    case LV_KEY_UP:
        if (asel)
            asel--;
        break;
    case LV_KEY_DOWN:
        if (asel + 1 < an)
            asel++;
        break;
    case LV_KEY_LEFT:
        a_letter(-1);
        break;
    case LV_KEY_RIGHT:
        a_letter(1);
        break;
    case LV_KEY_ENTER:
        if (an && !lbv_item(LBV_ARTISTS, 0, asel, &id))
            albums_open(id);
        return 1;
    case LV_KEY_END:
        a_shuffle();
        return 1;
    default:
        return 0;
    }
    a_load();
    pad_redraw();
    return 1;
}

static void a_describe(char *out, uint32_t max)
{
    uint32_t n = (uint32_t)lv_snprintf(out, max, "letter %s (%s before, %s after); %u of %u; ", aletter, aprev[0] ? aprev : "none",
                                       anext[0] ? anext : "none", (unsigned)(an ? asel + 1 : 0), (unsigned)an);
    for (uint32_t r = 0; r < AROWS && atop + r < an && n < max; r++)
        n += (uint32_t)lv_snprintf(out + n, max - n, "%s%s%s", atop + r == asel ? "[" : "", aname[r], atop + r == asel ? "] " : " / ");
}

static const struct pad_page artists = { "artists", a_paint, a_key, a_hints, a_describe, 0 };

void music_open_artists(void)
{
    an = lbv_count(LBV_ARTISTS, 0);
    a_sec = 0xffffffffu;
    a_load();
    pad_push(&artists);
}

/* ---- an artist's albums, and the songs of the one under the mark ---- */
#define LROWS 4
#define RROWS 6
#define LW    132
#define LY    (PAD_TOP + 24)
#define LH    34
#define RX    138
#define RW    (296 - 14 - RX)
#define RH    23

static uint32_t al_artist, ln, lsel, ltop, al_album, rn, rsel, rtop;
static char al_name[30], lname[LROWS][30], rname[RROWS][34];
static uint16_t lyear[LROWS], rnum[RROWS];

static void r_load(void)
{
    static char full[128];
    struct lib_track t;
    uint32_t id;
    if (rsel >= rn)
        rsel = rn ? rn - 1 : 0;
    if (rsel < rtop)
        rtop = rsel;
    if (rsel >= rtop + RROWS)
        rtop = rsel - RROWS + 1;
    for (uint32_t r = 0; r < RROWS; r++) {
        rname[r][0] = 0;
        rnum[r] = 0;
        if (rtop + r >= rn || lbv_item(LBV_TRACKS, al_album, rtop + r, &id) || lib_track(id, &t))
            continue;
        if (lib_str(t.title, full, sizeof full) <= 0)
            lib_str(t.file, full, sizeof full);
        rnum[r] = (uint16_t)(t.track ? t.track : rtop + r + 1);
        pad_fit(rname[r], sizeof rname[r], full, &ap30_font_12, RW - 30);
    }
}

static void l_load(void)
{
    static char full[128];
    struct lib_album al;
    uint32_t id;
    if (lsel >= ln)
        lsel = ln ? ln - 1 : 0;
    if (lsel < ltop)
        ltop = lsel;
    if (lsel >= ltop + LROWS)
        ltop = lsel - LROWS + 1;
    for (uint32_t r = 0; r < LROWS; r++) {
        lname[r][0] = 0;
        lyear[r] = 0;
        if (ltop + r >= ln || lbv_item(LBV_ARTIST_ALBUMS, al_artist, ltop + r, &id) || lib_album(id, &al))
            continue;
        if (lib_str(al.name, full, sizeof full) <= 0)
            lv_snprintf(full, sizeof full, "Unknown album");
        lyear[r] = (uint16_t)al.year;
        pad_fit(lname[r], sizeof lname[r], full, &ap30_font_12, LW - 26);
        if (ltop + r == lsel)
            al_album = id;
    }
    rn = ln ? lbv_count(LBV_TRACKS, al_album) : 0;
    rsel = rtop = 0;
    r_load();
}

static void al_paint(lv_layer_t *l)
{
    char s[24];
    pad_fill(l, 0, PAD_TOP, LW, PAD_BOTTOM - PAD_TOP, P_BAR, 0);
    pad_text(l, &ap30_font_12, P_DIM, 14, PAD_TOP + 4, LW - 20, al_name, LV_TEXT_ALIGN_LEFT);
    for (uint32_t r = 0; r < LROWS && ltop + r < ln; r++) {
        int y = LY + (int)r * LH, here = ltop + r == lsel;
        if (here)
            pad_fill(l, 8, y, LW - 14, LH - 2, P_ACCENT, 7);
        if (here && lyear[r]) {
            lv_snprintf(s, sizeof s, "%u", (unsigned)lyear[r]);
            pad_text(l, &ap30_font_12, P_ON_ACC, 14, y, LW - 26, lname[r], LV_TEXT_ALIGN_LEFT);
            pad_text(l, &ap30_font_12, P_ON_ACC, 14, y + 15, LW - 26, s, LV_TEXT_ALIGN_LEFT);
        } else
            pad_text(l, &ap30_font_12, here ? P_ON_ACC : P_TEXT, 14, y + 8, LW - 26, lname[r], LV_TEXT_ALIGN_LEFT);
    }
    lv_snprintf(s, sizeof s, "%u of %u", (unsigned)(rn ? rsel + 1 : 0), (unsigned)rn);
    pad_text(l, &ap30_font_12, P_DIM, RX + 6, PAD_TOP + 4, 60, "Songs", LV_TEXT_ALIGN_LEFT);
    pad_text(l, &ap30_font_12, P_DIM, RX + RW - 70, PAD_TOP + 4, 64, s, LV_TEXT_ALIGN_RIGHT);
    for (uint32_t r = 0; r < RROWS && rtop + r < rn; r++) {
        int y = LY + (int)r * RH, here = rtop + r == rsel;
        if (here)
            pad_frame(l, RX, y, RW, RH - 1, P_ACCENT, 6, 2);
        lv_snprintf(s, sizeof s, "%u", (unsigned)rnum[r]);
        pad_text(l, &ap30_font_12, here ? P_ACCENT : P_DIM, RX + 6, y + 3, 16, s, LV_TEXT_ALIGN_LEFT);
        pad_text(l, &ap30_font_12, here ? P_TEXT : P_DIM, RX + 24, y + 3, RW - 30, rname[r], LV_TEXT_ALIGN_LEFT);
    }
}

static void al_hints(struct pad_hints *h)
{
    h->a = PAD_I_PLAY;
    h->b = "Back";
    h->select = "Whole album";
}

/* The album under the mark as the queue, started at its song 'at' */
static void al_play(uint32_t at)
{
    uint32_t *ids = app_ids(), n = 0, start = 0;
    for (uint32_t j = 0; j < rn && n < APP_IDS; j++)
        if (!lbv_item(LBV_TRACKS, al_album, j, &ids[n])) {
            if (j == at)
                start = n;
            n++;
        }
    if (n)
        app_play(ids, n, start);
}

static int al_key(uint32_t k)
{
    switch (k) {
    case LV_KEY_UP:
        if (lsel) {
            lsel--;
            l_load();
        }
        break;
    case LV_KEY_DOWN:
        if (lsel + 1 < ln) {
            lsel++;
            l_load();
        }
        break;
    case LV_KEY_LEFT:
        if (rsel) {
            rsel--;
            r_load();
        }
        break;
    case LV_KEY_RIGHT:
        if (rsel + 1 < rn) {
            rsel++;
            r_load();
        }
        break;
    case LV_KEY_ENTER:
        al_play(rsel);
        return 1;
    case LV_KEY_END:
        al_play(0);
        return 1;
    default:
        return 0;
    }
    pad_redraw();
    return 1;
}

static void al_describe(char *out, uint32_t max)
{
    uint32_t n = (uint32_t)lv_snprintf(out, max, "%s; album %u of %u; song %u of %u; albums: ", al_name, (unsigned)(ln ? lsel + 1 : 0),
                                       (unsigned)ln, (unsigned)(rn ? rsel + 1 : 0), (unsigned)rn);
    for (uint32_t r = 0; r < LROWS && ltop + r < ln && n < max; r++)
        n += (uint32_t)lv_snprintf(out + n, max - n, "%s%s%s", ltop + r == lsel ? "[" : "", lname[r], ltop + r == lsel ? "] " : " / ");
    if (n < max)
        n += (uint32_t)lv_snprintf(out + n, max - n, "; songs: ");
    for (uint32_t r = 0; r < RROWS && rtop + r < rn && n < max; r++)
        n += (uint32_t)lv_snprintf(out + n, max - n, "%s%u %s%s", rtop + r == rsel ? "[" : "", (unsigned)rnum[r], rname[r],
                                   rtop + r == rsel ? "] " : " / ");
}

static const struct pad_page albums = { "albums", al_paint, al_key, al_hints, al_describe, 0 };

static void albums_open(uint32_t artist)
{
    static char full[128];
    al_artist = artist;
    name_of_artist(artist, full, sizeof full);
    pad_fit(al_name, sizeof al_name, full, &ap30_font_12, LW - 20);
    ln = lbv_count(LBV_ARTIST_ALBUMS, artist);
    lsel = ltop = 0;
    l_load();
    pad_push(&albums);
}
