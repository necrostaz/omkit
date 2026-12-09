/* The lens on the mosaic in the phase `raw`: a variant's record, its tables, the plan of a still and the requests of the
 * stages `lensl` (the halo and the transmission on the small picture) and `lensk` (the kernel on the RAW) - plain C, no
 * firmware call, no floating point, no 64-bit type, so that core, the driver's worker and the host tests
 * (tests/host/test_fxlens.c) run it as it is and the PC's model of the same integer plan computes the same words.
 *
 * Light is the RAW's: Bayer RGGB, 12 bits, linear, the black not taken off. The planes p00 (R), p01 (Gr), p10 (Gb), p11
 * (B) take the parameters of their channel R, G, G, B; a black-and-white still's planes all take G's and have no lateral
 * colour (no colour comes from the lens). The field's height h^2 = r^2 / R^2 in Q16 (the picture's area 5184 x 3888 at
 * (12, 12), R half its diagonal): its tables are pieces of 16 lines over 17 nodes (h^2 = 0, 1/16 .. 1) in Q14.
 *
 *   lensl  FXW: per cell of M0 the source S = min(sat(M0 - black), ceiling), M0 := M0 - (1 - keep(h^2)) S in place (Mk;
 *          black + keep S only while S is below the ceiling: above it the light past the ceiling stays whole) and
 *          each level's source W_l(h^2) T(h^2) S summed to the grid D (16 x 16 pixels); then the programs of Bloom and
 *          Halation: FXD to the grids T (64) and U (256) for the levels there (rounding, FXBH_FXD_ROUND), FXG the
 *          level's gaussian, FXU from the coarsest grid up into M = Mk + the halo (the first FXU writes M from M0).
 *          A level on the grid M (a cell, 4 pixels; one at most): FXW's mode M first writes its source per cell into M
 *          (scale 2^em: R into p00, B into p11, G = p01 + p10 into p10), FXGM blurs those planes in place, the first FXU
 *          takes M as its input (p01 from p10), every FXU into M adds at 2^em, and FXA ends with M = min(Mk + rnd(M /
 *          2^em), 65535) (rounding half to even).
 *          A ring on the grid M (level R, its field sigma the radius r in pixels, 8..56; M or R, one at most): the same
 *          source by FXW's mode M, then FXO (in place, per plane) instead of FXGM: out = sum of rnd_even(s w / 2^15)
 *          over the taps (d, dy, w) at (y + dy, x + d) and (y + dy, x - d), zeros outside; the taps fxlens_ring from
 *          16 points of the circle r / 4 cells (Q14 positions from a Q12 cosine table), bilinear, the sum 32768.
 *   lensk  per band of rows: FXH the planes, R and B moved by the lateral colour, into the working memory; FXL the
 *          softness, keep and the copy's rows; the rows outside the area are the RAW (FXC). The mix (FXM) then adds
 *          M - M0 in place over the copy.
 *
 * A record (OLNS, omk_lens.h, mode 3 `raw`, its layer's width FXLENS_WIDTH): the head of 24 bytes (k[3] the lateral
 * colour, Q24), u16 sigma[4], u8 grid[4] (0 D, 1 T, 2 U, 3 M, 4 R, 255 none), u8 0[4], u16 w[3][L][17] (the levels' weights at the
 * source, Q16), u16 loss[17] (1 - T, Q16), u16 mix[3][17] (the soft share, Q16), u16 taps[3][5] (the softness's centre
 * and right half, Q16), padded to 16 bytes.
 *
 * The integer forms (rounding half up unless said; t16 = 65536 - loss):
 *   keep14_c = ((max(65536 - sum_l w_cl, 0) t16 >> 1) + 2^16) >> 17, m14_c = (mix_c + 2) >> 2,
 *   wt14_cl = ((w_cl t16 >> 1) + 2^16) >> 17; a piece s of a table: y_s, dy_s = y_s+1 - y_s, ddy_s = dy_s+1 - dy_s (the
 *   last 0), ddy saturated to +-32767;
 *   the taps Q15: (t + 1) >> 1, the centre 32768 - 2 sum;
 *   the lateral colour of R and B against G: E = round(65536 ((1 + k_G) / (1 + k_c) - 1)) (half away from zero),
 *   Cx = -((E (5207 - 2 dx) + 2) >> 2), Cy = -((E (3911 - 2 dy) + 2) >> 2) (floor shifts); a shift past 30 points of a
 *   plane's row refused;
 *   a level's gaussian: as Bloom's (omk_fxbh.h fxbh_gauss) on its grid;
 *   the grids' scales: a grid holds the sum of its levels below 65536, each addition from below at most 32767 (FXU), the
 *   gains down 2^-k;
 *   the ceiling by the white balance (wb Q7: R, 128, 128, B): capq_p = round((4 white - bq_p) min(wb) / wb_p) in quarter
 *   codes, 2 (bq_p + capq_p) in Q3 for FXH. */
#ifndef OMK_FXLENS_H
#define OMK_FXLENS_H

#include "omk_types.h"
#include "omk_fxbh.h"

/* OMK_FX_FN (omk_fx.h): the executor's file makes the record's parse and its tables functions of their own in both
 * build kinds (tools/buildcheck.py --same compares their bytes) */
#ifndef OMK_FX_FN
#define OMK_FX_FN static inline
#endif

#define FXLENS_MODE_RAW 3u                  /* the record's mode */
#define FXLENS_WIDTH 1312u                  /* its layer's width: M's (the records of the full and the quarter plane are 1296 and 648 wide) */
#define FXLENS_LEVELS_MAX 3u
#define FXLENS_D_LEVELS_MAX 2u
#define FXLENS_M_LEVELS_MAX 1u              /* levels on M's cells (M or R) */
#define FXLENS_RING_MAX 40u                 /* the ring's taps (d >= 0) at most: r 8..39 gives 14..36, r 40..56 20..23 */
#define FXLENS_RING_DENSE 40u               /* r from here: 32 points, each on its nearest cell */
#define FXLENS_RING_R_MIN 8u
#define FXLENS_RING_R_MAX 56u
#define FXLENS_RING_SLACK 64u               /* M's room under a ring: FXO's roundings */
#define FXLENS_REC_HEAD 24u
#define FXLENS_REC_FIELDS 40u               /* the head and the levels' fields */
#define FXLENS_REC_MAX 512u                 /* the longest record (3 levels) */
#define FXLENS_NODES 17u
#define FXLENS_SEGS 16u
#define FXLENS_ONE14 16384u
enum { FXLENS_D, FXLENS_T, FXLENS_U, FXLENS_M, FXLENS_R };   /* the grids (R: the ring on M's cells) */

enum {
    FXLENS_OK = 0,
    FXLENS_E_REC = -1,                      /* the record: its length, mode, width, levels or fields */
    FXLENS_E_LEVEL = -2,                    /* more than 3 levels, 2 on D or 1 on M, the weights' sum above 1 */
    FXLENS_E_CA = -3,                       /* the lateral colour: k out of +-1/2, a shift past 30 points */
    FXLENS_E_PWL = -4,                      /* a table's node out of 0..1 */
    FXLENS_E_SHOT = -5,                     /* the still: white, a black, the white balance (64..1024, Q7) */
    FXLENS_E_ADDR = -6,                     /* a request's rows or addresses */
    FXLENS_E_SIGMA = -7                     /* the softness's taps, a level's gaussian */
};

static inline const char *fxlens_why(int code)
{
    static const char *const why[] = {"ok", "rec", "level", "ca", "pwl", "shot", "addr", "sigma"};

    return code <= 0 && code >= FXLENS_E_SIGMA ? why[-code] : "?";
}

/* ---- The geometry (the RAW of 5240 x 3912, its area 5184 x 3888 at (12, 12)) ---- */
#define FXLENS_RAW_PITCH 8384u
#define FXLENS_SUB_V 82u                    /* vectors of 32 of a plane's row (2620 points of 2624) */
#define FXLENS_SUB_N (32u * FXLENS_SUB_V)
#define FXLENS_CELLS 1312u                  /* cells of a row of M */
#define FXLENS_CELL_V 41u
#define FXLENS_PAIR0 6u                     /* the area's rows of a plane (pairs of RAW rows): 6 .. 1949 */
#define FXLENS_PAIR1 1950u
#define FXLENS_LAY_V (FXLENS_SUB_V + 2u)    /* a plane's row in the working memory: a field, 82 vectors, a field */
#define FXLENS_LAY_PLANE (FXLENS_LAY_V * 64u)                   /* 5376 */
#define FXLENS_LAY_ROW (4u * FXLENS_LAY_PLANE)                  /* 21504: a pair's 4 planes */
#define FXLENS_LAY_PAD 4u                   /* rows of the working memory above and below a band (the softness) */
#define FXLENS_RIBBONS 9u                   /* FXL's ribbons across a row: 8 of 10 vectors and a tail of 2 */
/* The block of the height's tables (the engine reads them, written once a still): X^2 of M's cells (1312), of the
 * planes' points dx = 0 and dx = 1 (2624 each), u16 */
#define FXLENS_GEO_X2C 0u
#define FXLENS_GEO_X2S (FXLENS_CELLS * 2u)
#define FXLENS_GEO_BYTES (FXLENS_GEO_X2S + 4u * FXLENS_SUB_N)  /* 13120 */
#define FXLENS_GEO_WORDS (FXLENS_GEO_BYTES / 2u)

/* q2(d) = min(((d^2 >> 4) 3273 + 2^16) >> 17, 65535): d^2 / (4 R^2) in Q16 of a doubled coordinate d = 2 (x - c); the
 * product in two parts (no 64-bit type) */
static inline u32 fxlens_q2(s32 d)
{
    u32 a = ((u32)(d < 0 ? -d : d) * (u32)(d < 0 ? -d : d)) >> 4, v;

    v = ((a >> 8) * 3273u + (((a & 255u) * 3273u + 65536u) >> 8)) >> 9;
    return v > 0xffffu ? 0xffffu : v;
}

/* The block's u16 at index i: X^2 of cell i (< 1312), then of the plane dx = 0 and dx = 1 (column j of 2624) */
static inline u32 fxlens_geo_word(u32 i)
{
    if (i < FXLENS_CELLS)
        return fxlens_q2((s32)(8u * i) - 5204);
    i -= FXLENS_CELLS;
    return fxlens_q2((s32)(4u * (i % FXLENS_SUB_N) + 2u * (i / FXLENS_SUB_N)) - 5207);
}

/* The least X^2 of vector v of the cells (< 41), or of the plane dx (< 82): the programs pick a table's piece by it */
static inline u32 fxlens_x2min(u32 v, u32 plane, u32 dx)
{
    u32 k, m = 0xffffu, x;

    for (k = 32u * v; k < 32u * v + 32u; k++) {
        x = plane ? fxlens_q2((s32)(4u * k + 2u * dx) - 5207) : fxlens_q2((s32)(8u * k) - 5204);
        m = x < m ? x : m;
    }
    return m;
}

/* ---- The record ---- */
typedef struct {
    u32 bytes, n10, flags, nl;
    s32 k[3];                               /* the lateral colour of R, G, B, Q24 (r' = r (1 + k)) */
    u8 grid[FXLENS_LEVELS_MAX];             /* FXLENS_D.. */
    u16 sigma[FXLENS_LEVELS_MAX];           /* px of the frame, 0 - no blur */
    u16 w[3][FXLENS_LEVELS_MAX][FXLENS_NODES];
    u16 loss[FXLENS_NODES];
    u16 mix[3][FXLENS_NODES];
    u16 taps[3][5];
} fxlens_rec;

static inline u32 fxlens_rd16(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8;
}

/* The bytes one record of nl levels needs */
static inline u32 fxlens_rec_need(u32 nl)
{
    return FXLENS_REC_FIELDS + 2u * (3u * nl * FXLENS_NODES + FXLENS_NODES + 3u * FXLENS_NODES + 15u);
}

/* A record of len bytes (at least its own length, the head's first word) into r: FXLENS_OK or FXLENS_E_REC */
OMK_FX_FN int fxlens_parse(const u8 *b, u32 len, fxlens_rec *r)
{
    u32 n16, nl, c, l, i, at;

    if (len < FXLENS_REC_FIELDS)
        return FXLENS_E_REC;
    n16 = fxlens_rd16(b);
    nl = b[7];
    if (b[6] != FXLENS_MODE_RAW || fxlens_rd16(b + 4) != FXLENS_WIDTH || b[8] || nl > FXLENS_LEVELS_MAX || (n16 & 15u) ||
        n16 > len || fxlens_rec_need(nl) > n16)
        return FXLENS_E_REC;
    r->bytes = n16;
    r->n10 = fxlens_rd16(b + 2);
    r->flags = b[9];
    r->nl = nl;
    for (c = 0; c < 3; c++)
        r->k[c] = (s32)(fxlens_rd16(b + 12 + 4 * c) | fxlens_rd16(b + 14 + 4 * c) << 16);
    for (l = 0; l < FXLENS_LEVELS_MAX; l++) {
        r->grid[l] = l < nl ? b[32 + l] : 0;
        r->sigma[l] = l < nl ? (u16)fxlens_rd16(b + 24 + 2 * l) : 0;
        if (l < nl && b[32 + l] > FXLENS_R)
            return FXLENS_E_REC;
    }
    at = FXLENS_REC_FIELDS;
    for (c = 0; c < 3; c++)
        for (l = 0; l < FXLENS_LEVELS_MAX; l++)
            for (i = 0; i < FXLENS_NODES; i++)
                r->w[c][l][i] = l < nl ? (u16)fxlens_rd16(b + at + 2 * ((c * nl + l) * FXLENS_NODES + i)) : 0;
    at += 2u * 3u * nl * FXLENS_NODES;
    for (i = 0; i < FXLENS_NODES; i++, at += 2)
        r->loss[i] = (u16)fxlens_rd16(b + at);
    for (c = 0; c < 3; c++)
        for (i = 0; i < FXLENS_NODES; i++, at += 2)
            r->mix[c][i] = (u16)fxlens_rd16(b + at);
    for (c = 0; c < 3; c++)
        for (i = 0; i < 5; i++, at += 2)
            r->taps[c][i] = (u16)fxlens_rd16(b + at);
    return FXLENS_OK;
}

/* ---- The variant's tables (once a variant and colour or black and white) ---- */
typedef struct {
    u32 mono, nl;
    s16 keep[3][FXLENS_SEGS][3];            /* per channel slot (R, G, B; black and white: G's in all): y, dy, ddy */
    s16 m[3][FXLENS_SEGS][3];
    s16 wt[3][FXLENS_LEVELS_MAX][FXLENS_SEGS][3];
    u16 wt14[3][FXLENS_LEVELS_MAX][FXLENS_NODES];
    u16 taps[3][5];                         /* Q15 */
    s32 ca[2][3];                           /* R and B: E, Cx, Cy */
    u8 grid[FXLENS_LEVELS_MAX];
    u16 sigma[FXLENS_LEVELS_MAX];
    u32 passes[FXLENS_LEVELS_MAX];          /* 0 - no gaussian */
    u32 gw[FXLENS_LEVELS_MAX][FXBH_RMAX + 1];
    u32 ring_n, ring_dmax;                  /* the ring's taps (a level R): d from ring_dmax down to 0 */
    u8 ring_d[FXLENS_RING_MAX];
    s16 ring_dy[FXLENS_RING_MAX];
    u16 ring_w[FXLENS_RING_MAX];            /* Q15, on both cells +-d when d > 0 */
    struct {                                /* fxlens_ring's work: the cells (dy, d >= 0), their sums, shares, order (here,
                                               not on the stack: R's job task has little, and the inlined function's
                                               arrays went into its frame whether a record had a ring or not) */
        signed char cy[64], cx[64];
        u8 ord[64];
        u16 q[64];
        u32 acc[64];
    } rw;
} fxlens_tab;

/* Floor shift of a signed value (the right shift of a negative int is the compiler's own) */
static inline s32 fxlens_asr(s32 v, u32 n)
{
    return v >= 0 ? v >> n : -(s32)((((u32)-(v + 1)) >> n) + 1u);
}

/* round(num 2^sh / den), half up, long division: den below 2^31, the quotient within 32 bits (the caller's bounds) */
static inline u32 fxlens_div_sh(u32 num, u32 sh, u32 den)
{
    u32 q = num / den, r = num % den, i;

    for (i = 0; i <= sh; i++) {
        q <<= 1;
        r <<= 1;
        if (r >= den) {
            r -= den;
            q |= 1u;
        }
    }
    return (q + 1u) >> 1;
}

/* ((a b >> 1) + 2^16) >> 17 for a, b at most 65536 (a b up to 2^32) */
static inline u32 fxlens_q14of(u32 a, u32 b)
{
    if (a == 65536u)
        return (b * 32768u + 65536u) >> 17;
    return (((a * b) >> 1) + 65536u) >> 17;
}

/* The pieces of a table of 17 nodes y (0..16384): FXLENS_E_PWL out of range */
static inline int fxlens_segs(const u32 *y, s16 (*seg)[3])
{
    s32 dy[FXLENS_SEGS], d;
    u32 s;

    for (s = 0; s < FXLENS_NODES; s++)
        if (y[s] > FXLENS_ONE14)
            return FXLENS_E_PWL;
    for (s = 0; s < FXLENS_SEGS; s++)
        dy[s] = (s32)y[s + 1] - (s32)y[s];
    for (s = 0; s < FXLENS_SEGS; s++) {
        d = s + 1 < FXLENS_SEGS ? dy[s + 1] - dy[s] : 0;
        seg[s][0] = (s16)y[s];
        seg[s][1] = (s16)dy[s];
        seg[s][2] = (s16)(d > 0x7fff ? 0x7fff : d < -0x7fff ? -0x7fff : d);
    }
    return FXLENS_OK;
}

#define FXLENS_CA_SHIFT_MAX 30              /* a plane's row moved by at most this (FXH's window: a vector, 2 spare) */

/* The lateral colour of the plane (dx, dy) of channel kc against G (kg), Q24: e, cx, cy */
static inline int fxlens_ca(s32 kc, s32 kg, u32 dx, u32 dy, s32 *ca)
{
    const s32 lim = 1 << 23;
    s32 e, v, s, j;
    u32 q;

    if (kc <= -lim || kc >= lim || kg <= -lim || kg >= lim)
        return FXLENS_E_CA;
    q = fxlens_div_sh((u32)(kg >= kc ? kg - kc : kc - kg), 16, (u32)((1 << 24) + kc));
    e = kg >= kc ? (s32)q : -(s32)q;
    ca[0] = e;
    ca[1] = -fxlens_asr(e * (5207 - 2 * (s32)dx) + 2, 2);
    ca[2] = -fxlens_asr(e * (3911 - 2 * (s32)dy) + 2, 2);
    for (j = 0; j < 2; j++) {
        v = fxlens_asr(e * (j ? (s32)FXLENS_SUB_N - 1 : 0) + ca[1], 16);
        s = v + 1;
        if ((v < 0 ? -v : v) > FXLENS_CA_SHIFT_MAX || (s < 0 ? -s : s) > FXLENS_CA_SHIFT_MAX + 1)
            return FXLENS_E_CA;
    }
    return FXLENS_OK;
}

static const u16 fxlens_grid_px[5] = {16, 64, 256, 4, 4};

/* The ring's taps for a radius r (pixels): 16 points (k + 1/2) 22.5 degrees, (r cos, r sin) in Q14 cells (r / 4 by a Q12
 * table: exact), bilinear over the cells (products Q28, each >> 4: mirrored cells equal bit for bit); from r
 * FXLENS_RING_DENSE 32 points (k + 1/2) 11.25 degrees, each 2^23 on its nearest cell (halves away from zero: mirrored
 * points on mirrored cells; 32 bilinear points would want up to 64 taps); per cell (dy, d >= 0) its share Q15
 * floor(acc / 2^13), the rest of 32768 by the largest remainders (ties: d, dy), a cell d > 0 taking 2
 * at a time (both +-d); the taps by d from the largest down, by dy; an empty d a tap (d, 0, 0). FXLENS_E_SIGMA past
 * the limits */
static inline int fxlens_ring(u32 r, fxlens_tab *t)
{
    static const s32 cs[4] = {4017, 3406, 2276, 799};
    static const s32 cs32[8] = {4076, 3920, 3612, 3166, 2598, 1931, 1189, 401};
    signed char *cy = t->rw.cy, *cx = t->rw.cx;
    u8 *ord = t->rw.ord;
    u16 *q = t->rw.q;
    u32 *acc = t->rw.acc;
    s32 c, sn, fx, fy, x0, y0, tx, ty, a, b, d;
    u32 n = 0, k, i, j, e, w, deficit, sum = 0, moved, dmax = 0, dense = r >= FXLENS_RING_DENSE, np = dense ? 32u : 16u;
    u32 qs = dense ? 3u : 2u, qm = dense ? 7u : 3u;

    if (r < FXLENS_RING_R_MIN || r > FXLENS_RING_R_MAX)
        return FXLENS_E_SIGMA;
    for (k = 0; k < np; k++) {
        a = dense ? cs32[k & qm] : cs[k & qm];
        b = dense ? cs32[qm - (k & qm)] : cs[qm - (k & qm)];
        c = (k >> qs) == 0 ? a : (k >> qs) == 1 ? -b : (k >> qs) == 2 ? -a : b;
        sn = (k >> qs) == 0 ? b : (k >> qs) == 1 ? a : (k >> qs) == 2 ? -b : -a;
        fx = (s32)r * c;
        fy = (s32)r * sn;
        x0 = fxlens_asr(fx, 14);
        y0 = fxlens_asr(fy, 14);
        tx = fx - x0 * 16384;
        ty = fy - y0 * 16384;
        if (dense) {                        /* the nearest cell: whole tx, ty, half away from zero */
            if (fx >= 0 ? tx >= 8192 : tx > 8192)
                x0++;
            if (fy >= 0 ? ty >= 8192 : ty > 8192)
                y0++;
            tx = ty = 0;
        }
        for (e = 0; e < (dense ? 1u : 4u); e++) {
            w = dense ? 1u << 23 : (u32)((e & 1u) ? tx : 16384 - tx) * (u32)((e & 2u) ? ty : 16384 - ty) >> 4;
            d = x0 + (s32)(e & 1u);
            if (!w || d < 0)
                continue;                   /* the taps d < 0 mirror d > 0's */
            for (i = 0; i < n && (cy[i] != y0 + (s32)(e >> 1) || cx[i] != d); i++)
                ;
            if (i == n) {
                if (n == 64 || d > 15 || y0 + (s32)(e >> 1) < -15 || y0 + (s32)(e >> 1) > 15)
                    return FXLENS_E_SIGMA;
                cy[n] = (signed char)(y0 + (s32)(e >> 1));
                cx[n] = (signed char)d;
                acc[n++] = 0;
            }
            acc[i] += w;
        }
    }
    for (i = 0; i < n; i++) {
        q[i] = (u16)(acc[i] >> 13);
        sum += (cx[i] ? 2u : 1u) * q[i];
        dmax = (u32)cx[i] > dmax ? (u32)cx[i] : dmax;
        for (j = i; j > 0; j--) {           /* by the remainder down, then d, dy up */
            k = ord[j - 1];
            if ((acc[k] & 8191u) > (acc[i] & 8191u) || ((acc[k] & 8191u) == (acc[i] & 8191u) &&
                                                         (cx[k] < cx[i] || (cx[k] == cx[i] && cy[k] < cy[i]))))
                break;
            ord[j] = (u8)k;
        }
        ord[j] = (u8)i;
    }
    if (sum > 32768u)
        return FXLENS_E_SIGMA;
    deficit = 32768u - sum;
    while (deficit) {
        for (moved = 0, j = 0; j < n && deficit; j++) {
            k = ord[j];
            if ((cx[k] ? 2u : 1u) <= deficit) {
                q[k]++;
                deficit -= cx[k] ? 2u : 1u;
                moved = 1;
            }
        }
        if (!moved)
            return FXLENS_E_SIGMA;
    }
    if (dmax > 15u)
        return FXLENS_E_SIGMA;
    t->ring_n = 0;
    t->ring_dmax = dmax;
    for (d = (s32)dmax; d >= 0; d--) {
        e = t->ring_n;
        for (y0 = -15; y0 <= 15; y0++)
            for (i = 0; i < n; i++)
                if (cx[i] == d && cy[i] == y0 && q[i]) {
                    if (t->ring_n == FXLENS_RING_MAX)
                        return FXLENS_E_SIGMA;
                    t->ring_d[t->ring_n] = (u8)d;
                    t->ring_dy[t->ring_n] = (s16)y0;
                    t->ring_w[t->ring_n++] = (u16)q[i];
                }
        if (e == t->ring_n) {
            if (t->ring_n == FXLENS_RING_MAX)
                return FXLENS_E_SIGMA;
            t->ring_d[t->ring_n] = (u8)d;
            t->ring_dy[t->ring_n] = 0;
            t->ring_w[t->ring_n++] = 0;
        }
    }
    for (i = 0; i < n; i++)
        if (cy[i] < -15 || cy[i] > 15)
            return FXLENS_E_SIGMA;
    return FXLENS_OK;
}

/* A record's tables (mono: black and white). The checks in the PC model's order, so that a refusal's code is the same */
OMK_FX_FN int fxlens_tables(const fxlens_rec *r, u32 mono, fxlens_tab *t)
{
    u32 nl = r->nl, c, ci, l, n, nd = 0, nm = 0, t16[FXLENS_NODES], f, y[FXLENS_NODES], k;
    s32 t0;
    int rc;

    for (l = 0; l < nl; l++) {
        nd += r->grid[l] == FXLENS_D;
        nm += r->grid[l] == FXLENS_M || r->grid[l] == FXLENS_R;
    }
    if (nl > FXLENS_LEVELS_MAX || nd > FXLENS_D_LEVELS_MAX || nm > FXLENS_M_LEVELS_MAX)
        return FXLENS_E_LEVEL;
    for (n = 0; n < FXLENS_NODES; n++)
        t16[n] = 65536u - r->loss[n];
    for (c = 0; c < 3; c++)
        for (n = 0; n < FXLENS_NODES; n++) {
            for (f = 0, l = 0; l < nl; l++)
                f += r->w[c][l][n];
            if (f > 65536u + nl)
                return FXLENS_E_LEVEL;
        }
    t->mono = mono;
    t->nl = nl;
    for (ci = 0; ci < 3; ci++) {
        c = mono ? 1u : ci;
        for (l = 0; l < FXLENS_LEVELS_MAX; l++)
            for (n = 0; n < FXLENS_NODES; n++)
                t->wt14[ci][l][n] = l < nl ? (u16)fxlens_q14of(r->w[c][l][n], t16[n]) : 0;
    }
    for (ci = 0; ci < 3; ci++) {
        c = mono ? 1u : ci;
        for (k = 0; k < 5; k++)
            t->taps[ci][k] = (u16)((r->taps[c][k] + 1u) >> 1);
        t0 = 32768 - 2 * ((s32)t->taps[ci][1] + t->taps[ci][2] + t->taps[ci][3] + t->taps[ci][4]);
        if (t0 <= 0 || t0 > 32768)
            return FXLENS_E_SIGMA;
        t->taps[ci][0] = (u16)t0;
    }
    for (ci = 0; ci < 3; ci++) {
        c = mono ? 1u : ci;
        for (n = 0; n < FXLENS_NODES; n++) {
            for (f = 0, l = 0; l < nl; l++)
                f += r->w[c][l][n];
            y[n] = fxlens_q14of(f < 65536u ? 65536u - f : 0u, t16[n]);
        }
        if ((rc = fxlens_segs(y, t->keep[ci])) != FXLENS_OK)
            return rc;
    }
    for (ci = 0; ci < 3; ci++) {
        c = mono ? 1u : ci;
        for (n = 0; n < FXLENS_NODES; n++)
            y[n] = (r->mix[c][n] + 2u) >> 2;
        if ((rc = fxlens_segs(y, t->m[ci])) != FXLENS_OK)
            return rc;
    }
    for (ci = 0; ci < 3; ci++)
        for (l = 0; l < nl; l++) {
            for (n = 0; n < FXLENS_NODES; n++)
                y[n] = t->wt14[ci][l][n];
            if ((rc = fxlens_segs(y, t->wt[ci][l])) != FXLENS_OK)
                return rc;
        }
    if (mono) {
        rc = fxlens_ca(0, 0, 0, 0, t->ca[0]);
        if (rc == FXLENS_OK)
            rc = fxlens_ca(0, 0, 1, 1, t->ca[1]);
    } else {
        rc = fxlens_ca(r->k[0], r->k[1], 0, 0, t->ca[0]);
        if (rc == FXLENS_OK)
            rc = fxlens_ca(r->k[2], r->k[1], 1, 1, t->ca[1]);
    }
    if (rc != FXLENS_OK)
        return rc;
    for (l = 0; l < FXLENS_LEVELS_MAX; l++) {
        t->grid[l] = l < nl ? r->grid[l] : 0;
        t->sigma[l] = l < nl ? r->sigma[l] : 0;
        t->passes[l] = 0;
        for (k = 0; k <= FXBH_RMAX; k++)
            t->gw[l][k] = 0;
        if (l < nl && r->grid[l] == FXLENS_R) {
            if ((rc = fxlens_ring(r->sigma[l], t)) != FXLENS_OK)
                return rc;
            continue;
        }
        if (l < nl && r->sigma[l] && fxbh_gauss(r->sigma[l], fxlens_grid_px[r->grid[l]], &t->passes[l], t->gw[l]))
            return FXLENS_E_SIGMA;
    }
    return FXLENS_OK;
}

/* ---- The still ---- */
typedef struct {
    u32 black_q[4];                         /* the planes' black, quarter codes (the RAW's descriptor D+240..246) */
    u32 white;
    u32 wb_r, wb_b;                         /* Q7; both 0 - none: no ceiling by the white balance */
} fxlens_shot;

#define FXLENS_WB_MIN 64u
#define FXLENS_WB_MAX 1024u

static inline int fxlens_shot_ok(const fxlens_shot *s)
{
    u32 p;

    if (!s->white || s->white > 4095u)
        return 0;
    for (p = 0; p < 4; p++)
        if (s->black_q[p] >= 4u * s->white)
            return 0;
    if ((s->wb_r || s->wb_b) && (s->wb_r < FXLENS_WB_MIN || s->wb_r > FXLENS_WB_MAX || s->wb_b < FXLENS_WB_MIN ||
                                 s->wb_b > FXLENS_WB_MAX))
        return 0;
    return 1;
}

/* The ceilings of the planes' light by the white balance, quarter codes (cap[4]): 0 - none (no white balance) */
static inline int fxlens_caps(const fxlens_shot *s, u32 *cap)
{
    u32 wb[4], lo, p;

    if (!s->wb_r && !s->wb_b)
        return 0;
    wb[0] = s->wb_r;
    wb[1] = wb[2] = 128u;
    wb[3] = s->wb_b;
    lo = wb[0] < wb[3] ? wb[0] : wb[3];
    lo = lo < 128u ? lo : 128u;
    for (p = 0; p < 4; p++)
        cap[p] = fxbh_rdiv((4u * s->white - s->black_q[p]) * lo, wb[p]);
    return 1;
}

/* ---- The plan of `lensl` ---- */
#define FXLENS_FXW_F_MAX 4u                 /* FXW's scale of D: 0..4 */
#define FXLENS_E_TOP 16u
#define FXLENS_E_M_MAX 4u                   /* the halo's largest scale in M before FXA (FXW's mode M: 14 - em, 15 - em) */
#define FXLENS_NONE 0xffu
#define FXLENS_TACC 3u                      /* the keys of e[] past the levels: T's and D's sums */
#define FXLENS_DACC 4u

typedef struct {
    u32 g, sh;                              /* a gain of FXU (all its planes) */
} fxlens_gain;

typedef struct {
    u32 nl, ch[4];
    u32 f[FXLENS_LEVELS_MAX];               /* FXW's scale of level l */
    u32 fd_t[FXLENS_LEVELS_MAX], fd_u[FXLENS_LEVELS_MAX];  /* FXD's scale D -> T, T -> U of a level T or U */
    u32 e[5];                               /* the grids' units 2^e: the levels, then T's and D's sums */
    u32 t_acc, d_acc;                       /* the level summing T, D (FXLENS_NONE - zeros) */
    u32 nts, ts[FXLENS_LEVELS_MAX + 1];     /* the sources T -> D in order: FXLENS_TACC, the other levels T */
    fxlens_gain up_t[FXLENS_LEVELS_MAX];    /* level U -> T's sum */
    fxlens_gain up_d[5];                    /* by the source's key (FXLENS_TACC or a level T) -> D's sum */
    fxlens_gain up_m[5];                    /* FXLENS_DACC and the other levels D -> M */
    u32 capq[4];                            /* the source's ceiling (quarter codes), 0xffff - none */
    u32 bq[4];                              /* the planes' black (quarter codes) */
    u32 m_lev, em;                          /* the level on M (FXLENS_NONE - none), the halo's scale 2^em in M */
    u32 ndl, dl[FXLENS_LEVELS_MAX];         /* the levels through D (all but M's), in order: FXW's outputs */
} fxlens_layer;

/* The largest value (a cell's units) of the sum of the levels' sources: ceil(16380 max_c,n sum wt14 / 16384); n[l] - how
 * many times level l counts */
static inline u32 fxlens_bound(const fxlens_tab *t, const u32 *cnt)
{
    u32 c, i, l, s, b = 0, any = 0;

    for (l = 0; l < t->nl; l++)
        any |= cnt[l];
    if (!any)
        return 0;
    for (c = 0; c < 3; c++)
        for (i = 0; i < FXLENS_NODES; i++) {
            for (s = 0, l = 0; l < t->nl; l++)
                s += cnt[l] * t->wt14[c][l][i];
            b = s > b ? s : b;
        }
    return (16380u * b + FXLENS_ONE14 - 1u) / FXLENS_ONE14;
}

static inline u32 fxlens_bound1(const fxlens_tab *t, u32 a, u32 b)
{
    u32 cnt[FXLENS_LEVELS_MAX] = {0, 0, 0};

    if (a < FXLENS_LEVELS_MAX)
        cnt[a]++;
    if (b < FXLENS_LEVELS_MAX)
        cnt[b]++;
    return fxlens_bound(t, cnt);
}

/* The largest e <= top with v 2^e <= cap */
static inline u32 fxlens_exp(u32 v, u32 cap, u32 top)
{
    u32 e = 0;

    while (e < top && (v << (e + 1u)) <= cap)
        e++;
    return e;
}

static inline u32 fxlens_min(u32 a, u32 b)
{
    return a < b ? a : b;
}

/* FXW's scale and FXD's under e_want (steps 1: D -> T, 2: and T -> U): the e reached */
static inline u32 fxlens_realize(fxlens_layer *lp, u32 l, u32 e_want, u32 steps)
{
    u32 got, k, fk;

    lp->f[l] = fxlens_min(FXLENS_FXW_F_MAX, e_want);
    got = lp->f[l];
    for (k = 0; k < steps; k++) {
        fk = fxlens_min(3u, e_want - got);
        got += fk;
        if (k == 0)
            lp->fd_t[l] = fk;
        else
            lp->fd_u[l] = fk;
    }
    return got;
}

static inline int fxlens_gain_of(u32 e_down, fxlens_gain *g)
{
    static const u32 one[1] = {1u};

    return fxbh_gains(one, one, 1, e_down, &g->g, &g->sh) ? FXLENS_E_LEVEL : FXLENS_OK;
}

static inline int fxlens_layer_plan(const fxlens_tab *t, const fxlens_shot *s, fxlens_layer *lp)
{
    u32 nl = t->nl, l, k, et, ed, em, lu[3], lt[3], ld[3], lm[3], nu = 0, nt = 0, nd = 0, nm = 0, ndt, cnt[3], i;
    int rc = FXLENS_OK;

    if (!fxlens_shot_ok(s))
        return FXLENS_E_SHOT;
    for (i = 0; i < sizeof(*lp) / 4; i++)
        ((u32 *)lp)[i] = 0;
    lp->nl = nl;
    for (k = 0; k < 4; k++) {
        lp->ch[k] = t->mono ? 1u : k == 0 ? 0u : k == 3 ? 2u : 1u;
        lp->bq[k] = s->black_q[k];
    }
    lp->m_lev = FXLENS_NONE;
    for (l = 0; l < nl; l++) {
        if (t->grid[l] == FXLENS_M || t->grid[l] == FXLENS_R) {
            lm[nm++] = l;
            continue;
        }
        lp->dl[lp->ndl++] = l;
        if (t->grid[l] == FXLENS_U)
            lu[nu++] = l;
        else if (t->grid[l] == FXLENS_T)
            lt[nt++] = l;
        else
            ld[nd++] = l;
    }
    ndt = nu + nt + nd;
    for (i = 0; i < nu; i++) {
        l = lu[i];
        lp->e[l] = fxlens_realize(lp, l, fxlens_exp(fxlens_bound1(t, l, FXLENS_NONE), 0xffffu, FXLENS_E_TOP), 2);
    }
    lp->t_acc = nt ? lt[0] : FXLENS_NONE;
    if (nt || nu) {
        cnt[0] = cnt[1] = cnt[2] = 0;
        if (nt)
            cnt[lt[0]]++;
        for (i = 0; i < nu; i++)
            cnt[lu[i]]++;
        et = fxlens_exp(fxlens_bound(t, cnt), 0xffffu, FXLENS_E_TOP);
        for (i = 0; i < nu; i++) {
            et = fxlens_min(et, fxlens_exp(fxlens_bound1(t, lu[i], FXLENS_NONE), 0x7fffu, FXLENS_E_TOP));
            et = fxlens_min(et, lp->e[lu[i]]);
        }
        lp->e[FXLENS_TACC] = nt ? fxlens_realize(lp, lt[0], et, 1) : et;
        if (nt)
            lp->e[lt[0]] = lp->e[FXLENS_TACC];
    }
    for (i = 1; i < nt; i++)
        lp->e[lt[i]] = fxlens_realize(lp, lt[i], fxlens_exp(fxlens_bound1(t, lt[i], FXLENS_NONE), 0xffffu, FXLENS_E_TOP),
                                      1);
    lp->d_acc = nd ? ld[0] : FXLENS_NONE;
    lp->nts = 0;
    if (nt || nu)
        lp->ts[lp->nts++] = FXLENS_TACC;
    for (i = 1; i < nt; i++)
        lp->ts[lp->nts++] = lt[i];
    if (!fxlens_caps(s, lp->capq))
        lp->capq[0] = lp->capq[1] = lp->capq[2] = lp->capq[3] = 0xffffu;
    if (ndt) {
        cnt[0] = cnt[1] = cnt[2] = 0;
        if (nd)
            cnt[ld[0]]++;
        if (nt)
            cnt[lt[0]]++;
        for (i = 0; i < nu; i++)
            cnt[lu[i]]++;
        for (i = 0; i < nt; i++)
            cnt[lt[i]]++;
        ed = fxlens_exp(fxlens_bound(t, cnt), 0xffffu, nd ? FXLENS_FXW_F_MAX : FXLENS_E_TOP);
        for (i = 0; i < lp->nts; i++) {
            k = lp->ts[i];
            if (k == FXLENS_TACC) {
                cnt[0] = cnt[1] = cnt[2] = 0;
                if (nt)
                    cnt[lt[0]]++;
                for (l = 0; l < nu; l++)
                    cnt[lu[l]]++;
                ed = fxlens_min(ed, fxlens_exp(fxlens_bound(t, cnt), 0x7fffu, FXLENS_E_TOP));
            } else {
                ed = fxlens_min(ed, fxlens_exp(fxlens_bound1(t, k, FXLENS_NONE), 0x7fffu, FXLENS_E_TOP));
            }
            ed = fxlens_min(ed, lp->e[k]);
        }
        if (nd) {
            lp->f[ld[0]] = ed;
            lp->e[ld[0]] = ed;
        }
        lp->e[FXLENS_DACC] = ed;
    }
    for (i = 1; i < nd; i++)
        lp->f[ld[i]] = lp->e[ld[i]] = fxlens_exp(fxlens_bound1(t, ld[i], FXLENS_NONE), 0xffffu, FXLENS_FXW_F_MAX);
    em = 0;
    if (nm) {
        /* M holds all the levels at 2^em below 65536, each FXU into it adds at most 32767, no gain up */
        cnt[0] = cnt[1] = cnt[2] = 1;
        em = fxlens_exp(fxlens_bound(t, cnt), t->grid[lm[0]] == FXLENS_R ? 0xffffu - FXLENS_RING_SLACK : 0xffffu,
                        FXLENS_E_M_MAX);
        if (ndt) {
            cnt[0] = cnt[1] = cnt[2] = 0;
            if (nd)
                cnt[ld[0]]++;
            if (nt)
                cnt[lt[0]]++;
            for (i = 0; i < nu; i++)
                cnt[lu[i]]++;
            for (i = 0; i < nt; i++)
                cnt[lt[i]]++;
            em = fxlens_min(em, fxlens_min(lp->e[FXLENS_DACC], fxlens_exp(fxlens_bound(t, cnt), 0x7fffu,
                                                                           FXLENS_E_M_MAX)));
        }
        for (i = 1; i < nd; i++)
            em = fxlens_min(em, fxlens_min(lp->e[ld[i]], fxlens_exp(fxlens_bound1(t, ld[i], FXLENS_NONE), 0x7fffu,
                                                                     FXLENS_E_M_MAX)));
        lp->m_lev = lm[0];
        lp->f[lm[0]] = lp->e[lm[0]] = lp->em = em;
    }
    for (i = 0; i < nu && rc == FXLENS_OK; i++)
        rc = fxlens_gain_of(lp->e[lu[i]] - lp->e[FXLENS_TACC], &lp->up_t[lu[i]]);
    for (i = 0; i < lp->nts && rc == FXLENS_OK; i++)
        rc = fxlens_gain_of(lp->e[lp->ts[i]] - lp->e[FXLENS_DACC], &lp->up_d[lp->ts[i]]);
    if (ndt && rc == FXLENS_OK)
        rc = fxlens_gain_of(lp->e[FXLENS_DACC] - em, &lp->up_m[FXLENS_DACC]);
    for (i = 1; i < nd && rc == FXLENS_OK; i++)
        rc = fxlens_gain_of(lp->e[ld[i]] - em, &lp->up_m[ld[i]]);
    return rc;
}

/* ---- `lensl`'s working memory and requests ---- */
#define FXLENS_LL_D (3u * FXBH_D_STRIDE)
#define FXLENS_LL_T (3u * FXBH_T_STRIDE)
#define FXLENS_LL_U (3u * FXBH_U_STRIDE)
#define FXLENS_NO_AREA 0xffffffffu
#define FXLENS_RING_COL_BYTES (2u * FXBH_M_ROWS * 64u)

typedef struct {
    u32 d[FXLENS_LEVELS_MAX], t[FXLENS_LEVELS_MAX], u[FXLENS_LEVELS_MAX];   /* offsets (FXLENS_NO_AREA - none) */
    u32 zt, tacc, zd, dacc;                 /* zeros and the sum of T, of D, when no level holds it */
    u32 rcol;                               /* FXO's two column buffers (a level R) */
    u32 bytes;
} fxlens_lay;

static inline void fxlens_layout(const fxlens_tab *t, const fxlens_layer *lp, fxlens_lay *a)
{
    u32 l, at = 0, nu = 0;

    for (l = 0; l < FXLENS_LEVELS_MAX; l++)
        a->d[l] = a->t[l] = a->u[l] = FXLENS_NO_AREA;
    a->zt = a->tacc = a->zd = a->dacc = a->rcol = FXLENS_NO_AREA;
    for (l = 0; l < t->nl; l++) {
        if (t->grid[l] == FXLENS_M || t->grid[l] == FXLENS_R)
            continue;                       /* the level on M lives in M */
        a->d[l] = at;
        at += FXLENS_LL_D;
        if (t->grid[l] != FXLENS_D) {
            a->t[l] = at;
            at += FXLENS_LL_T;
        }
        if (t->grid[l] == FXLENS_U) {
            a->u[l] = at;
            at += FXLENS_LL_U;
            nu++;
        }
    }
    if (nu && lp->t_acc == FXLENS_NONE) {
        a->zt = at;
        a->tacc = at + FXLENS_LL_T;
        at += 2u * FXLENS_LL_T;
    }
    if (lp->nts && lp->d_acc == FXLENS_NONE) {
        a->zd = at;
        a->dacc = at + FXLENS_LL_D;
        at += 2u * FXLENS_LL_D;
    }
    if (lp->m_lev != FXLENS_NONE && t->grid[lp->m_lev] == FXLENS_R) {
        a->rcol = at;
        at += FXLENS_RING_COL_BYTES;
    }
    a->bytes = at;
}

#define FXLENS_F1_MAX 16u                   /* the requests of Bloom's and Halation's programs, FXGM and FXA a `lensl`
                                               makes, at most */
enum { FXLENS_FXGM = 3, FXLENS_FXA = 4, FXLENS_FXO = 5 };  /* ll's programs past omk_fxbh.h's FXD, FXG, FXU */
#define FXLENS_FXO_BYTES 256u               /* plane, pitch, rows, vectors, col0, col1, dmax, taps, cnt[16], taps[40]:
                                               0x1600..0x1700, the image's parameter window */
#define FXLENS_FXO_WORDS (FXLENS_FXO_BYTES / 4u)
#define FXLENS_FXGM_BYTES 104u              /* FXG's block (FXBH_FXG) on one plane of M */
#define FXLENS_FXA_BYTES 68u                /* planes, rows, vectors, pitch, shift, a[4], b[4], o[4] */
#define FXLENS_FXW_DROWS 244u               /* rows of D a request of FXW: the frame in one (22 ms next to the live view) */

typedef struct {
    fxlens_layer lp;
    fxlens_lay lay;
    u32 m0, m, geo, outs[3];                /* FXW's: M0 (Mk written in place), M, the height's block, the levels' D
                                               (fxlens_layer's dl) */
    u32 fxw;                                /* FXW's requests (the first in mode M with a level on M) */
    u32 zeros, zoff[2], zbytes[2];          /* the areas the caller writes with zeros before the requests (bus) */
    u32 m_written;                          /* 1 - M written (from M0 by the first FXU), 0 - no level: M0 = Mk alone */
    u32 n;                                  /* the requests of Bloom's programs after FXW */
    u8 prog[FXLENS_F1_MAX];                 /* FXBH_FXD.., FXLENS_FXGM, FXLENS_FXA */
    u32 bytes[FXLENS_F1_MAX];
    u32 w[FXLENS_F1_MAX][FXBH_WORDS];
} fxlens_ll;

/* One request of Bloom's programs: built by omk_fxbh.h into tmp (its first row), kept in ll */
static inline void fxlens_keep(fxlens_ll *ll, fxbh_reqs *tmp)
{
    u32 i, k = ll->n;

    if (k >= FXLENS_F1_MAX) {
        tmp->n = 0;
        return;
    }
    ll->prog[k] = tmp->prog[0];
    ll->bytes[k] = tmp->bytes[0];
    for (i = 0; i < FXBH_WORDS; i++)
        ll->w[k][i] = tmp->w[0][i];
    ll->n++;
    tmp->n = 0;
}

static inline void fxlens_planes(u32 *p, u32 base, u32 stride)
{
    p[0] = base;
    p[1] = base + stride;
    p[2] = base + 2u * stride;
    p[3] = base + 2u * stride;
}

/* The planes of a grid of 3 (R, G, B) as the 4 inputs R, G, G, B */
static inline void fxlens_g4(u32 *p, u32 base, u32 stride)
{
    p[0] = base;
    p[1] = base + stride;
    p[2] = base + stride;
    p[3] = base + 2u * stride;
}

/* `lensl`'s plan and requests: m0, m the planes p00 of M0 and M, scratch the working memory (fxlens_layout's bytes), geo
 * the height's block; tmp - a block of omk_fxbh.h for one request at a time */
static inline int fxlens_lensl(const fxlens_tab *t, const fxlens_shot *s, u32 m0, u32 m, u32 scratch, u32 geo,
                               fxlens_ll *ll, fxbh_reqs *tmp)
{
    static const u32 gp[3] = {FXBH_D_PITCH, FXBH_T_PITCH, FXBH_U_PITCH};
    u32 l, i, k, in[4], out[4], src[4], g[4], tin[4], tacc[4], din[4], dacc[4], ml[4], mi[4], gs, gpch, *w;
    const fxlens_layer *lp = &ll->lp;
    int rc;

    if (((m0 | m | scratch | geo) & 63u))
        return FXLENS_E_ADDR;
    rc = fxlens_layer_plan(t, s, &ll->lp);
    if (rc)
        return rc;
    fxlens_layout(t, lp, &ll->lay);
    ll->m0 = m0;
    ll->m = m;
    ll->geo = geo;
    for (l = 0; l < FXLENS_LEVELS_MAX; l++)
        ll->outs[l] = l < lp->ndl ? scratch + ll->lay.d[lp->dl[l]] : 0;
    ll->fxw = (FXBH_D_H + 1u + FXLENS_FXW_DROWS - 1u) / FXLENS_FXW_DROWS + (lp->m_lev != FXLENS_NONE);
    ll->zeros = 0;
    ll->m_written = t->nl != 0;
    ll->n = 0;
    tmp->n = 0;
    if (!t->nl)
        return FXLENS_OK;
    for (k = 0; k < 4; k++) {
        mi[k] = m0 + k * FXBH_M_STRIDE;
        out[k] = m + k * FXBH_M_STRIDE;
    }
    ml[0] = out[0], ml[1] = out[2], ml[2] = out[2], ml[3] = out[3];   /* the level on M by the target's planes */
    if (lp->m_lev != FXLENS_NONE && t->passes[lp->m_lev])
        for (k = 0; k < 4; k++) {
            if (k == 1)
                continue;                   /* G is p10's */
            fxbh_fxg(tmp, &out[k], 1, FXBH_M_PITCH, FXBH_M_ROWS, FXBH_M_VEC, 31, t->passes[lp->m_lev], t->gw[lp->m_lev]);
            tmp->w[0][7] = 32;              /* all the last vector's cells: the mask by hand (1 << 32) */
            tmp->w[0][8] = 0xffffffffu;
            tmp->prog[0] = FXLENS_FXGM;
            fxlens_keep(ll, tmp);
        }
    if (lp->m_lev != FXLENS_NONE && t->grid[lp->m_lev] == FXLENS_R)
        for (k = 0; k < 4; k++) {
            if (k == 1)
                continue;
            if (ll->n >= FXLENS_F1_MAX)
                return FXLENS_E_LEVEL;
            i = ll->n++;                    /* the block by fxlens_fxo_words from these two words */
            ll->prog[i] = FXLENS_FXO;
            ll->bytes[i] = FXLENS_FXO_BYTES;
            ll->w[i][0] = out[k];
            ll->w[i][1] = scratch + ll->lay.rcol;
        }
    for (l = 0; l < t->nl; l++) {
        if (t->grid[l] == FXLENS_M || t->grid[l] == FXLENS_R)
            continue;
        if (t->grid[l] != FXLENS_D) {
            fxlens_g4(in, scratch + ll->lay.d[l], FXBH_D_STRIDE);
            fxbh_fxd(tmp, in, FXBH_D_PITCH, FXBH_T_H, FXBH_D_VEC, FXBH_T_VEC, scratch + ll->lay.t[l], FXBH_T_STRIDE,
                     FXBH_T_PITCH, FXBH_T_ROWS, 0, lp->fd_t[l] | FXBH_FXD_ROUND);
            fxlens_keep(ll, tmp);
        }
        if (t->grid[l] == FXLENS_U) {
            fxlens_g4(in, scratch + ll->lay.t[l], FXBH_T_STRIDE);
            fxbh_fxd(tmp, in, FXBH_T_PITCH, FXBH_U_H, FXBH_T_VEC, FXBH_U_VEC, scratch + ll->lay.u[l], FXBH_U_STRIDE,
                     FXBH_U_PITCH, FXBH_U_H, 0, lp->fd_u[l] | FXBH_FXD_ROUND);
            fxlens_keep(ll, tmp);
        }
    }
    for (l = 0; l < t->nl; l++) {
        if (!t->passes[l] || t->grid[l] == FXLENS_M || t->grid[l] == FXLENS_R)
            continue;
        gs = t->grid[l] == FXLENS_D ? ll->lay.d[l] : t->grid[l] == FXLENS_T ? ll->lay.t[l] : ll->lay.u[l];
        gpch = gp[t->grid[l]];
        k = t->grid[l] == FXLENS_D ? FXBH_D_STRIDE : t->grid[l] == FXLENS_T ? FXBH_T_STRIDE : FXBH_U_STRIDE;
        fxlens_planes(in, scratch + gs, k);
        if (t->grid[l] == FXLENS_D)
            fxbh_fxg(tmp, in, 3, gpch, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, t->passes[l], t->gw[l]);
        else if (t->grid[l] == FXLENS_T)
            fxbh_fxg(tmp, in, 3, gpch, FXBH_T_H, FXBH_T_VEC, FXBH_T_LAST, t->passes[l], t->gw[l]);
        else
            fxbh_fxg(tmp, in, 3, gpch, FXBH_U_H, FXBH_U_VEC, FXBH_U_LAST, t->passes[l], t->gw[l]);
        fxlens_keep(ll, tmp);
    }
    /* U -> T's sum (a level T, else zeros), T's sum and the other levels T -> D's sum (a level D, else zeros) */
    tacc[0] = tacc[1] = tacc[2] = 0;
    if (lp->t_acc != FXLENS_NONE)
        fxlens_planes(tacc, scratch + ll->lay.t[lp->t_acc], FXBH_T_STRIDE);
    for (l = 0, i = 0; l < t->nl; l++) {
        if (t->grid[l] != FXLENS_U)
            continue;
        if (!i++) {
            if (lp->t_acc != FXLENS_NONE) {
                tin[0] = tacc[0], tin[1] = tacc[1], tin[2] = tacc[2];
            } else {
                fxlens_planes(tin, scratch + ll->lay.zt, FXBH_T_STRIDE);
                fxlens_planes(tacc, scratch + ll->lay.tacc, FXBH_T_STRIDE);
                ll->zoff[ll->zeros] = scratch + ll->lay.zt;
                ll->zbytes[ll->zeros++] = FXLENS_LL_T;
            }
        }
        fxlens_planes(src, scratch + ll->lay.u[l], FXBH_U_STRIDE);
        g[0] = g[1] = g[2] = lp->up_t[l].g;
        fxbh_fxu(tmp, tin, tacc, src, 3, g, lp->up_t[l].sh, FXBH_U_PITCH, FXBH_U_H, FXBH_U_VEC, FXBH_U_LAST, FXBH_T_VEC,
                 FXBH_T_PITCH, 0, 0);
        fxlens_keep(ll, tmp);
        tin[0] = tacc[0], tin[1] = tacc[1], tin[2] = tacc[2];
    }
    dacc[0] = dacc[1] = dacc[2] = 0;
    if (lp->d_acc != FXLENS_NONE)
        fxlens_planes(dacc, scratch + ll->lay.d[lp->d_acc], FXBH_D_STRIDE);
    for (i = 0; i < lp->nts; i++) {
        if (!i) {
            if (lp->d_acc != FXLENS_NONE) {
                din[0] = dacc[0], din[1] = dacc[1], din[2] = dacc[2];
            } else {
                fxlens_planes(din, scratch + ll->lay.zd, FXBH_D_STRIDE);
                fxlens_planes(dacc, scratch + ll->lay.dacc, FXBH_D_STRIDE);
                ll->zoff[ll->zeros] = scratch + ll->lay.zd;
                ll->zbytes[ll->zeros++] = FXLENS_LL_D;
            }
        }
        k = lp->ts[i];
        if (k == FXLENS_TACC) {
            src[0] = tacc[0], src[1] = tacc[1], src[2] = tacc[2];
        } else {
            fxlens_planes(src, scratch + ll->lay.t[k], FXBH_T_STRIDE);
        }
        g[0] = g[1] = g[2] = lp->up_d[k].g;
        fxbh_fxu(tmp, din, dacc, src, 3, g, lp->up_d[k].sh, FXBH_T_PITCH, FXBH_T_H, FXBH_T_VEC, FXBH_T_LAST,
                 FXBH_D_VEC - 1u, FXBH_D_PITCH, 0, 0);
        fxlens_keep(ll, tmp);
        din[0] = dacc[0], din[1] = dacc[1], din[2] = dacc[2];
    }
    if (lp->ndl) {
        for (k = 0; k < 4; k++)
            g[k] = lp->up_m[FXLENS_DACC].g;
        src[0] = dacc[0], src[1] = dacc[1], src[2] = dacc[1], src[3] = dacc[2];
        fxbh_fxu(tmp, lp->m_lev != FXLENS_NONE ? ml : mi, out, src, 4, g, lp->up_m[FXLENS_DACC].sh, FXBH_D_PITCH,
                 FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, FXBH_M_VEC, FXBH_M_PITCH, 0, 0);
        fxlens_keep(ll, tmp);
    }
    for (l = 0, i = 0; l < t->nl; l++) {
        if (t->grid[l] != FXLENS_D || !i++)
            continue;                       /* the first level D is D's sum */
        fxlens_g4(src, scratch + ll->lay.d[l], FXBH_D_STRIDE);
        for (k = 0; k < 4; k++)
            g[k] = lp->up_m[l].g;
        fxbh_fxu(tmp, out, out, src, 4, g, lp->up_m[l].sh, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST,
                 FXBH_M_VEC, FXBH_M_PITCH, 0, 0);
        fxlens_keep(ll, tmp);
    }
    if (lp->m_lev != FXLENS_NONE) {
        if (ll->n >= FXLENS_F1_MAX)
            return FXLENS_E_LEVEL;
        k = ll->n++;
        ll->prog[k] = FXLENS_FXA;
        ll->bytes[k] = FXLENS_FXA_BYTES;
        w = ll->w[k];
        for (i = 0; i < FXBH_WORDS; i++)
            w[i] = 0;
        w[0] = 4;
        w[1] = FXBH_M_ROWS;
        w[2] = FXBH_M_VEC;
        w[3] = FXBH_M_PITCH;
        w[4] = lp->em;
        for (i = 0; i < 4; i++) {
            w[5 + i] = mi[i];
            w[9 + i] = lp->ndl ? out[i] : ml[i];
            w[13 + i] = out[i];
        }
    }
    return FXLENS_OK;
}

/* FXW's block (fxw_words, FXLENS_FXW_WORDS u32): the rows of D d0 .. d0 + d_rows - 1 (the copy row 243 only with 242).
 * Mode M (mode_m 1, `levels` FXLENS_FXW_LEVELS_M): the level on M's source per cell into M (out0: its plane p00's row
 * 4 d0), M0 not written, no copy row; the function q 0 the level's W T, the shifts 14 - em (R, B), 15 - em (G) */
#define FXLENS_FXW_LEVELS_M 4u
#define FXLENS_FXW_PAR_LOCAL 0x1000u
#define FXLENS_FXW_BYTES 1416u
#define FXLENS_FXW_WORDS (FXLENS_FXW_BYTES / 4u)
#define FXLENS_FXW_PWL 0x108u               /* the tables: [s 16][function 12][y, dy, ddy], 72 bytes a row s */
#define FXLENS_FXW_PWL_ROW 72u

static inline void fxlens_put16(u32 *w, u32 at, u32 v)
{
    u32 i = at >> 1;

    if (i & 1u)
        w[i >> 1] = (w[i >> 1] & 0xffffu) | (v & 0xffffu) << 16;
    else
        w[i >> 1] = (w[i >> 1] & 0xffff0000u) | (v & 0xffffu);
}

static inline int fxlens_fxw_words_m(const fxlens_ll *ll, const fxlens_tab *t, u32 d0, u32 d_rows, u32 mode_m, u32 *w)
{
    static const u8 slot_plane[3] = {0, 1, 3};
    const fxlens_layer *lp = &ll->lp;
    u32 i, v, s, slot, q, c, at, f, nl = lp->ndl;

    if (lp->ch[1] != lp->ch[2] || (mode_m && lp->m_lev == FXLENS_NONE))
        return FXLENS_E_LEVEL;
    if (d0 > FXBH_D_H - 1u || d_rows < 1u || d0 + d_rows > FXBH_D_H + (mode_m ? 0u : 1u))
        return FXLENS_E_ADDR;
    for (i = 0; i < FXLENS_FXW_WORDS; i++)
        w[i] = 0;
    w[0] = ll->m0;
    w[1] = FXBH_M_PITCH;
    w[2] = FXBH_M_STRIDE;
    w[3] = d0;
    w[4] = d_rows;
    w[5] = FXBH_D_H - 1u;
    w[6] = mode_m ? FXLENS_FXW_LEVELS_M : nl;
    w[7] = FXBH_D_PITCH;
    w[8] = FXBH_D_STRIDE;
    for (i = 0; i < 3; i++)
        w[9 + i] = mode_m ? (i ? 0u : ll->m + 4u * d0 * FXBH_M_PITCH) : i < nl ? ll->outs[i] + d0 * FXBH_D_PITCH : 0;
    w[12] = ll->geo + FXLENS_GEO_X2C;
    for (i = 0; i < 4; i++)
        w[13 + i] = lp->bq[i];
    for (i = 0; i < 3; i++) {
        f = i < nl ? lp->f[lp->dl[i]] : FXLENS_FXW_F_MAX;
        w[17 + i] = mode_m ? (i ? 4u : 14u - lp->em) : 4u - f;
        w[20 + i] = mode_m ? (i ? 5u : 15u - lp->em) : 5u - f;
    }
    for (i = 0; i < 4; i++)
        w[23 + i] = lp->capq[i];
    for (v = 0; v < FXLENS_CELL_V; v++)
        fxlens_put16(w, 0x6cu + 2u * v, fxlens_x2min(v, 0, 0));
    for (i = 0; i < 17; i++) {
        s = i < 15u ? i : 15u;
        fxlens_put16(w, 0xc0u + 2u * i, FXLENS_FXW_PAR_LOCAL + FXLENS_FXW_PWL + FXLENS_FXW_PWL_ROW * s);
        fxlens_put16(w, 0xe4u + 2u * i, 4096u * s);
    }
    for (s = 0; s < FXLENS_SEGS; s++)
        for (slot = 0; slot < 3; slot++) {
            c = lp->ch[slot_plane[slot]];
            for (q = 0; q < 4; q++) {
                at = FXLENS_FXW_PWL + FXLENS_FXW_PWL_ROW * s + 6u * (4u * slot + q);
                for (i = 0; i < 3; i++)
                    fxlens_put16(w, at + 2u * i, mode_m ? (q == 0 ? (u16)t->wt[c][lp->m_lev][s][i] : 0u) :
                                 q == 0 ? (u16)t->keep[c][s][i] : q <= nl ? (u16)t->wt[c][lp->dl[q - 1u]][s][i] : 0u);
            }
        }
    return FXLENS_OK;
}

static inline int fxlens_fxw_words(const fxlens_ll *ll, const fxlens_tab *t, u32 d0, u32 d_rows, u32 *w)
{
    return fxlens_fxw_words_m(ll, t, d0, d_rows, 0, w);
}

/* FXO's block (FXLENS_FXO_WORDS u32) for a request of ll (prog FXLENS_FXO: its words 0 and 1 the plane and the column
 * buffers): the head, cnt[d] the taps of each d, the taps (dy + 15) | w << 16 in their order, zeros */
static inline void fxlens_fxo_words(const fxlens_tab *t, const u32 *req, u32 *w)
{
    u32 i;

    for (i = 0; i < FXLENS_FXO_WORDS; i++)
        w[i] = 0;
    w[0] = req[0];
    w[1] = FXBH_M_PITCH;
    w[2] = FXBH_M_ROWS;
    w[3] = FXBH_M_VEC;
    w[4] = req[1];
    w[5] = req[1] + FXBH_M_ROWS * 64u;
    w[6] = t->ring_dmax;
    w[7] = t->ring_n;
    for (i = 0; i < t->ring_n; i++) {
        w[8 + t->ring_d[i]]++;
        w[24 + i] = (u32)(t->ring_dy[i] + 15) | (u32)t->ring_w[i] << 16;
    }
}

/* `lensl`'s FXW request j (0 .. ll->fxw - 1) into w: the rows of D it covers (first, rows: the result's rows), the mode M
 * first with a level on M */
static inline int fxlens_fxw_req(const fxlens_ll *ll, const fxlens_tab *t, u32 j, u32 *w, u32 *first, u32 *rows)
{
    u32 d0, n;

    if (ll->lp.m_lev != FXLENS_NONE) {
        if (j == 0) {
            *first = 0;
            *rows = FXBH_D_H;
            return fxlens_fxw_words_m(ll, t, 0, FXBH_D_H, 1, w);
        }
        j--;
    }
    d0 = j * FXLENS_FXW_DROWS;
    n = FXBH_D_H + 1u - d0 < FXLENS_FXW_DROWS ? FXBH_D_H + 1u - d0 : FXLENS_FXW_DROWS;
    *first = d0;
    *rows = (d0 + n > FXBH_D_H ? FXBH_D_H : d0 + n) - d0;
    return fxlens_fxw_words_m(ll, t, d0, n, 0, w);
}

/* ---- `lensk`: the bands, the blocks of FXH and FXL ---- */
#define FXLENS_BANDS 5u                     /* FXL's bands of the frame (the working memory: 8.6 MB) */
#define FXLENS_BANDS_MAX 16u
#define FXLENS_FXH_ROWS 865u                /* pairs a request of FXH at most (45 ms next to the live view) */
#define FXLENS_FXH_PAR_LOCAL 0x1600u
#define FXLENS_FXH_BYTES 56u
#define FXLENS_FXL_PAR_LOCAL 0x1000u
#define FXLENS_FXL_BYTES 1524u
#define FXLENS_FXL_WORDS (FXLENS_FXL_BYTES / 4u)
#define FXLENS_FXL_REC 0x2cu                /* a colour of a row dy: taps [dx][5], b8 [dx], the tables' offset, 0 */
#define FXLENS_FXL_X2MIN 0x6cu              /* u16 X^2min [dx][82] */
#define FXLENS_FXL_PWL 0x1b4u               /* u16 [plane][17 pieces][8] */
#define FXLENS_FXL_PWL_DY 544u              /* a colour of a row: 2 planes of 17 x 16 bytes */

typedef struct {
    s32 ca[2][3];                           /* R and B: E, Cx, Cy */
    u32 c8[4];                              /* the ceilings Q3 (8 codes), 0xffff - none */
    u32 b8[4];                              /* the planes' black Q3 */
    u32 white, ch[4];
} fxlens_lk;

static inline int fxlens_kernel(const fxlens_tab *t, const fxlens_shot *s, fxlens_lk *k)
{
    u32 cap[4], p, i;

    if (!fxlens_shot_ok(s))
        return FXLENS_E_SHOT;
    for (i = 0; i < 3; i++) {
        k->ca[0][i] = t->ca[0][i];
        k->ca[1][i] = t->ca[1][i];
    }
    i = fxlens_caps(s, cap);
    for (p = 0; p < 4; p++) {
        k->c8[p] = i ? 2u * (s->black_q[p] + cap[p]) : 0xffffu;
        k->b8[p] = 2u * s->black_q[p];
        k->ch[p] = t->mono ? 1u : p == 0 ? 0u : p == 3 ? 2u : 1u;
    }
    k->white = s->white;
    return FXLENS_OK;
}

/* Band b of nb: its first pair and pairs (a multiple of 4, as even as can be) */
static inline u32 fxlens_band(u32 nb, u32 b, u32 *i0)
{
    u32 q = (FXLENS_PAIR1 - FXLENS_PAIR0) / 4u, base = q / nb, extra = q % nb, i;

    *i0 = FXLENS_PAIR0;
    for (i = 0; i < b; i++)
        *i0 += 4u * (base + (i < extra));
    return b < nb ? 4u * (base + (b < extra)) : 0;
}

/* The working memory of nb bands: the largest band and its 4 rows above and below */
static inline u32 fxlens_lensk_bytes(u32 nb)
{
    u32 q = (FXLENS_PAIR1 - FXLENS_PAIR0) / 4u;

    return (4u * ((q + nb - 1u) / nb) + 2u * FXLENS_LAY_PAD) * FXLENS_LAY_ROW;
}

/* The fewest bands (FXLENS_BANDS at least) whose working memory fits in room bytes; 0 - none */
static inline u32 fxlens_bands_for(u32 room)
{
    u32 nb;

    for (nb = FXLENS_BANDS; nb <= FXLENS_BANDS_MAX; nb++)
        if (fxlens_lensk_bytes(nb) <= room)
            return nb;
    return 0;
}

/* The longest run of [a, a + len) not across a bank of `bank` bytes (a power of 2): its offset from a, its bytes */
static inline u32 fxlens_room(u32 a, u32 len, u32 bank, u32 *off)
{
    u32 cut = (a | (bank - 1u)) + 1u - a;   /* the bytes up to the next bank */

    *off = 0;
    if (!len || cut >= len)
        return len;
    if (len - cut > cut) {
        *off = cut;
        return len - cut;
    }
    return cut;
}

/* Where n bytes go in [a, a + len) not across a bank: the offset from a, 0 when none fits (across: logged) */
static inline u32 fxlens_place(u32 a, u32 len, u32 bank, u32 n)
{
    u32 cut = (a | (bank - 1u)) + 1u - a;

    if (cut >= n || cut >= len)
        return 0;
    return len - cut >= n ? cut : 0;
}

/* FXH's block: rows pairs from pair i0 into the working memory lay (its row 0 the pair i0) */
static inline void fxlens_fxh_words(const fxlens_lk *k, u32 raw, u32 lay, u32 i0, u32 rows, u32 *w)
{
    u32 i;

    w[0] = raw;
    w[1] = FXLENS_RAW_PITCH;
    w[2] = lay;
    w[3] = FXLENS_LAY_ROW;
    w[4] = i0;
    w[5] = rows;
    for (i = 0; i < 3; i++) {
        w[6 + i] = (u32)k->ca[0][i];
        w[9 + i] = (u32)k->ca[1][i];
    }
    w[12] = (k->c8[0] & 0xffffu) | (k->c8[1] & 0xffffu) << 16;
    w[13] = (k->c8[2] & 0xffffu) | (k->c8[3] & 0xffffu) << 16;
}

/* FXL's block: lay the working memory's row of the pair i0 - 4, dst the copy's row 2 i0, the ribbons rib0 .. + ribs */
static inline int fxlens_fxl_words(const fxlens_lk *k, const fxlens_tab *t, u32 lay, u32 dst, u32 i0, u32 rows, u32 rib0,
                                   u32 ribs, u32 geo, u32 *w)
{
    u32 i, dy, dx, p, c, s, q, at, v;

    if (rows < 4u || (rows & 3u) || i0 < FXLENS_PAIR0 || i0 + rows > FXLENS_PAIR1 || ribs < 1u ||
        rib0 + ribs > FXLENS_RIBBONS)
        return FXLENS_E_ADDR;
    for (i = 0; i < FXLENS_FXL_WORDS; i++)
        w[i] = 0;
    w[0] = lay;
    w[1] = FXLENS_LAY_ROW;
    w[2] = FXLENS_LAY_PLANE;
    w[3] = dst;
    w[4] = FXLENS_RAW_PITCH;
    w[5] = i0;
    w[6] = rows;
    w[7] = rib0;
    w[8] = ribs;
    w[9] = k->white;
    w[10] = geo + FXLENS_GEO_X2S;
    for (dy = 0; dy < 2; dy++) {
        at = FXLENS_FXL_REC + 32u * dy;
        for (dx = 0; dx < 2; dx++) {
            c = k->ch[2u * dy + dx];
            for (i = 0; i < 5; i++)
                fxlens_put16(w, at + 2u * (5u * dx + i), t->taps[c][i]);
            fxlens_put16(w, at + 20u + 2u * dx, k->b8[2u * dy + dx]);
        }
        w[(at + 24u) / 4u] = dy * FXLENS_FXL_PWL_DY * 256u;
    }
    for (dx = 0; dx < 2; dx++)
        for (v = 0; v < FXLENS_SUB_V; v++)
            fxlens_put16(w, FXLENS_FXL_X2MIN + 2u * (FXLENS_SUB_V * dx + v), fxlens_x2min(v, 1, dx));
    for (p = 0; p < 4; p++) {
        c = k->ch[p];
        for (s = 0; s < FXLENS_NODES; s++) {
            q = s < 15u ? s : 15u;
            at = FXLENS_FXL_PWL + 272u * p + 16u * s;
            for (i = 0; i < 3; i++) {
                fxlens_put16(w, at + 2u * i, (u16)t->m[c][q][i]);
                fxlens_put16(w, at + 6u + 2u * i, (u16)t->keep[c][q][i]);
            }
            fxlens_put16(w, at + 12u, 4096u * q);
            fxlens_put16(w, at + 14u, q < 15u ? 4096u * (q + 1u) : 0xffffu);
        }
    }
    return FXLENS_OK;
}

/* ---- A record without a kernel (FXB), the time of `lensl` by its plan ---- */

/* 1 - the record keeps no light in its kernel (keep 0 at every height and channel): FXL then writes the planes' black
 * in the area's points and the RAW outside them, whatever FXH laid - FXB writes the same without FXH and FXL */
static inline u32 fxlens_nocore(const fxlens_tab *t)
{
    u32 c, s, i;

    for (c = 0; c < 3; c++)
        for (s = 0; s < FXLENS_SEGS; s++)
            for (i = 0; i < 3; i++)
                if (t->keep[c][s][i])
                    return 0;
    return 1;
}

#define FXLENS_FXB_BYTES 128u               /* src, dst, step, rows - 1, parity, j0, j1, vectors, groups [2][4], masks
                                               [2][8] */
#define FXLENS_FXB_WORDS (FXLENS_FXB_BYTES / 4u)
#define FXLENS_FXB_MS (31u | 59u << 16)     /* `lensk` by FXB and FXC (the PC's model, ms: fast | live << 16) */

/* The byte of pixel x (even) in a row: 10 pixels of 12 bits to 16 bytes */
static inline u32 fxlens_px_byte(u32 x)
{
    return 16u * (x / 10u) + 3u * (x % 10u) / 2u;
}

/* FXB's block: rows n from row y (src, dst the RAW's and the copy's row 0); in the area's columns x0 .. x0 + w - 1 the
 * planes' black as FXL makes it with keep 0 (rnd_even(b8 / 8), at most white), the rest of the row the RAW. A row's
 * 32-byte vectors j0 .. j1 hold the area: between them the black group twice, at them the mask (0xff - the RAW's byte) */
static inline void fxlens_fxb_words(const fxlens_lk *k, u32 src, u32 dst, u32 pitch, u32 y, u32 n, u32 x0, u32 w,
                                    u32 *o)
{
    u32 s0 = fxlens_px_byte(x0), s1 = fxlens_px_byte(x0 + w), q, i, v, b, at;

    for (i = 0; i < FXLENS_FXB_WORDS; i++)
        o[i] = 0;
    o[0] = src + y * pitch;
    o[1] = dst + y * pitch;
    o[2] = pitch;
    o[3] = n - 1u;
    o[4] = y & 1u;
    o[5] = s0 / 32u;
    o[6] = (s1 - 1u) / 32u;
    o[7] = pitch / 32u;
    for (q = 0; q < 2; q++)
        for (i = 0; i < 10; i++) {
            b = k->b8[2u * q + (i & 1u)];
            v = (b >> 3) + ((b & 7u) > 4u || ((b & 7u) == 4u && (b >> 3 & 1u)));
            v = v < k->white ? v : k->white;
            at = 12u * i;
            o[8u + 4u * q + at / 32u] |= v << (at % 32u);
            if (at % 32u > 20u)
                o[9u + 4u * q + at / 32u] |= v >> (32u - at % 32u);
        }
    for (q = 0; q < 2; q++)
        for (i = 0; i < 32u; i++) {
            at = 32u * o[5u + q] + i;
            if (at < s0 || at >= s1)
                o[16u + 8u * q + i / 4u] |= 0xffu << (8u * (i % 4u));
        }
}

/* `lensl`'s time on the PC's model of the engine (fastemu: upper, and next to the live view in *live), us, by the
 * requests fxlens_lensl makes for the record: FXW (by the levels it sums to D) and its mode M, FXGM or FXO on 3 planes
 * (FXO by its taps and rows), FXD, FXG by passes, FXU, FXA. The stage table's 56/77 ms is a record without M and R */
static inline u32 fxlens_lensl_us(const fxlens_tab *t, u32 *live)
{
    static const u32 fxw[4][2] = {{10826u, 12130u}, {13591u, 15345u}, {16355u, 18695u}, {18980u, 21906u}};
    static const u32 fxg[3][2] = {{3188u, 3577u}, {502u, 603u}, {130u, 159u}};   /* a pass on D, T, U */
    u32 l, g, p, nd = 0, nt = 0, nu = 0, nm = 0, ndl, up = 0, lv = 0, v;

    for (l = 0; l < t->nl; l++) {
        g = t->grid[l];
        p = t->passes[l];
        if (g == FXLENS_M || g == FXLENS_R) {
            nm = 1;
            v = g == FXLENS_M ? 15377u * p : 3860u + 384u * t->ring_n + 526u * t->ring_dmax;
            up += 3u * v;
            lv += 3u * (g == FXLENS_M ? 15867u * p : v + 1214u);
            continue;
        }
        nd += g == FXLENS_D;
        nt += g == FXLENS_T;
        nu += g == FXLENS_U;
        if (g != FXLENS_D) {
            up += 905u;
            lv += 1673u;
        }
        if (g == FXLENS_U) {
            up += 183u + 292u;              /* FXD to U, FXU back to T */
            lv += 375u + 652u;
        }
        if (g <= FXLENS_U) {
            up += fxg[g][0] * p;
            lv += fxg[g][1] * p;
        }
    }
    ndl = nd + nt + nu;
    v = (nt || nu ? 1u : 0u) + (nt > 1u ? nt - 1u : 0u);    /* FXU T to D */
    up += fxw[ndl][0] + 1347u * v;
    lv += fxw[ndl][1] + 2679u * v;
    v = (ndl ? 1u : 0u) + (nd > 1u ? nd - 1u : 0u);         /* FXU D to M */
    up += 13504u * v;
    lv += 20521u * v;
    if (nm) {
        up += 9885u + 14977u;               /* FXW's mode M, FXA */
        lv += 11054u + 17310u;
    }
    *live = lv;
    return up;
}

#endif
