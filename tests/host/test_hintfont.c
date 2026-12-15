/* Host test of the hints built from the camera's font (src/platform/om5m2/fw1100/hintfont.h) and of the hints' frame
 * (hint.h), on a font and an icon record made here (no firmware data): the four pictures laid out as the rule says (the
 * heart, 1 column, the word with its capitals on row 8, 1 column, the INFO icon in the middle of the rows; centred), the
 * camera's values mapped to the meaning values; every check that sends the hints back to the module's pictures (the
 * header, the page table, a glyph's record, a bitmap's header and runs, rows outside the picture, too wide, the icon, the
 * heart) - and with one hint failing none of the four is built (one look for all). Prints "ok" or the failed checks */
#include <stdio.h>
#include <string.h>

#include "hint.h"
#include "hintfont.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

#define FONT_AT 0x40001000u                 /* device addresses of the made records (any) */
#define REC_AT 0x50002000u
#define PAGE0 0x500                         /* offsets in the font record */
#define GLYPHS 0x900
#define BITMAPS 0x1000
#define FONT_SIZE 0x4000
#define REC_SIZE 0x2000
#define CAP 28                              /* the glyphs' height */
#define TOP 10                              /* their top row from the line's top */

static u8 font[FONT_SIZE], rec[REC_SIZE];
static u32 bmp_end, rec_end;

static void put32(u8 *b, u32 o, u32 v)
{
    b[o] = (u8)v;
    b[o + 1] = (u8)(v >> 8);
    b[o + 2] = (u8)(v >> 16);
    b[o + 3] = (u8)(v >> 24);
}

/* A bitmap w x h at offset o of b: a rectangle with the fill (1) inside, the edge (4) round it and an outer step (5) -
 * the camera's values; the runs at most 16, never past a row. Its length */
static u32 bitmap(u8 *b, u32 o, u32 w, u32 h)
{
    u32 x, y, n = 4, v, run;

    b[o] = (u8)((h - 1) & 255);
    b[o + 1] = (u8)(((h - 1) >> 8 & 15) | ((w - 1) & 15) << 4);
    b[o + 2] = (u8)((w - 1) >> 4);
    b[o + 3] = 2;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x += run) {
            v = x == 0 || y == 0 || x == w - 1 || y == h - 1 ? 5 : x == 1 || y == 1 || x == w - 2 || y == h - 2 ? 4 : 1;
            for (run = 1; x + run < w && run < 16; run++) {
                u32 x2 = x + run, v2 = x2 == 0 || y == 0 || x2 == w - 1 || y == h - 1 ? 5 :
                                       x2 == 1 || y == 1 || x2 == w - 2 || y == h - 2 ? 4 : 1;
                if (v2 != v)
                    break;
            }
            b[o + n++] = (u8)(v << 4 | (run - 1));
        }
    return n;
}

/* The glyph of c: w wide, CAP high, top TOP; bearings 1, paddings 1 (the pen steps w) */
static void glyph(u32 c, u32 w)
{
    u32 r = GLYPHS + 16 * (c - 'A');

    put32(font, PAGE0 + 4 * c, FONT_AT + r);
    font[r] = (u8)w;
    font[r + 1] = CAP;
    font[r + 2] = TOP;
    put32(font, r + 4, FONT_AT + bmp_end);
    font[r + 8] = 1;
    font[r + 9] = (u8)(w - 2);
    font[r + 10] = 1;
    font[r + 11] = 1;
    font[r + 12] = 1;
    bmp_end += bitmap(font, bmp_end, w, CAP);
}

#define ICON_W 40
#define ICON_H 24

static void make(void)
{
    static const char ch[] = "RAdelDFu";
    static const u8 wid[] = {14, 16, 12, 12, 6, 14, 12, 12};
    u32 i, e;

    memset(font, 0, sizeof font);
    memset(rec, 0, sizeof rec);
    font[8] = 48;                           /* the line's height */
    put32(font, 16, FONT_AT + PAGE0);       /* page 0 */
    bmp_end = BITMAPS;
    for (i = 0; ch[i]; i++)
        glyph((u8)ch[i], wid[i]);
    put32(rec, 0, REC_AT + 8);              /* the icon table, then the icon and its bitmap */
    e = 8 + 4 * HF_ICON_COUNT;
    put32(rec, 8 + 4 * (HF_ICON_INFO - HF_ICON_FIRST), REC_AT + e);
    rec[e] = ICON_W;
    rec[e + 2] = ICON_H;
    put32(rec, e + 4, REC_AT + e + 16);
    rec_end = e + 16 + bitmap(rec, e + 16, ICON_W, ICON_H);
}

/* A module's hint picture, 4-bit: a heart hw columns from column 3 (an outline ring, the fill inside), an empty column,
 * a "word" after it */
static void module_pic(u8 *px, u32 hw, int gap)
{
    u32 x, y, v;

    memset(px, 0, HF_PACKED);
    for (y = 8; y < 33; y++)
        for (x = 3; x < 3 + hw + 30; x++) {
            if (x >= 3 + hw && x < 3 + hw + 1 && gap)
                continue;
            v = x < 3 + hw ? (x == 3 || x == 2 + hw || y == 8 || y == 32 ? 2 : 1) : 2;
            px[y * (HF_W / 2) + x / 2] |= (u8)(x & 1 ? v : v << 4);
        }
}

static u32 at(const u8 *out, u32 x, u32 y)
{
    u8 b = out[y * (HF_W / 2) + x / 2];

    return x & 1 ? b & 15u : b >> 4;
}

static hf_scratch s;
static u8 out[HF_HINTS * HF_PACKED], pics[HF_HINTS][HF_PACKED], hearts[HF_HINTS][HF_HEART_MAX * HF_H];
static const u8 *hp[HF_HINTS];
static u32 hw[HF_HINTS], span[HF_HINTS], line, which;
static hf_win fw = {font, FONT_AT, FONT_SIZE}, rw = {rec, REC_AT, REC_SIZE};

static int build(void)
{
    return hf_build_set(&s, &fw, &rw, hp, hw, out, span, &line, &which);
}

/* The width of word t laid out as the builder does: the glyphs' steps (their widths here) */
static u32 word_w(const char *t)
{
    static const char ch[] = "RAdelDFu";
    static const u8 wid[] = {14, 16, 12, 12, 6, 14, 12, 12};
    u32 w = 0, i;

    for (; *t; t++)
        for (i = 0; ch[i]; i++)
            if (ch[i] == *t)
                w += wid[i];
    return w;
}

int main(void)
{
    u32 k, x, y, first, want, word0, icon0, n;

    /* the frame of a hint: on with every hint shown on our items, none without one */
    CHECK(hint_frame(HINT_NONE, 0) == HINT_FRAME_NONE && hint_frame(HINT_NONE, 10167) == HINT_FRAME_NONE);
    for (k = HINT_RESET; k <= HINT_ADDED; k++)
        CHECK(hint_frame(k, 4247) == HINT_FRAME_ON && hint_frame(k, 0) == HINT_FRAME_NONE);
    CHECK(hint_frame(HINT_ADDED + 1, 4247) == HINT_FRAME_NONE && HINT_FRAME_ON == 3);

    /* the heart cut from a module's picture */
    module_pic(pics[0], 20, 1);
    CHECK(hf_heart(pics[0], HF_W, HF_H, hearts[0], &hw[0]) == HF_OK && hw[0] == 20);
    CHECK(hearts[0][8 * HF_HEART_MAX] == 2 && hearts[0][20 * HF_HEART_MAX + 5] == 1 && hearts[0][20 * HF_HEART_MAX + 20] == 0);
    module_pic(pics[1], 20, 0);             /* no empty column after it */
    CHECK(hf_heart(pics[1], HF_W, HF_H, hearts[1], &hw[1]) == HF_E_HEART);
    module_pic(pics[1], 8, 1);              /* too narrow */
    CHECK(hf_heart(pics[1], HF_W, HF_H, hearts[1], &hw[1]) == HF_E_HEART);
    CHECK(hf_heart(pics[0], HF_W, 39, hearts[1], &hw[1]) == HF_E_HEART);
    for (k = 0; k < HF_HINTS; k++) {
        module_pic(pics[k], 20, 1);
        CHECK(hf_heart(pics[k], HF_W, HF_H, hearts[k], &hw[k]) == HF_OK);
        hp[k] = hearts[k];
    }

    /* all four, laid out by the rule */
    make();
    CHECK(build() == HF_OK && line == 48 && which == HF_HINTS - 1);
    for (k = 0; k < HF_HINTS; k++) {
        /* the heart at 2..21 (its outline to 21), 1 column, the word's outline at 23 (its own column 1, the step 5 at 0),
           its last outline column, 1 column, the icon's outline (column 0 of it) */
        word0 = 23;
        icon0 = word0 + word_w(hf_words[k]) - 3 + 2;
        want = hf_keys[k] ? icon0 + ICON_W - 3 : word0 + word_w(hf_words[k]) - 3;
        CHECK(span[k] == want);
        first = (HF_W - want) / 2;          /* centred: the heart's first column */
        for (y = 0, n = 0; y < HF_H; y++)
            for (x = 0; x < first; x++)
                n += at(out + k * HF_PACKED, x, y) != 0;
        CHECK(n == 0 && at(out + k * HF_PACKED, first, 8) == 2 && at(out + k * HF_PACKED, first + 5, 20) == 1);
        /* the word: the capitals' first row of fill on row 8 (the glyphs' top 10 moved by -4), the edge 2 over it, the
           step 5 at the top; the camera's 4 -> outline 2, 1 -> sign 1, 5 -> 5 */
        x = first + word0 - 2 + 4;
        CHECK(at(out + k * HF_PACKED, x, 6) == 5 && at(out + k * HF_PACKED, x, 7) == 2 && at(out + k * HF_PACKED, x, 8) == 1);
        CHECK(at(out + k * HF_PACKED, x, 6 + CAP - 1) == 5 && at(out + k * HF_PACKED, x, 6 + CAP) == 0);
        if (hf_keys[k]) {                   /* the icon in the middle of the rows: (40 - 24) / 2 = 8 */
            x = first + icon0 - 2 + 5;
            CHECK(at(out + k * HF_PACKED, x, 8) == 5 && at(out + k * HF_PACKED, x, 9) == 2 &&
                  at(out + k * HF_PACKED, x, 10) == 1 && at(out + k * HF_PACKED, x, 8 + ICON_H) == 0);
        }
    }
    CHECK(span[0] == 99 && span[3] == 84);  /* "Add" + icon; "Added" */

    /* where two parts meet the sign stays over the step and the outline: the word's step 5 never covers the heart's
       outline (one column between the outlines) */
    CHECK(at(out, (HF_W - span[0]) / 2 + 19, 20) == 2);

    /* every check that keeps the module's pictures, and none of the four built then */
    make();
    font[8] = 30;                           /* the line's height */
    CHECK(build() == HF_E_HEADER && which == HF_HINTS);
    make();
    put32(font, 16 + 4 * 7, FONT_AT + FONT_SIZE);   /* a page outside the record */
    CHECK(build() == HF_E_PAGES);
    make();
    put32(font, 16, 0);                     /* no page 0 */
    CHECK(build() == HF_E_PAGES);
    make();
    put32(font, PAGE0 + 4 * 'u', 0);        /* no "u": Full fails, after Add and Del were built */
    CHECK(build() == HF_E_GLYPH && which == 2);
    make();
    put32(font, PAGE0 + 4 * 'e', FONT_AT + FONT_SIZE - 8);   /* a record past the window's end: Del's "e" */
    CHECK(build() == HF_E_GLYPH && which == 1);
    make();
    font[GLYPHS + 16 * ('A' - 'A')] = 15;   /* the box not as wide as the bitmap */
    CHECK(build() == HF_E_BITMAP);
    make();
    put32(font, GLYPHS + 16 * ('d' - 'A') + 4, FONT_AT + FONT_SIZE - 2);   /* a bitmap header past the end */
    CHECK(build() == HF_E_BITMAP);
    make();
    font[BITMAPS + 3] = 3;                  /* "R"'s bitmap not in format 2 */
    CHECK(build() == HF_E_BITMAP);
    make();
    font[BITMAPS + 4] = 0x5f;               /* a run of 16 past "R"'s first row of 14 */
    CHECK(build() == HF_E_BITMAP);
    make();
    font[BITMAPS + 4] = 0x70;               /* a value the camera has not */
    CHECK(build() == HF_E_BITMAP);
    make();
    font[GLYPHS + 16 * ('A' - 'A') + 2] = 20;   /* "A" from row 16: its last row below the picture */
    CHECK(build() == HF_E_ROWS && which == 0);
    make();
    put32(rec, 0, REC_AT + REC_SIZE);       /* the icon table outside record 0 */
    CHECK(build() == HF_E_ICON && which == 0);
    make();
    rec[8 + 4 * HF_ICON_COUNT] = ICON_W - 1;   /* the icon's size not its bitmap's */
    CHECK(build() == HF_E_ICON);
    make();
    for (k = 0; k < 8; k++)                 /* wide glyphs: "Added" past 140 columns */
        glyph((u8)"RAdelDFu"[k], 40);
    CHECK(build() == HF_E_WIDE);
    make();
    hw[3] = 0;                              /* the module's heart of Added missing */
    CHECK(build() == HF_E_HEART && which == 3);
    hw[3] = 20;
    fw.size = HF_HEAD + 4 * HF_PAGES - 1;   /* a window too small for the header */
    CHECK(build() == HF_E_HEADER);
    fw.size = FONT_SIZE;
    CHECK(build() == HF_OK);
    CHECK(!strcmp(hf_error[HF_E_WIDE], "wider than 140 columns") && !strcmp(hf_error[HF_OK], "ok"));

    if (failed)
        return 1;
    puts("ok");
    return 0;
}
