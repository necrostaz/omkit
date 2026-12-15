/* The counters "n / N" of the editor screen (editor.c): under the look's cassette, on the favourites row ("heart n / N"),
 * under the grain and lens items. One small font of their own, so that they read apart from the summary line under them
 * (font5 at two pixels a font pixel, 14 px): digits 10 px high and 6 px wide, upright strokes 2 px and cross strokes
 * 1 px, on whole pixels only (one pixel a font pixel). Only the signs a counter needs: 0..9, "/" and "-" (no slot);
 * 2 px between two signs, a space 5 px. The heart of the favourites row is 11 x 10 (the digits' height), 3 px before the
 * text: filled while a slot is shown, an outline at "-". Also run by the host tests (tests/host/test_capfont.c); the rule
 * of their look: docs/modules/filmlook/README.md, "The editor screen" */
#ifndef CAPFONT_H
#define CAPFONT_H

#include "omk_types.h"

#define CAP_H 10                            /* rows of a sign (the digits' height) */
#define CAP_W 6                             /* columns of a sign */
#define CAP_GAP 2                           /* columns between two signs */
#define CAP_SPACE 5                         /* the width of a space */
#define CAP_HEART_W 11                      /* the heart: 11 x CAP_H */
#define CAP_HEART_GAP 3                     /* columns from the heart to the text */
/* The favourites row: the summary line's top (font5 at 2 px a font pixel, 14 px of capitals) CAP_SUM_PITCH rows under the
 * counter's top: a cassette ends 7 rows above the counter (rows 112 and 120 of the 256 x 256 surface), the counter's 10
 * rows and the same 7 rows to the summary (rows 137..150) */
#define CAP_SUM_PITCH 17
#define CAP_TOP 120                         /* the counter's top row of the 256 x 256 surface (editor.c LOOK_LINE_ART) */
#define CAP_ART_END 112                     /* the last row a cassette's drawing (lifted, editor.c ART_LIFT) reaches */
#define CAP_SUM_H 14                        /* the summary's capitals: font5's 7 rows at 2 px */

/* A sign by columns, bit r - row r from the top */
static const u16 cap_glyphs[12][CAP_W] = {
    {0x1fe, 0x3ff, 0x201, 0x201, 0x3ff, 0x1fe},   /* 0 */
    {0x204, 0x206, 0x3ff, 0x3ff, 0x200, 0x200},   /* 1 */
    {0x382, 0x3c3, 0x261, 0x231, 0x21f, 0x20e},   /* 2 */
    {0x102, 0x303, 0x211, 0x211, 0x3ff, 0x1ee},   /* 3 */
    {0x038, 0x03c, 0x026, 0x3ff, 0x3ff, 0x020},   /* 4 */
    {0x10f, 0x30f, 0x209, 0x209, 0x3f9, 0x1f1},   /* 5 */
    {0x1fc, 0x3fe, 0x20b, 0x209, 0x3f9, 0x1f0},   /* 6 */
    {0x001, 0x001, 0x3e1, 0x3f9, 0x01f, 0x007},   /* 7 */
    {0x1ee, 0x3ff, 0x211, 0x211, 0x3ff, 0x1ee},   /* 8 */
    {0x01e, 0x23f, 0x221, 0x321, 0x1ff, 0x0fe},   /* 9 */
    {0x300, 0x3c0, 0x0f0, 0x03c, 0x00f, 0x003},   /* / */
    {0x000, 0x030, 0x030, 0x030, 0x030, 0x000},   /* - */
};
static const u16 cap_heart[2][CAP_HEART_W] = {
    {0x01c, 0x022, 0x041, 0x081, 0x102, 0x204, 0x102, 0x081, 0x041, 0x022, 0x01c},   /* the outline ("-") */
    {0x01c, 0x03e, 0x07f, 0x0ff, 0x1fe, 0x3fc, 0x1fe, 0x0ff, 0x07f, 0x03e, 0x01c},   /* filled (a slot) */
};

/* The sign of character c in cap_glyphs, -1 none (a space or anything else: nothing drawn) */
static inline int cap_sign(u32 c)
{
    return c >= '0' && c <= '9' ? (int)(c - '0') : c == '/' ? 10 : c == '-' ? 11 : -1;
}

/* The left column of character i of t (n characters) from the text's left edge, and the text's width in *w */
static inline u32 cap_x(const u8 *t, u32 n, u32 i, u32 *w)
{
    u32 k, x = 0, at = 0;

    for (k = 0; k < n; k++) {
        if (k == i)
            at = x;
        x += t[k] == ' ' ? CAP_SPACE : CAP_W;
        if (k + 1 < n && t[k] != ' ' && t[k + 1] != ' ')
            x += CAP_GAP;
    }
    if (w)
        *w = x;
    return at;
}

/* The counter's width in pixels: the text, with the heart and its gap before it when heart is set */
static inline u32 cap_width(const u8 *t, u32 n, u32 heart)
{
    u32 w;

    cap_x(t, n, 0, &w);
    return w + (heart ? CAP_HEART_W + CAP_HEART_GAP : 0);
}

/* "a / b" into out (at least 2 x 10 + 3 bytes); a 0 is "-" (no slot). The length */
static inline u32 cap_text(u8 *out, u32 a, u32 b)
{
    u32 k = 0, d, v, i;

    for (i = 0; i < 2; i++) {
        v = i ? b : a;
        if (i) {
            out[k++] = ' ';
            out[k++] = '/';
            out[k++] = ' ';
        }
        if (!i && !v) {
            out[k++] = '-';
            continue;
        }
        for (d = 1; v / d >= 10; d *= 10)
            ;
        for (; d; d /= 10)
            out[k++] = (u8)('0' + v / d % 10);
    }
    return k;
}

#endif
