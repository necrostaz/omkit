/* The lens's tables' block, as plain C: what the image engine's programs read from memory besides the picture, the layer
 * and the work area - one block of vectors (64 bytes: 32 values of 16 bits) made by the optics worker for the lens's
 * variant from the containers' recipes (omk_lensc.h), the variant's record and the look's tone, and with it the preset
 * words (LC_FIX_PRESET) of the kernel's jobs. The host test runs the very code; the computer's tools make the same tables
 * for the programs' checks, byte for byte. The includer defines u8, u16, u32, s16, s32 and includes omk_lensc.h.
 *
 * Integers only, the exact values of the tools' formulas:
 * - the lateral colour of channel c: k = K / 2^24 (the record's i32), a point x of an axis of n points takes the source
 *   src = (n - 1)/2 + (x - (n - 1)/2) / (1 + k): its row or column i0 = floor(src) and the share w = src - i0 in Q16
 *   rounded to even; src = ((n - 1)K + x 2^25) / 2D, D = 2^24 + K, a run of points by adding 2^25 (lt_ca_*); a source
 *   before the first point or at the last one clips to it with the share 0;
 * - the kept share: 1 - (F0 + F1 h^2) at the 17 nodes h^2 = i/16, F the record's Q15: (524288 - 16 F0 - F1 i) / 8 in
 *   Q16, rounded to even;
 * - the tone: the code -> linear light curve's 33 nodes (Q12, every 8 codes) and the inverse's codes (x 16) at its 33
 *   nodes x_i = rint(4095 (i/32)^2); the inverse's slopes rounded to even with the largest shift that keeps them in 16
 *   bits, at most 15 (the programs' rounding takes no more);
 * - the look's tone (lt_look): the curve of the look's tables in force (omk_ispb.h: the gamma R, G, B, their Y, the tone
 *   on Y - the curve omk_ispb_white reads the look's white from), its rising hull over the 4096 values of linear light,
 *   and the nodes above taken from it; without the curve, or with one that is not a tone, the sRGB curve;
 * - the grain's weight (LC_TAB_GMASK): core's mask curve w(Y) 0..1023 at the 33 nodes Y = 8i (255 the last,
 *   omk_gmask.h's gm_nodes), as the tone's lin: the program multiplies them by the tile's gain itself. */
#ifndef OMK_LENSTAB_H
#define OMK_LENSTAB_H

#include "omk_ispb.h"

enum { LT_OK, LT_E_REC, LT_E_TONE, LT_E_FIT, LT_E_STEP, LT_E_SLOPE, LT_E_SIZE, LT_E_NONE, LT_E_DIP, LT_E_WHITE };

#define LT_NODES 17                         /* the record's tables by h^2 */
#define LT_TONE 33                          /* the tone's nodes (and the grain weight's) */
#define LT_GMASK_MAX 1023                   /* the grain's weight: a node above it is taken as it */
#define LT_RIBBON 192                       /* a ribbon of the lateral colour along the rows: 6 vectors of the picture */
#define LT_K_MAX 0x800000                   /* |K| below 2^23: |k| < 0.5 */
#define LT_SHIFT_MAX 15                     /* the inverse's slope shift: the programs round by at most 15 bits */
#define LT_LOOK_WHITE 160                   /* the least white of a look's tone, a code (the optics layer's least white) */
#define LT_LOOK_DIP 256                     /* the most a look's curve may fall below what it reached, a code x 16: the
                                               reference presets' gamma curves fall by 1..9 of 4095 here and there (up to
                                               8/16 of a code) and one of them by 188/16 near its black; a solarising curve
                                               falls by the whole scale - not a tone */

typedef struct {
    u16 lin[LT_TONE];                       /* linear light (Q12) of the codes 0, 8, .. 256 */
    u16 enc[LT_TONE];                       /* the code x 16 of the linear light x_i (lt_x) */
} lt_tone;

/* The sRGB curve: the tone the programs were checked with on the computer, and the lens's tone while the look's tables
 * give none (lt_look) */
static const lt_tone lt_srgb = {
    {0, 10, 21, 37, 59, 87, 121, 162, 210, 265, 329, 400, 479, 567, 664, 769, 884, 1008, 1142, 1286, 1440, 1603, 1778,
     1963, 2159, 2365, 2583, 2812, 3052, 3304, 3568, 3844, 4132},
    {0, 51, 203, 374, 537, 692, 843, 989, 1132, 1271, 1409, 1544, 1677, 1808, 1937, 2065, 2192, 2317, 2441, 2564, 2685,
     2806, 2926, 3044, 3162, 3279, 3396, 3512, 3627, 3741, 3855, 3968, 4080}};

/* The record's parts (an OLNS record: tables.py's layout; omk_lens.h) */
typedef struct {
    s32 k[3];                               /* the lateral colour, Q24 */
    u32 levels, bases;
    u32 F, loss, mix;                       /* byte offsets: F[3][J] i16, loss[17] u16, mix[3][17] u16 */
} lt_rec;

static inline u32 lt_rd16(const volatile u8 *p)
{
    return p[0] | (u32)p[1] << 8;
}

static inline s32 lt_rds16(const volatile u8 *p)
{
    return (s32)(lt_rd16(p) ^ 0x8000u) - 0x8000;
}

/* The record's fields: LT_OK, LT_E_REC (shorter than its parts, J not 2, k out of range) */
static inline int lt_rec_read(const volatile u8 *rec, u32 bytes, lt_rec *r)
{
    u32 i;

    if (!rec || bytes < 24)
        return LT_E_REC;
    r->levels = rec[7];
    r->bases = rec[8];
    r->F = 24 + 2 * 3 * r->bases * (r->levels + 1);
    r->loss = r->F + 2 * 3 * r->bases;
    r->mix = r->loss + 2 * LT_NODES;
    if (r->bases != 2 || r->mix + 2 * 3 * LT_NODES + 2 * 15 > bytes)
        return LT_E_REC;
    for (i = 0; i < 3; i++) {
        r->k[i] = (s32)(lt_rd16(rec + 12 + 4 * i) | lt_rd16(rec + 14 + 4 * i) << 16);
        if (r->k[i] <= -LT_K_MAX || r->k[i] >= LT_K_MAX)
            return LT_E_REC;
    }
    return LT_OK;
}

/* (hi:lo) / d for hi < d (the quotient fits 32 bits), the remainder in *rem */
static inline u32 lt_udiv(u32 hi, u32 lo, u32 d, u32 *rem)
{
    u32 q = 0, i, top;

    for (i = 0; i < 32; i++) {
        top = hi >> 31;
        hi = hi << 1 | lo >> 31;
        lo <<= 1;
        q <<= 1;
        if (top || hi >= d) {
            hi -= d;
            q |= 1;
        }
    }
    *rem = hi;
    return q;
}

/* q + the rounding of rem/d to even (rem < d) */
static inline u32 lt_even(u32 q, u32 rem, u32 d)
{
    return q + (2 * rem > d || (2 * rem == d && (q & 1)));
}

/* A run of the lateral colour along one axis */
typedef struct {
    u32 n, den;                             /* the axis's points; 2D */
    s32 x, i0;                              /* the point; floor(src) */
    u32 r;                                  /* src's numerator = i0 den + r */
    u32 q1, r1;                             /* 2^25 = q1 den + r1: the step to the next point */
    u32 qw, rw, qa, ra;                     /* r 2^16 = qw den + rw; r1 2^16 = qa den + ra */
} lt_ca;

static inline void lt_ca_at(lt_ca *a, s32 x)
{
    s32 nk = (s32)(a->n - 1);
    long long num = (long long)nk * (s32)(a->den / 2 - 0x1000000u) + (long long)x * 0x2000000;
    unsigned long long u = num < 0 ? (unsigned long long)-num : (unsigned long long)num;
    u32 rem, q = lt_udiv((u32)(u >> 32), (u32)u, a->den, &rem);

    a->x = x;
    if (num < 0) {
        a->i0 = -(s32)q - (rem != 0);
        a->r = rem ? a->den - rem : 0;
    } else {
        a->i0 = (s32)q;
        a->r = rem;
    }
    a->qw = lt_udiv(a->r >> 16, a->r << 16, a->den, &a->rw);
}

static inline void lt_ca_start(lt_ca *a, s32 K, u32 n, s32 x)
{
    a->n = n;
    a->den = 2 * (0x1000000u + (u32)K);
    a->q1 = 0x2000000u / a->den;
    a->r1 = 0x2000000u % a->den;
    a->qa = lt_udiv(a->r1 >> 16, a->r1 << 16, a->den, &a->ra);
    lt_ca_at(a, x);
}

/* The point x (the next one by a step, else anew), clipped: its source and share */
static inline void lt_ca_get(lt_ca *a, s32 x, s32 *i0, u32 *w)
{
    if (x == a->x + 1) {
        a->x = x;
        a->r += a->r1;
        a->i0 += (s32)a->q1;
        a->qw += a->qa;
        a->rw += a->ra;
        if (a->rw >= a->den) {
            a->rw -= a->den;
            a->qw++;
        }
        if (a->r >= a->den) {
            a->r -= a->den;
            a->i0++;
            a->qw -= 0x10000;
        }
    } else if (x != a->x) {
        lt_ca_at(a, x);
    }
    if (a->i0 < 0) {
        *i0 = 0;
        *w = 0;
    } else if (a->i0 >= (s32)a->n - 1) {
        *i0 = (s32)a->n - 1;
        *w = 0;
    } else {
        *i0 = a->i0;
        *w = lt_even(a->qw, a->rw, a->den);
        if (*w > 0xffff)
            *w = 0xffff;
    }
}

/* v: a vector; its 16 values twice (the engine's perm takes either half) */
static inline void lt_twice(volatile u16 *v, u32 i, u32 val)
{
    v[i] = (u16)val;
    v[16 + i] = (u16)val;
}

/* The tone's nodes x_i */
static inline u32 lt_x(u32 i)
{
    return i >= 32 ? 4095 : (4095 * i * i + 512) >> 10;
}

/* The inverse's slopes s[0..32] and their shift: LT_OK, LT_E_TONE (no shift 0..30 fits) */
static inline int lt_slopes(const u16 *c, s32 *s, u32 *shift)
{
    u32 i, sh, n, d, any = 0, ok;

    for (i = 0; i < 32; i++)
        any |= c[i + 1] != c[i];
    if (!any) {
        sh = 14;                            /* the tools' top slope 1.0: floor(log2(32767)) */
    } else {
        for (sh = 0; sh <= 30; sh++) {
            for (i = 0, ok = 1; i < 32 && ok; i++) {
                d = c[i + 1] > c[i] ? c[i + 1] - c[i] : c[i] - c[i + 1];
                ok = d <= (0x7fffu * (lt_x(i + 1) - lt_x(i))) >> sh;
            }
            if (!ok)
                break;
        }
        if (!sh)
            return LT_E_TONE;
        sh--;
        if (sh > LT_SHIFT_MAX)
            sh = LT_SHIFT_MAX;
    }
    for (i = 0; i < 32; i++) {
        n = lt_x(i + 1) - lt_x(i);
        d = c[i + 1] > c[i] ? c[i + 1] - c[i] : c[i] - c[i + 1];
        d = lt_even((d << sh) / n, (d << sh) % n, n);
        s[i] = c[i + 1] < c[i] ? -(s32)d : (s32)d;
    }
    s[32] = 0;
    *shift = sh;
    return LT_OK;
}

/* The look's curve at the linear light v (Q12, 0..4095 of the gamma's full scale): its code x 16 (0..4080), in 32 bits.
 * The gamma R, G, B at v (node i at i/255, linear between, Q4 of their 12 bits; a node above 4095 read as 4095), their Y
 * (BT.601 in Q16), the tone on Y (node j at Y = j/256, its place in Q12 of a node; above node 255 its last segment
 * continued; a node above 1023 read as 1023), clipped to 0..1023, x 255/1023 x 16 rounded to even */
static inline u32 lt_look_node(const u8 *b, u32 at, u32 top)
{
    u32 n = omk_ispb_u16(b, at);

    return n > top ? top : n;
}

static inline u32 lt_look_code(const u8 *b, u32 v)
{
    u32 p = ((v * 255) << 12) / 4095, i = p >> 12, f = p & 4095, g[3], c, y, tp, j, u, a;
    s32 t0, t1, t;

    if (i >= 255) {
        i = 254;
        f = 4096;
    }
    for (c = 0; c < 3; c++)
        g[c] = (lt_look_node(b, OMK_ISPB_GAMMA + 512 * c + 2 * i, 4095) * (4096 - f) +
                lt_look_node(b, OMK_ISPB_GAMMA + 512 * c + 2 * i + 2, 4095) * f + 128) >> 8;
    y = (19595 * g[0] + 38470 * g[1] + 7471 * g[2] + 32768) >> 16;   /* <= 65520: y << 16 still fits 32 bits */
    tp = (y << 16) / 4095;
    j = tp >> 12;
    u = tp & 4095;
    if (j > 254) {
        u += (j - 254) << 12;
        j = 254;
    }
    t0 = (s32)lt_look_node(b, OMK_ISPB_TONE + 2 * j, 1023);
    t1 = (s32)lt_look_node(b, OMK_ISPB_TONE + 2 * j + 2, 1023);
    t = t0 * 4096 + (t1 - t0) * (s32)u;
    t = t < 0 ? 0 : t > 1023 * 4096 ? 1023 * 4096 : t;
    a = (u32)t * 255;
    return lt_even(a / 261888, a % 261888, 261888);
}

/* What lt_look saw: the white (the hull at v = 4095), the black (the curve at v = 0) and the deepest fall below the hull,
 * all codes x 16 */
typedef struct {
    u32 white, black, dip;
} lt_look_info;

/* The look's tone from the ISPB block b (omk_ispb.h; 0 - none): LT_OK; LT_E_NONE - the block sets not both the gamma and
 * the tone (the picture mode's own curves are in force: not known); LT_E_DIP - the curve falls below what it reached by
 * more than LT_LOOK_DIP (not a tone); LT_E_WHITE - its white below LT_LOOK_WHITE or its black not below half the white.
 * One pass over v = 0..4095 with the hull m(v) = the most of the curve up to v: enc[i] = m(x_i); lin[k] - the light of
 * the code 8k: the nearer of v - 1 and v where m(v - 1) < 128k <= m(v) (a tie - v), 0 at or below the black, 4095 above
 * the white; lin[32] continues the segment from the code 248 to the code 255. In the caller's task: about 4096 points of
 * some 60 operations each */
static inline int lt_look(const u8 *b, lt_tone *t, lt_look_info *in)
{
    u32 v, c, m = 0, prev = 0, k = 1, x = 0, last = 4095, aim, l;

    in->white = in->black = in->dip = 0;
    if (!b || (omk_ispb_u16(b, OMK_ISPB_PRESENT) & (OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE)) !=
              (OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE))
        return LT_E_NONE;
    t->lin[0] = 0;
    for (v = 0; v < 4096; v++) {
        c = lt_look_code(b, v);
        if (!v)
            m = in->black = c;
        else if (c > m)
            m = c;
        if (m - c > in->dip)
            in->dip = m - c;
        while (x < LT_TONE && lt_x(x) == v)
            t->enc[x++] = (u16)m;
        for (; k <= 32 && (aim = k < 32 ? 128 * k : 16 * 255) <= m; k++) {   /* the codes 8k, then 255: rising */
            l = !v ? 0 : 2 * (aim - prev) >= m - prev ? v : v - 1;
            if (k < 32)
                t->lin[k] = (u16)l;
            else
                last = l;
        }
        prev = m;
    }
    for (; k < 32; k++)
        t->lin[k] = 4095;
    t->lin[32] = (u16)(t->lin[31] + (16 * (last - t->lin[31]) + 7) / 14);
    in->white = m;
    if (in->dip > LT_LOOK_DIP)
        return LT_E_DIP;
    if (m < 16 * LT_LOOK_WHITE || 2 * in->black >= m)
        return LT_E_WHITE;
    return LT_OK;
}

static inline int lt_lin(volatile u16 *v, const lt_tone *t)
{
    u32 i;
    s32 d;

    for (i = 0; i < 32; i++) {
        d = (s32)t->lin[i + 1] - t->lin[i];
        if (d < -0x8000 || d > 0x7fff)
            return LT_E_SLOPE;
        lt_twice(v + 32 * (i / 16), i % 16, t->lin[i]);
        lt_twice(v + 64 + 32 * (i / 16), i % 16, (u32)d);
    }
    return LT_OK;
}

/* The grain's weight: its nodes (0 - 1023 everywhere) and their differences, as lt_lin's */
static inline void lt_gmask(volatile u16 *v, const u16 *nodes)
{
    u32 i, a, b;

    for (i = 0; i < 32; i++) {
        a = nodes ? nodes[i] : LT_GMASK_MAX;
        b = nodes ? nodes[i + 1] : LT_GMASK_MAX;
        a = a > LT_GMASK_MAX ? LT_GMASK_MAX : a;
        b = b > LT_GMASK_MAX ? LT_GMASK_MAX : b;
        lt_twice(v + 32 * (i / 16), i % 16, a);
        lt_twice(v + 64 + 32 * (i / 16), i % 16, b - a);
    }
}

static inline int lt_inv(volatile u16 *v, const lt_tone *t)
{
    s32 s[LT_TONE];
    u32 shift, L, p, m, i;

    if (lt_slopes(t->enc, s, &shift))
        return LT_E_TONE;
    for (i = 0; i < 32; i++)
        v[i] = (u16)lt_x(16);
    for (L = 2, v += 32; L <= 5; L++, v += 32)
        for (p = 0, m = 1u << (L - 1); p < 16; p++)
            lt_twice(v, p, p < m ? lt_x((m - 1 - p) * (1u << (6 - L)) + (1u << (5 - L))) : 0);
    for (p = 0; p < 32; p++) {
        lt_twice(v + 32 * (p / 16), p % 16, lt_x(31 - p));
        lt_twice(v + 64 + 32 * (p / 16), p % 16, t->enc[31 - p]);
        lt_twice(v + 128 + 32 * (p / 16), p % 16, (u32)s[31 - p]);
    }
    return LT_OK;
}

static inline int lt_loss(volatile u16 *v, const volatile u8 *rec, const lt_rec *r)
{
    u32 i;
    s32 d;

    for (i = 0; i < 16; i++) {
        d = (s32)lt_rd16(rec + r->loss + 2 * i + 2) - (s32)lt_rd16(rec + r->loss + 2 * i);
        if (d < -0x8000 || d > 0x7fff)
            return LT_E_SLOPE;
        lt_twice(v, i, lt_rd16(rec + r->loss + 2 * i));
        lt_twice(v + 32, i, (u32)d);
    }
    return LT_OK;
}

/* A table by h^2 (17 nodes) as the kernel's pwl: y_i, |dy_i| and the sign's mask (0xffff where dy_i < 0) */
static inline void lt_pwl16(volatile u16 *v, const u32 *y)
{
    u32 i;

    for (i = 0; i < 16; i++) {
        lt_twice(v, i, y[i]);
        lt_twice(v + 32, i, y[i + 1] >= y[i] ? y[i + 1] - y[i] : y[i] - y[i + 1]);
        lt_twice(v + 64, i, y[i + 1] < y[i] ? 0xffff : 0);
    }
}

static inline void lt_pwl(volatile u16 *v, const volatile u8 *rec, const lt_rec *r, u32 c)
{
    u32 y[LT_NODES], i, q, rem;
    s32 F0 = lt_rds16(rec + r->F + 4 * c), F1 = lt_rds16(rec + r->F + 4 * c + 2), num;

    for (i = 0; i < LT_NODES; i++)
        y[i] = lt_rd16(rec + r->mix + 2 * (LT_NODES * c + i));
    lt_pwl16(v, y);
    for (i = 0; i < LT_NODES; i++) {
        num = 524288 - 16 * F0 - F1 * (s32)i;
        if (num <= 0) {
            y[i] = 0;                       /* -0.5 and below round to a value <= 0: clipped to 0 */
            continue;
        }
        q = (u32)num / 8;
        rem = (u32)num % 8;
        q = lt_even(q, rem, 8);
        y[i] = q > 0xffff ? 0xffff : q;
    }
    lt_pwl16(v + 96, y);
}

static inline s32 lt_floor16(s32 v)
{
    return v >= 0 ? v & ~15 : -(s32)(((u32)-v + 15) & ~15u);
}

/* The ribbons of channel c along the rows: t (the source's place in the window, -32..31) and w by 6 vectors each, the
 * window's start S of each (its preset word 2 (S - 32)): the nearest to the ribbon's own place where every source with
 * a share has its next point in the window */
static inline int lt_hca(volatile u16 *v, u32 nq, s32 K, u32 W, volatile u32 *pw)
{
    s16 rel[LT_RIBBON];
    u16 w[LT_RIBBON];
    lt_ca a;
    u32 q, i, sh;
    s32 x0, src, lo, hi, mw, S, smin, smax;

    lt_ca_start(&a, K, W, 0);
    for (q = 0; q < nq; q++, v += 12 * 32) {
        x0 = (s32)(LT_RIBBON * q);
        lo = 0x7fffffff;
        hi = -0x7fffffff;
        mw = -0x7fffffff;
        for (i = 0; i < LT_RIBBON; i++) {
            lt_ca_get(&a, x0 + (s32)i, &src, &sh);
            src -= (s32)(32 * (i / 32) + (i & 16));
            rel[i] = (s16)src;
            w[i] = (u16)sh;
            if (src < lo)
                lo = src;
            if (src > hi)
                hi = src;
            if (sh && src > mw)
                mw = src;
        }
        smin = hi - 31 > mw - 30 ? hi - 31 : mw - 30;   /* the window's start: max(rel) - 31 and max(rel with w) - 30 */
        smin = -lt_floor16(-smin);
        smax = lt_floor16(lo + 32);
        if (smin > smax)
            return LT_E_FIT;
        S = x0 < smin ? smin : x0 > smax ? smax : x0;
        for (i = 0; i < LT_RIBBON; i++) {
            v[i] = (u16)(rel[i] - S);
            v[LT_RIBBON + i] = w[i];
        }
        pw[q] = (u32)(2 * (S - 32));
    }
    return LT_OK;
}

/* The lateral colour along the columns of a band from row y0 (16 rows a vector): the shares; the preset words: the
 * first row's source, then the rows' steps (0..2) by a byte */
static inline int lt_vw(volatile u16 *v, u32 nv, s32 K, u32 H, u32 y0, volatile u32 *pw)
{
    lt_ca a;
    u32 p, w, word = 0;
    s32 y, i0, prev = 0, st;

    lt_ca_start(&a, K, H, 0);
    for (p = 0; p < 16 * nv; p++) {
        y = (s32)y0 - 8 + (s32)p;
        y = y < 0 ? 0 : y > (s32)H - 1 ? (s32)H - 1 : y;
        lt_ca_get(&a, y, &i0, &w);
        lt_twice(v + 32 * (p / 16), p % 16, w);
        st = p ? i0 - prev : 0;
        if (st < 0 || st > 2)
            return LT_E_STEP;
        if (!p)
            pw[0] = (u32)i0;
        word |= (u32)st << 8 * (p % 4);
        if (p % 4 == 3) {
            pw[1 + p / 4] = word;
            word = 0;
        }
        prev = i0;
    }
    return LT_OK;
}

/* The recipe of the container cont into the block tab (vectors tab_vectors), its preset words into pw (count presets,
 * lc_info's): LT_OK, or why not. The record was read by lt_rec_read; gmask: the grain weight's LT_TONE nodes (0 - flat) */
static inline int lt_apply(volatile u16 *tab, u32 tab_vectors, const volatile u8 *cont, const volatile u8 *rec,
                           const lt_rec *r, const lt_tone *tone, const u16 *gmask, volatile u32 *pw, u32 presets)
{
    u32 k, i, n = lc_rd16(cont + LC_H_NTABLES), at = lc_rd32(cont + LC_H_TABLES), used = 0, need;
    u32 W = lc_rd16(cont + 0x40), H = lc_rd16(cont + 0x42);
    int e = LT_OK;

    for (k = 0; k < n && !e; k++) {
        const volatile u8 *s = cont + at + LC_TAB * k;
        u32 kind = s[0], c = s[1], first = lc_rd16(s + 2), nv = lc_rd16(s + 4), extra = lc_rd16(s + 6);
        volatile u16 *v = tab + 32 * first;

        need = lc_tab_presets(kind, nv);
        if (first + nv > tab_vectors || used + need > presets)
            return LT_E_SIZE;
        switch (kind) {
        case LC_TAB_STATIC:
            for (i = 0; i < 32 * nv; i++)
                v[i] = (u16)lc_rd16(cont + lc_rd32(s + 8) + 2 * i);
            break;
        case LC_TAB_LIN: e = lt_lin(v, tone); break;
        case LC_TAB_LOSS: e = lt_loss(v, rec, r); break;
        case LC_TAB_INV: e = lt_inv(v, tone); break;
        case LC_TAB_HCA: e = lt_hca(v, nv / 12, r->k[c], W, pw + used); break;
        case LC_TAB_PWL: lt_pwl(v, rec, r, c); break;
        case LC_TAB_VW: e = lt_vw(v, nv, r->k[c], H, extra, pw + used); break;
        case LC_TAB_GMASK: lt_gmask(v, gmask); break;
        default: e = LT_E_SIZE;
        }
        used += need;
    }
    return e;
}

#endif
