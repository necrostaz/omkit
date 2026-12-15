/* The favourites' hints (hint.h: Add, Del, Full, Added) built on the camera from its own user interface font and its INFO
 * key icon, read from memory as data: no firmware drawing code is called, nothing of the firmware is copied anywhere but
 * into the four 140 x 40 pictures in RAM. The rule of their look: docs/platform/om5m2/ui.md, section 4.6.1.
 *
 * The data, as the firmware keeps it (docs/platform/om5m2/ui.md, section 4.6.2):
 *  - the font of the menu language: one record of resource block 0x0101 in RAM; +8 the line's height (px), +16 a table of
 *    256 page pointers (the code's high byte), a page 256 glyph record pointers (the low byte); all pointers absolute.
 *    A glyph record: +0 the box's width, +1 its height, +2 its top row from the line's top (signed), +4 the bitmap, +8 the
 *    left bearing (signed), +9 the advance, +10 the right bearing (signed), +11 and +12 the paddings left and right;
 *  - the key icons of the strings (@A0xx@): word +0 of record 0 (the picture record) points at a table of icon pointers
 *    from code 0xA000; an icon: u16 width, u16 height, +4 its bitmap. @A012@ is the INFO key;
 *  - a bitmap: 12 bits lines - 1, 12 bits width - 1, a format byte (2), then runs: a byte {value << 4 | run - 1}, a run
 *    never past its row. The values: 0 none, 1 the fill, 2 and 3 steps from the fill to the edge, 4 the edge, 5 and 6
 *    steps outwards - the camera's own picture values (its "Reset OK Hold" 10167 uses the same seven), here mapped to the
 *    meaning values of the modules' pictures (OMK_ICON_*: 1 sign, 2 outline, 3 / 4 steps, 5 edge, 6 halo).
 *
 * The picture: the heart (the module's own, cut from its fallback picture: the first run of columns), 1 column, the word
 * (its capitals' top on row HF_CAP_TOP, as 10167's "Reset"), 1 column, the INFO icon (Add and Del) in the middle of the
 * rows; the whole centred in the 140 columns. Every pointer, size and value is checked before it is used; any failure -
 * an error code, and the caller keeps the module's pictures. Also run by the host tests on a font of their own
 * (tests/host/test_hintfont.c) */
#ifndef HINTFONT_H
#define HINTFONT_H

#include "omk_types.h"

#define HF_W 140                            /* the picture: the camera's "Reset OK Hold" (10167) */
#define HF_H 40
#define HF_PACKED (HF_W / 2 * HF_H)         /* its 4-bit pixels, the module resources' layout (two to a byte, high first) */
#define HF_WORK 200                         /* the work canvas before the picture is centred */
#define HF_WORD_W 160                       /* the word's own canvas */
#define HF_BMP_MAX 4096                     /* a decoded bitmap at most (a glyph 64 x 64, the icon 96 x 40) */
#define HF_GLYPH_MAX 64
#define HF_ICON_W_MAX 96
#define HF_LINE_MIN 40                      /* the font's line height: 46..48 in every language of E148 1.1 */
#define HF_LINE_MAX 56
#define HF_PAGES 256
#define HF_HEAD 16                          /* the font's header before its page table */
#define HF_CAP_TOP 8                        /* the capitals' first row (10167: rows 8..32) */
#define HF_GAP 1                            /* columns between the outlines of two parts */
#define HF_HEART_MIN 12                     /* the heart's columns: 23 in FILMLOOK's pictures */
#define HF_HEART_MAX 32
#define HF_ICON_FIRST 0xa000u               /* the key icons' first code */
#define HF_ICON_COUNT 131
#define HF_ICON_INFO 0xa012u
#define HF_WORD_MAX 8
#define HF_HINTS 4                          /* Add, Del, Full, Added: hint.h HINT_ADD.. */

/* What failed: the caller logs it and keeps the module's pictures */
enum { HF_OK, HF_E_WINDOW, HF_E_HEADER, HF_E_PAGES, HF_E_GLYPH, HF_E_BITMAP, HF_E_ICON, HF_E_ROWS, HF_E_WIDE, HF_E_HEART,
       HF_E_MEMORY, HF_ERRORS };

static const char *const hf_error[HF_ERRORS] = {
    "ok", "no font where the loader puts it", "the font's header", "the font's page table", "a glyph's record",
    "a bitmap", "the INFO key icon", "a glyph outside the 40 rows", "wider than 140 columns", "the module's heart",
    "no memory"};

/* The hints' words and keys, in the order of hint.h HINT_ADD.. (the module's pictures OMK_LOOK_PIC_HINT_ADD..) */
static const char *const hf_words[HF_HINTS] = {"Add", "Del", "Full", "Added"};
static const u8 hf_keys[HF_HINTS] = {1, 1, 0, 0};

/* A window of memory: device addresses at..at + size, read at p (the device's address itself on the camera) */
typedef struct {
    const volatile u8 *p;
    u32 at, size;
} hf_win;

typedef struct {
    u32 bmp, w, h, box_w, width, pad_l, pad_r;
    s32 top, lsb, rsb;
} hf_glyph;

/* The builder's work memory (about 18.5 KB: the caller's, freed after) */
typedef struct {
    u8 canvas[HF_H][HF_WORK];
    u8 word[HF_H][HF_WORD_W];
    u8 bmp[HF_BMP_MAX];
    hf_glyph g[HF_WORD_MAX];
    s32 xs[HF_WORD_MAX];
} hf_scratch;

/* The camera's values to the meaning values, and which meaning stays on top where two parts meet (lower first): the
 * sign, its steps, the outline, the edge, the halo, nothing */
static const u8 hf_mean[7] = {0, 1, 3, 4, 2, 5, 6};
static const u8 hf_pri[7] = {9, 0, 3, 1, 2, 4, 5};

static inline int hf_in(const hf_win *m, u32 a, u32 n)
{
    return a >= m->at && a - m->at <= m->size && n <= m->size - (a - m->at);
}

static inline u32 hf_u8(const hf_win *m, u32 a)
{
    return m->p[a - m->at];
}

static inline u32 hf_u32(const hf_win *m, u32 a)
{
    return hf_u8(m, a) | hf_u8(m, a + 1) << 8 | hf_u8(m, a + 2) << 16 | hf_u8(m, a + 3) << 24;
}

static inline s32 hf_s8(const hf_win *m, u32 a)
{
    u32 v = hf_u8(m, a);

    return v < 128 ? (s32)v : (s32)v - 256;
}

/* A bitmap's header at a: its size (w x h at most wmax x hmax), format 2 */
static inline int hf_bitmap_head(const hf_win *m, u32 a, u32 *w, u32 *h, u32 wmax, u32 hmax)
{
    if (!hf_in(m, a, 4) || hf_u8(m, a + 3) != 2)
        return -1;
    *h = (hf_u8(m, a) | (hf_u8(m, a + 1) & 15) << 8) + 1;
    *w = (hf_u8(m, a + 1) >> 4 | hf_u8(m, a + 2) << 4) + 1;
    return *w <= wmax && *h <= hmax ? 0 : -1;
}

/* The runs of the bitmap at a (w x h, its header checked) into out, row by row: every byte in the window, every value 0..6,
 * no run past its row */
static inline int hf_decode(const hf_win *m, u32 a, u32 w, u32 h, u8 *out)
{
    u32 n = 0, i = a + 4, t, run, v, k;

    if (w * h > HF_BMP_MAX)
        return -1;
    while (n < w * h) {
        if (!hf_in(m, i, 1))
            return -1;
        t = hf_u8(m, i++);
        run = (t & 15) + 1;
        v = t >> 4;
        if (v > 6 || n % w + run > w)
            return -1;
        for (k = 0; k < run; k++)
            out[n++] = (u8)v;
    }
    return 0;
}

/* The font's header and page table: HF_OK, HF_E_HEADER, HF_E_PAGES */
static inline int hf_font_check(const hf_win *f, u32 *line)
{
    u32 k, pg;

    if (f->size < HF_HEAD + 4 * HF_PAGES || !hf_in(f, f->at, HF_HEAD + 4 * HF_PAGES))
        return HF_E_HEADER;
    *line = hf_u8(f, f->at + 8);
    if (*line < HF_LINE_MIN || *line > HF_LINE_MAX)
        return HF_E_HEADER;
    for (k = 0; k < HF_PAGES; k++) {
        pg = hf_u32(f, f->at + HF_HEAD + 4 * k);
        if ((!pg && !k) || (pg && (pg & 3 || !hf_in(f, pg, 4 * 256) || pg < f->at + HF_HEAD + 4 * HF_PAGES)))
            return HF_E_PAGES;
    }
    return HF_OK;
}

/* The glyph of code: its record and bitmap header checked (the bitmap as large as the box). HF_OK, HF_E_GLYPH, HF_E_BITMAP */
static inline int hf_glyph_get(const hf_win *f, u32 code, hf_glyph *g)
{
    u32 pg = hf_u32(f, f->at + HF_HEAD + 4 * (code >> 8 & 255)), r, box_h;

    if (!pg || code > 0xffff)
        return HF_E_GLYPH;
    r = hf_u32(f, pg + 4 * (code & 255));
    if (!r || !hf_in(f, r, 13))
        return HF_E_GLYPH;
    g->box_w = hf_u8(f, r);
    box_h = hf_u8(f, r + 1);
    g->top = hf_s8(f, r + 2);
    g->bmp = hf_u32(f, r + 4);
    g->lsb = hf_s8(f, r + 8);
    g->width = hf_u8(f, r + 9);
    g->rsb = hf_s8(f, r + 10);
    g->pad_l = hf_u8(f, r + 11);
    g->pad_r = hf_u8(f, r + 12);
    if (hf_bitmap_head(f, g->bmp, &g->w, &g->h, HF_GLYPH_MAX, HF_GLYPH_MAX) || g->w != g->box_w || g->h != box_h)
        return HF_E_BITMAP;
    return HF_OK;
}

/* The INFO icon: the table of record 0's word +0, the icon's size and bitmap header. HF_OK, HF_E_ICON */
static inline int hf_icon_get(const hf_win *rec, u32 code, u32 *bmp, u32 *w, u32 *h)
{
    u32 tab, e, bw, bh;

    if (!hf_in(rec, rec->at, 4))
        return HF_E_ICON;
    tab = hf_u32(rec, rec->at);
    if (tab & 3 || !hf_in(rec, tab, 4 * HF_ICON_COUNT) || code < HF_ICON_FIRST || code >= HF_ICON_FIRST + HF_ICON_COUNT)
        return HF_E_ICON;
    e = hf_u32(rec, tab + 4 * (code - HF_ICON_FIRST));
    if (!hf_in(rec, e, 8))
        return HF_E_ICON;
    *w = hf_u8(rec, e) | hf_u8(rec, e + 1) << 8;
    *h = hf_u8(rec, e + 2) | hf_u8(rec, e + 3) << 8;
    *bmp = hf_u32(rec, e + 4);
    if (hf_bitmap_head(rec, *bmp, &bw, &bh, HF_ICON_W_MAX, HF_H) || bw != *w || bh != *h)
        return HF_E_ICON;
    return HF_OK;
}

/* The heart of a module's hint picture (w x h, 4-bit, two to a byte, the high first): its first run of columns, an empty
 * column after it, HF_HEART_MIN..HF_HEART_MAX wide, with an outline - into heart (HF_HEART_MAX columns a row). HF_OK or
 * HF_E_HEART */
static inline int hf_heart(const u8 *px, u32 w, u32 h, u8 *heart, u32 *hw)
{
    u32 x, y, c0 = w, c1 = w, outline = 0, v, any;

    if (h != HF_H || !w)
        return HF_E_HEART;
    for (x = 0; x < w && c1 == w; x++) {
        for (y = 0, any = 0; y < h; y++)
            any |= x & 1 ? px[y * ((w + 1) / 2) + x / 2] & 15 : px[y * ((w + 1) / 2) + x / 2] >> 4;
        if (any && c0 == w)
            c0 = x;
        else if (!any && c0 < w)
            c1 = x;
    }
    if (c0 == w || c1 == w || c1 - c0 < HF_HEART_MIN || c1 - c0 > HF_HEART_MAX)
        return HF_E_HEART;
    for (y = 0; y < h; y++)
        for (x = 0; x < HF_HEART_MAX; x++) {
            v = c0 + x < c1 ? ((c0 + x) & 1 ? px[y * ((w + 1) / 2) + (c0 + x) / 2] & 15 : px[y * ((w + 1) / 2) + (c0 + x) / 2] >> 4)
                            : 0;
            if (v > 6)
                return HF_E_HEART;
            outline |= v == 2;
            heart[y * HF_HEART_MAX + x] = (u8)v;
        }
    *hw = c1 - c0;
    return outline ? HF_OK : HF_E_HEART;
}

/* v at (x, y) of a canvas row, unless what is there stays on top */
static inline void hf_put(u8 *row, u32 x, u32 v)
{
    if (v && hf_pri[v] < hf_pri[row[x]])
        row[x] = (u8)v;
}

/* The last column of the canvas with an outline (-1 none) */
static inline s32 hf_right(const hf_scratch *s)
{
    s32 x, y;

    for (x = HF_WORK - 1; x >= 0; x--)
        for (y = 0; y < HF_H; y++)
            if (s->canvas[y][x] == 2)
                return x;
    return -1;
}

/* The pen's step from glyph a to b (b 0: the word's end): the font's own spacing, the bearings unless the paddings keep
 * the glyphs further apart */
static inline s32 hf_advance(const hf_glyph *a, const hf_glyph *b)
{
    s32 d;

    if (!b)
        return (s32)a->box_w;
    d = a->rsb + b->lsb;
    if (d > (s32)(a->pad_r + b->pad_l))
        return (s32)(a->width + a->pad_l) + d - (s32)b->pad_l;
    return (s32)(a->width + a->pad_l + a->pad_r);
}

/* The word t into s->word, its capitals' top on HF_CAP_TOP; *lo - its first column with an outline */
static inline int hf_word(hf_scratch *s, const hf_win *f, const char *t, s32 *lo)
{
    hf_glyph r;
    u32 n, i, xx, yy, v;
    s32 shift, x, y, r0 = -1;
    int rc;

    if ((rc = hf_glyph_get(f, 'R', &r)) != HF_OK)
        return rc;
    if (hf_decode(f, r.bmp, r.w, r.h, s->bmp))
        return HF_E_BITMAP;
    for (yy = 0; yy < r.h && r0 < 0; yy++)
        for (xx = 0; xx < r.w; xx++)
            if (s->bmp[yy * r.w + xx] == 1)
                r0 = (s32)yy;
    if (r0 < 0)
        return HF_E_GLYPH;
    shift = HF_CAP_TOP - (r.top + r0);
    for (n = 0; t[n] && n < HF_WORD_MAX; n++)
        if ((rc = hf_glyph_get(f, (u8)t[n], &s->g[n])) != HF_OK)
            return rc;
    if (!n || t[n])
        return HF_E_GLYPH;
    for (i = 0, x = 0; i < n; i++) {
        s->xs[i] = x;
        x += hf_advance(&s->g[i], i + 1 < n ? &s->g[i + 1] : 0);
        if (x < 0)
            return HF_E_GLYPH;
    }
    for (y = 0; y < HF_H; y++)
        for (x = 0; x < HF_WORD_W; x++)
            s->word[y][x] = 0;
    for (i = 0; i < n; i++) {
        if (hf_decode(f, s->g[i].bmp, s->g[i].w, s->g[i].h, s->bmp))
            return HF_E_BITMAP;
        for (yy = 0; yy < s->g[i].h; yy++) {
            y = shift + s->g[i].top + (s32)yy;
            for (xx = 0; xx < s->g[i].w; xx++) {
                v = hf_mean[s->bmp[yy * s->g[i].w + xx]];
                if (!v)
                    continue;
                if (y < 0 || y >= HF_H)
                    return HF_E_ROWS;
                x = s->xs[i] + (s32)xx;
                if (x >= HF_WORD_W)
                    return HF_E_WIDE;
                hf_put(s->word[y], (u32)x, v);
            }
        }
    }
    for (x = 0, *lo = -1; x < HF_WORD_W && *lo < 0; x++)
        for (y = 0; y < HF_H; y++)
            if (s->word[y][x] == 2)
                *lo = x;
    return *lo < 0 ? HF_E_GLYPH : HF_OK;
}

/* One hint: the heart (hw columns of heart; hw 0 - none), the word, the INFO icon (key), centred, into out (HF_PACKED
 * bytes, 4-bit); *span - the columns it takes. HF_OK or what failed */
static inline int hf_build(hf_scratch *s, const hf_win *font, const hf_win *rec, const char *word, u32 key,
                           const u8 *heart, u32 hw, u8 *out, u32 *span)
{
    u32 iw, ih, bmp, xx, yy, v;
    s32 x, y, lo, lo_i = -1, hi, sh, x0, y0;
    int rc;

    for (y = 0; y < HF_H; y++)
        for (x = 0; x < HF_WORK; x++)
            s->canvas[y][x] = 0;
    x = 2;
    if (hw) {
        if (hw > HF_HEART_MAX)
            return HF_E_HEART;
        for (y = 0; y < HF_H; y++)
            for (xx = 0; xx < hw; xx++)
                s->canvas[y][x + (s32)xx] = heart[y * HF_HEART_MAX + xx];
        if ((x = hf_right(s)) < 0)
            return HF_E_HEART;
        x += 1 + HF_GAP;
    }
    if ((rc = hf_word(s, font, word, &lo)) != HF_OK)
        return rc;
    for (y = 0; y < HF_H; y++)
        for (xx = 0; xx < HF_WORD_W; xx++)
            if ((v = s->word[y][xx]) != 0) {
                if (x + (s32)xx - lo < 0 || x + (s32)xx - lo >= HF_WORK)
                    return HF_E_WIDE;
                hf_put(s->canvas[y], (u32)(x + (s32)xx - lo), v);
            }
    if (key) {
        if ((rc = hf_icon_get(rec, HF_ICON_INFO, &bmp, &iw, &ih)) != HF_OK)
            return rc;
        if (hf_decode(rec, bmp, iw, ih, s->bmp))
            return HF_E_ICON;
        for (xx = 0; xx < iw && lo_i < 0; xx++)
            for (yy = 0; yy < ih; yy++)
                if (s->bmp[yy * iw + xx] == 4)
                    lo_i = (s32)xx;
        if (lo_i < 0)
            return HF_E_ICON;
        x0 = hf_right(s) + 1 + HF_GAP - lo_i;
        y0 = (HF_H - (s32)ih) / 2;
        for (yy = 0; yy < ih; yy++)
            for (xx = 0; xx < iw; xx++)
                if ((v = hf_mean[s->bmp[yy * iw + xx]]) != 0) {
                    if (x0 + (s32)xx < 0 || x0 + (s32)xx >= HF_WORK)
                        return HF_E_WIDE;
                    hf_put(s->canvas[y0 + (s32)yy], (u32)(x0 + (s32)xx), v);
                }
    }
    for (lo = -1, hi = -1, x = 0; x < HF_WORK; x++)
        for (y = 0; y < HF_H; y++)
            if (s->canvas[y][x]) {
                if (lo < 0)
                    lo = x;
                hi = x;
                break;
            }
    if (lo < 0)
        return HF_E_GLYPH;
    *span = (u32)(hi - lo + 1);
    if (*span > HF_W)
        return HF_E_WIDE;
    sh = (HF_W - (s32)*span) / 2 - lo;
    for (y = 0; y < HF_H; y++)
        for (x = 0; x < HF_W; x += 2) {
            u32 a = x - sh >= 0 && x - sh < HF_WORK ? s->canvas[y][x - sh] : 0;
            u32 b = x + 1 - sh >= 0 && x + 1 - sh < HF_WORK ? s->canvas[y][x + 1 - sh] : 0;

            out[y * (HF_W / 2) + x / 2] = (u8)(a << 4 | b);
        }
    return HF_OK;
}

/* All four hints (hint.h HINT_ADD.. order), hearts[k] with hw[k] columns, into out (HF_HINTS x HF_PACKED). The font's
 * header first. HF_OK, or the first failure with its hint in *which (HF_HINTS: the font itself): then none of the four is
 * to be used - one look for all of them, the module's pictures */
static inline int hf_build_set(hf_scratch *s, const hf_win *font, const hf_win *rec, const u8 *const hearts[HF_HINTS],
                               const u32 hw[HF_HINTS], u8 *out, u32 span[HF_HINTS], u32 *line, u32 *which)
{
    u32 k;
    int rc;

    *which = HF_HINTS;
    *line = 0;
    if ((rc = hf_font_check(font, line)) != HF_OK)
        return rc;
    for (k = 0; k < HF_HINTS; k++) {
        *which = k;
        if (!hearts[k] || !hw[k])
            return HF_E_HEART;
        rc = hf_build(s, font, rec, hf_words[k], hf_keys[k], hearts[k], hw[k], out + k * HF_PACKED, &span[k]);
        if (rc != HF_OK)
            return rc;
    }
    return HF_OK;
}

#endif
