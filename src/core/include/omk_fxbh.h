/* Bloom's and Halation's requests to the image engine in the phase `raw` - plain C, no firmware call, no floating point
 * and 32-bit arithmetic alone (no 64-bit type, no division wider than 32 bits), so that core and the host tests
 * (tests/host/test_fxbh.c) run it as it is and the PC's model of the layers computes the same words.
 *
 * A layer reads the small picture M (4 planes p00, p01, p10, p11 of the mosaic's 4 x 4 cell sums: 972 rows of 1312
 * cells, a row of 2624 bytes, a plane of 972 x 2624, as the cells' program lays them out) and adds its light to it. Three
 * programs of the engine do it, each one request:
 *   FXD  the source and the 4x reduction: per plane p, s = min(sat(min(x, C'p) - T'p) + E min(sat(x - K'p), Xp), 65535)
 *        (T' the threshold, C' the source's ceiling, K' the knee, X the excess above it, all in the plane's own units,
 *        the white balance and the plane's black included), then the mean of 4 x 4 cells scaled by 2^f -> the grid D
 *        (3 planes R, G, B: 244 rows of 384 cells, 328 x 243 with data). The same program reduces D to the grid T (64
 *        rows of 96 cells, 82 x 61 with data, the rows 61..63 copies of 60) and T to the grid U (16 rows of 32 cells,
 *        20 x 16 with data) with no threshold; truncating, or rounding half to even (FXBH_FXD_ROUND).
 *   FXG  the separable gaussian of 31 taps in place (weights w0..w15 Q15, w0 + 2 sum = 32768), `passes` times.
 *   FXU  the 4x bilinear enlargement, the gain g / 2^sh and the saturating addition to a target; a source of one vector
 *        (U) too; with `ring` (d Q16) the source is first sat0(A - (B d) >> 16) of two planes (Halation's ring).
 * Bloom - the sum of gaussians on the octaves of a pyramid, B = w0 G0(D) + w1 G1(T) + w2 G2(U), w0 = 1 - w1 - w2, from
 * the bottom up: FXD M -> D, FXD D -> T, FXD T -> U, FXG U, FXG T, FXG D, FXU U -> T (T += up(U) w2 / w1), FXU T -> D
 * (D += up(T) w1 / w0), FXU D -> M (M = M_in + up(D) gain w0 / 2^f): 9 requests; with w2 0 no U (6), with w1 0 no tail
 * (3). The kernel's size of D grows with the strength (sigma[strength]). Halation - a ring, the difference of two
 * gaussians of one source, the red plane p00 (the film's red layer takes the light back from its base first: red lamps
 * and neon give the strongest halo): FXD (in0 = in1 = in2 = p00 with p00's constants: slots R and G both the source of
 * p00, B none), FXG R (the inner sigma, ring permille of the outer), FXG G (the outer sigma), FXU D -> M with the ring
 * max(0, G - d R) and a gain per plane (the colour, the source taken into balanced light, the white balance taken off,
 * divided by 1 - d: the gain is the whole ring's): 4 requests, with depth 0 no ring (3). A request's parameters are the words fxbh_reqs.w, laid out as the programs read them (FXD 34 words, FXG
 * 26, FXU 29).
 *
 * Addresses are the engine's (bus addresses): m_in and m_out row 0 of the plane p00 of M (the others follow at
 * FXBH_M_STRIDE; m_out may be m_in - in place), scratch the stage's working memory (fxbh_scratch_bytes: D, then T, then
 * U), all 64-aligned.
 *
 * The integer formulas (rounding: half up unless said; bq_p the plane's black in quarter codes - a cell of M's black;
 * r4_p = 4 white - bq_p the plane's range in quarter codes; wb_p the plane's white balance Q7 - R, 128, 128, B):
 *   T4_p = (thr r4_p + 500) / 1000; T'p = bq_p + ceil(128 T4_p / wb_p)
 *   C'p = bq_p + round(16 cap r4_p / (125 wb_p))  (cap 0: 65535 - no ceiling)
 *   K'p = bq_p + round(128 (r4_p - 4 margin) / wb_p); Xp = round(512 margin / wb_p); T', C', K' at most 65535
 *   s_max = the largest source at M <= 4 white; scale(v) = the largest 0..3 with v 2^f <= 65535; the scales leave room
 *   for the levels' sums: f = scale(ceil(s_max 1000 / w0)), D_max = min(s_max 2^f, 65535), the tail's f_t =
 *   scale(ceil(D_max (w1 + w2) / w1)), U's f_u = scale(D_max 2^f_t); the reduction's Q and shift by its f
 *   the gaussian of sigma px on a grid of k px a cell (D 16, T 64, U 256): passes n = ceil(sigma^2 / (36 k^2)) (at most
 *   4), the pass's sigma^2 = sigma^2 / (n k^2) (at least 0.4 cell); the weights fxbh_gauss
 *   gains: g = round(num 2^sh / (den 2^f)) at the largest sh <= 15 with every g <= 32767 - U -> T w2 / w1 (f_u), T -> D
 *   w1 / w0 (f_t), D -> M gain w0 / 10^7 (f); Halation round(gain_eff col_c wb_r / 128) / (78125 wb_c) (= gain_eff/10^4
 *   col/10^3 wb_r/128 128/wb_c: the source R taken into balanced light, the addition into the plane's own), gain_eff =
 *   round(gain 1000 / (1000 - depth)); the ring's d = round(depth 65536 / 1000), its inner sigma round(ring sigma / 1000)
 *   Halation's colour on the black-and-white tables (core's choice): neutral, fxbh_mono */
#ifndef OMK_FXBH_H
#define OMK_FXBH_H

#include "omk_types.h"

/* A layer's settings, integers (core takes them from the INI): one type for both layers, 23 half-words; a layer does not
 * read the other's fields */
typedef struct {
    u16 thr, cap;                           /* permille of the range white - black, balanced light (cap 0: no ceiling) */
    u16 margin, e;                          /* the knee: range - margin (codes); the emission above it, 0..15 */
    u16 sigma[5];                           /* per strength 1..5, px of the frame: Bloom's level 0 (D), Halation's outer */
    u16 sigma1, sigma2;                     /* Bloom: the levels 1 (T) and 2 (U), px */
    u16 w1, w2;                             /* Bloom: the levels' weights, permille (w0 = 1000 - w1 - w2; w1 0: no tail,
                                               w2 0: no level 2) */
    u16 ring, depth;                        /* Halation: the inner sigma, permille of the outer; the ring's depth,
                                               permille (0: no ring, one gaussian) */
    u16 col[3];                             /* Halation: R, G, B, permille, in balanced linear light */
    u16 gain[5];                            /* the strength's gain for strengths 1..5, in 1/10000 */
} fxbh_set;

/* The still: the black of the planes p00 (R), p01 (Gr), p10 (Gb), p11 (B) in quarter codes of the RAW (the RAW's
 * descriptor's half-words at +240..246 as they are; 4 x the black in codes - the black of a cell of M), the white in
 * codes, the white balance's R and B gains, Q7 (128 = 1), as the RAW's descriptor holds them */
typedef struct {
    u32 black_q[4];
    u32 white, wb_r, wb_b;
} fxbh_shot;

/* The defaults, the scale of strengths v3 (even steps of the perceived effect in CIELAB over a set of night and day
 * scenes): Bloom - level 0's sigma grows mildly with the strength, a denser core (w0 450 permille); Halation - a ring of
 * one size (48 px: the film's base sets it, not the light), the source R with its ceiling at the white (cap 1000), a red
 * colour */
#define FXBH_BLOOM_V3 \
    {120, 350, 256, 4, {90, 100, 110, 122, 135}, 500, 1200, 350, 200, 0, 0, {0, 0, 0}, {1395, 3433, 5230, 7083, 8871}}
#define FXBH_HALATION_V3 \
    {600, 1000, 256, 8, {48, 48, 48, 48, 48}, 0, 0, 0, 0, 500, 700, {1000, 350, 150}, {82, 183, 286, 411, 562}}

enum { FXBH_FXD, FXBH_FXG, FXBH_FXU };      /* programs */
#define FXBH_REQS 9
#define FXBH_WORDS 34                       /* the most words of a request (FXD) */
typedef struct {
    u32 n;                                  /* requests, in order */
    u8 prog[FXBH_REQS];                     /* FXBH_FXD.. */
    u32 bytes[FXBH_REQS];                   /* the parameters' size */
    u32 w[FXBH_REQS][FXBH_WORDS];           /* the parameters (the rest of a row: 0) */
} fxbh_reqs;

/* A refusal: the settings out of the programs' limits (the request's words would be wrong or would saturate) */
enum {
    FXBH_OK = 0,
    FXBH_E_STRENGTH = -1,                   /* strength not 1..5 */
    FXBH_E_SHOT = -2,                       /* a black >= 4 white, white > 16383, a white balance not 64..2047 (Q7) */
    FXBH_E_LEVEL = -3,                      /* thr or cap above 1000 */
    FXBH_E_KNEE = -4,                       /* 4 margin >= a plane's r4, E > 15, X > 65535 or E X > 65535 */
    FXBH_E_SIGMA = -5,                      /* a pass's sigma below 0.4 cell, or more than 4 passes (D: 7..192 px, T:
                                               26..768, U: 103..3072) */
    FXBH_E_TAIL = -6,                       /* Bloom: w1 + w2 above 950 permille, or w2 with no w1 */
    FXBH_E_GAIN = -7,                       /* gain above 20000, a colour above 2000, a gain not in 15 bits even at sh 0,
                                               Halation's gain_eff col wb_r / 128 not in 32 bits */
    FXBH_E_ADDR = -8,                       /* an address not 64-aligned, the scratch over M, past 4 GB */
    FXBH_E_RING = -9                        /* Halation: depth above 950 permille, ring above 1000 */
};

static inline const char *fxbh_why(int code)
{
    static const char *const why[] = {"ok", "strength", "shot", "level", "knee", "sigma", "tail", "gain", "addr", "ring"};

    return code <= 0 && code >= FXBH_E_RING ? why[-code] : "?";
}

/* The layout: M (the cells' program's) and the grids D, T and U in the scratch */
#define FXBH_M_ROWS 972u
#define FXBH_M_VEC 41u                      /* vectors of 32 cells in a row of M */
#define FXBH_M_PITCH 2624u
#define FXBH_M_STRIDE (FXBH_M_ROWS * FXBH_M_PITCH)
#define FXBH_D_H 243u                       /* D: rows with data (+1: a copy of the last) */
#define FXBH_D_VEC 12u
#define FXBH_D_PITCH 768u
#define FXBH_D_STRIDE 187392u               /* (243 + 1) x 768, 64-aligned */
#define FXBH_D_LAST 8u                      /* D's cells in its last vector of 11 (328 = 10 x 32 + 8) */
#define FXBH_T_H 61u                        /* T: rows with data (bands of 4 rows of D) */
#define FXBH_T_ROWS 64u                     /* T's rows: 4 U_H, the rows 61..63 copies of 60 (U's last band) */
#define FXBH_T_VEC 3u
#define FXBH_T_PITCH 192u
#define FXBH_T_STRIDE 12288u                /* 64 x 192 */
#define FXBH_T_LAST 18u                     /* 82 = 2 x 32 + 18 */
#define FXBH_U_H 16u                        /* U: rows (the last of T's rows 60..63) */
#define FXBH_U_VEC 1u
#define FXBH_U_PITCH 64u
#define FXBH_U_STRIDE 1024u                 /* 16 x 64 */
#define FXBH_U_LAST 20u                     /* U's cells with data: 82 / 4 whole cells (the cell 20 half out: a copy of 19) */
#define FXBH_SCRATCH (3u * FXBH_D_STRIDE + 3u * FXBH_T_STRIDE + 3u * FXBH_U_STRIDE)

/* Limits */
#define FXBH_WHITE_MAX 16383u               /* 4 white in 16 bits (a cell of M sums 4 pixels) */
#define FXBH_WB_MIN 64u
#define FXBH_WB_MAX 2047u
#define FXBH_TAIL_MAX 950u                  /* w1 + w2: w0 at least 50 (w1 / w0 at most 19) */
#define FXBH_DEPTH_MAX 950u                 /* 1 / (1 - d) at most 20 */
#define FXBH_RING_MAX 1000u
#define FXBH_GAIN_MAX 20000u
#define FXBH_COL_MAX 2000u
#define FXBH_PASSES_MAX 4u
#define FXBH_SH_MAX 15u
#define FXBH_G_MAX 0x7fffu                  /* a gain of FXU: u15 */
#define FXBH_RMAX 15u                       /* the gaussian's radius (31 taps) */

static inline u32 fxbh_scratch_bytes(void)
{
    return FXBH_SCRATCH;
}

/* ---- Integer helpers ---- */

/* round(a b / 2^30), a and b at most 2^30: the product's words from 16-bit halves (no 64-bit type) */
static inline u32 fxbh_mul30(u32 a, u32 b)
{
    u32 a1 = a >> 16, a0 = a & 0xffffu, b1 = b >> 16, b0 = b & 0xffffu;
    u32 hi = a1 * b1, mid = a1 * b0 + a0 * b1, lo = a0 * b0;
    u32 l = lo + (mid << 16);

    hi += (mid >> 16) + (l < lo);
    lo = l + (1u << 29);
    hi += lo < l;
    return (hi << 2) | (lo >> 30);
}

/* round(num 2^sh / den), half up; den below 2^31. Long division: no wider type. 0xffffffff when the quotient would pass
 * 0xffff << sh (the callers then take it as too large) */
static inline u32 fxbh_div_sh(u32 num, u32 sh, u32 den)
{
    u32 q = num / den, r = num % den, i;

    if (q > (0xffffu >> sh))
        return 0xffffffffu;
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

static inline u32 fxbh_rdiv(u32 n, u32 d)
{
    return (n + d / 2u) / d;
}

static inline u32 fxbh_min(u32 a, u32 b)
{
    return a < b ? a : b;
}

/* exp(-(i/8 + y)), y Q30 in 0..1/8, i at most 31; Q30. Taylor's series of 8 terms (Horner) for exp(-y), then the
 * constants exp(-2^b/8) for the bits of i */
static inline u32 fxbh_exp8(u32 i, u32 y)
{
    static const u32 e8[5] = {947573834u, 836230973u, 651257337u, 395007542u, 145315154u};   /* exp(-2^b/8) Q30 */
    u32 t = 1u << 30, k, b;

    for (k = 8; k >= 1; k--)
        t = (1u << 30) - (fxbh_mul30(y, t) + k / 2u) / k;
    for (b = 0; b < 5; b++)
        if ((i >> b) & 1u)
            t = fxbh_mul30(t, e8[b]);
    return t;
}

/* The gaussian of sigma px on a grid of k px a cell: the passes and the weights w0..w15 Q15. g(d) = r^(d^2), r =
 * exp(-1/(2 sp^2)) of the pass's sigma sp, by g(d) = g(d-1) r^(2d-1) in Q30; w_d = round(32768 g(d) / sum) over the 31
 * taps (the sum in Q26), w0 = 32768 - 2 (w1 + .. + w15) */
static inline int fxbh_gauss(u32 sigma, u32 k, u32 *passes, u32 *w)
{
    u32 k2 = k * k, s2, n, num, i, y, r, h, r2, g, d, gs[FXBH_RMAX + 1], tot, sum = 0;

    if (sigma == 0 || sigma > 12u * k)                         /* 12 cells: 4 passes of 6 */
        return FXBH_E_SIGMA;
    s2 = sigma * sigma;
    n = (s2 + 36u * k2 - 1u) / (36u * k2);                     /* a pass's sigma at most 6 cells (2.5 sigma <= 15) */
    if (n > FXBH_PASSES_MAX || 25u * s2 < 4u * n * k2)         /* at least 0.4 cell */
        return FXBH_E_SIGMA;
    num = 4u * n * k2;                                         /* 8 / (2 sp^2) = 4 n k^2 / s2 = i + 8 y */
    i = num / s2;
    y = fxbh_div_sh(num % s2, 27, s2);
    r = fxbh_exp8(i, y);
    g = 1u << 30;
    gs[0] = (g + 8u) >> 4;
    tot = gs[0];
    h = r;
    r2 = fxbh_mul30(r, r);
    for (d = 1; d <= FXBH_RMAX; d++) {
        g = fxbh_mul30(g, h);
        h = fxbh_mul30(h, r2);
        gs[d] = (g + 8u) >> 4;
        tot += 2u * gs[d];
    }
    for (d = 1; d <= FXBH_RMAX; d++) {
        w[d] = fxbh_div_sh(gs[d], 15, tot);
        sum += 2u * w[d];
    }
    if (sum >= 32768u || 32768u - sum > 0x7fffu)
        return FXBH_E_SIGMA;
    w[0] = 32768u - sum;
    *passes = n;
    return FXBH_OK;
}

/* The gains g_c = round(num_c 2^sh / (den_c 2^f)) at the largest sh <= 15 with every g_c <= 32767 */
static inline int fxbh_gains(const u32 *num, const u32 *den, u32 cnt, u32 f, u32 *g, u32 *sh)
{
    u32 s, c, ok;

    for (s = FXBH_SH_MAX + 1u; s-- > 0;) {
        for (ok = 1, c = 0; c < cnt; c++) {
            g[c] = fxbh_div_sh(num[c], s, den[c] << f);
            if (g[c] > FXBH_G_MAX)
                ok = 0;
        }
        if (ok) {
            *sh = s;
            return FXBH_OK;
        }
    }
    return FXBH_E_GAIN;
}

/* The reduction's scale f: the largest 0..3 with s_max 2^f <= 65535 (no sum of FXD saturates) */
static inline u32 fxbh_scale(u32 s_max)
{
    u32 f = 0;

    while (f < 3u && (s_max << (f + 1u)) <= 0xffffu)
        f++;
    return f;
}

/* FXD's source: the planes' constants and the largest source s_max at M <= 4 white */
typedef struct {
    u32 tp[4], cp[4], kp[4], xp[4], e, s_max;
} fxbh_src;

static inline int fxbh_source(const fxbh_set *s, const fxbh_shot *shot, u32 halation, fxbh_src *c)
{
    u32 r4[4], wb[4], t, p, xmax = 0, m = 4u * shot->white;

    wb[0] = shot->wb_r;
    wb[1] = wb[2] = 128u;
    wb[3] = shot->wb_b;
    for (p = 0; p < 4; p++)
        r4[p] = m - shot->black_q[p];                          /* the plane's range in quarter codes */
    if (s->thr > 1000u || s->cap > 1000u)
        return FXBH_E_LEVEL;
    if (s->e > 15u)
        return FXBH_E_KNEE;
    for (p = 0; p < 4; p++)
        if (4u * s->margin >= r4[p])
            return FXBH_E_KNEE;
    for (p = 0; p < 4; p++) {
        u32 b = shot->black_q[p];

        t = (s->thr * r4[p] + 500u) / 1000u;
        c->tp[p] = fxbh_min(b + (128u * t + wb[p] - 1u) / wb[p], 0xffffu);
        c->cp[p] = s->cap ? fxbh_min(b + fxbh_rdiv(16u * s->cap * r4[p], 125u * wb[p]), 0xffffu) : 0xffffu;
        c->kp[p] = fxbh_min(b + fxbh_rdiv(128u * (r4[p] - 4u * s->margin), wb[p]), 0xffffu);
        c->xp[p] = fxbh_rdiv(512u * s->margin, wb[p]);
        if (c->xp[p] > xmax)
            xmax = c->xp[p];
    }
    if (xmax > 0xffffu || s->e * xmax > 0xffffu)
        return FXBH_E_KNEE;
    if (halation) {                                            /* slots R and G: the source of p00 (in0..in2 = p00) */
        c->tp[1] = c->tp[2] = c->tp[0];
        c->cp[1] = c->cp[2] = c->cp[0];
        c->kp[1] = c->kp[2] = c->kp[0];
        c->xp[1] = c->xp[2] = c->xp[0];
        c->tp[3] = 0xffffu;                                    /* B gives 0 */
    }
    c->e = s->e;
    c->s_max = 0;
    for (p = 0; p < 4; p++) {
        u32 v = fxbh_min(m, c->cp[p]), a = v > c->tp[p] ? v - c->tp[p] : 0u;
        u32 x = fxbh_min(m > c->kp[p] ? m - c->kp[p] : 0u, c->xp[p]);

        a += c->e * x;
        if (a > c->s_max)
            c->s_max = a;
    }
    c->s_max = fxbh_min(c->s_max, 0xffffu);
    return FXBH_OK;
}

/* ---- The requests ---- */

static inline u32 *fxbh_next(fxbh_reqs *out, u32 prog)
{
    static const u8 words[3] = {34, 26, 29};
    u32 n = out->n++;

    out->prog[n] = (u8)prog;
    out->bytes[n] = 4u * words[prog];
    return out->w[n];
}

/* FXD's rounding mode, a bit of the word vs (vs itself bits 0..7): the cell's share q = (s Q) / 2^16 and the column's
 * sum / 2^vs rounded half to even instead of truncated (no downward bias; Q even). Off for Bloom and Halation (their
 * scale is set with truncation), on for the lens's plain reductions. Passed to fxbh_fxd or-ed into f. */
#define FXBH_FXD_ROUND 0x100u

/* FXD: 4 input planes (row 0), the input's pitch, its bands of 4 rows, vectors to load, output vectors, the output's
 * planes R G B and rows; the source's constants (tail: none) and the scale f (0..3; or FXBH_FXD_ROUND to round) */
static inline void fxbh_fxd(fxbh_reqs *out, const u32 *in, u32 in_pitch, u32 bands, u32 in_vec, u32 groups, u32 dst,
                            u32 dst_stride, u32 dst_pitch, u32 rows, const fxbh_src *c, u32 f)
{
    static const u32 qrb[4] = {16384u, 32768u, 32768u, 32768u}, vs[4] = {2u, 2u, 1u, 0u};
    u32 *w = fxbh_next(out, FXBH_FXD), p, rnd = f & FXBH_FXD_ROUND;

    f &= 3u;

    for (p = 0; p < 4; p++) {
        w[p] = in[p];
        w[12 + p] = c ? c->tp[p] : 0u;
        w[16 + p] = c ? c->cp[p] : 0xffffu;
        w[20 + p] = c ? c->kp[p] : 0xffffu;
        w[24 + p] = c ? c->xp[p] : 0u;
        w[28 + p] = p == 0 || p == 3 ? qrb[f] : qrb[f] / 2u;   /* G: the mean of p01 and p10 */
    }
    w[4] = in_pitch;
    w[5] = (bands - 1u) * 4u * in_pitch;                       /* the last band: kept for the copy row of D */
    w[6] = in_vec;
    w[7] = groups;
    w[8] = dst;
    w[9] = dst_stride;
    w[10] = dst_pitch;
    w[11] = rows;
    w[32] = vs[f] | rnd;
    w[33] = c ? c->e : 0u;
}

/* FXG: the planes (1..3), the grid's pitch, rows, vectors and cells of the last; the passes and weights */
static inline void fxbh_fxg(fxbh_reqs *out, const u32 *planes, u32 cnt, u32 pitch, u32 rows, u32 vec, u32 last,
                            u32 passes, const u32 *wt)
{
    u32 *w = fxbh_next(out, FXBH_FXG), i;

    for (i = 0; i < 3; i++)
        w[i] = i < cnt ? planes[i] : 0u;
    w[3] = cnt;
    w[4] = pitch;
    w[5] = rows;
    w[6] = vec;
    w[7] = last;
    w[8] = (1u << last) - 1u;
    w[9] = passes;
    for (i = 0; i <= FXBH_RMAX; i++)
        w[10 + i] = wt[i];
}

/* FXU: the target planes (in and out, row 0), the sources, the gains and shift; the source's pitch, rows, vectors (1, or
 * 3..11) and cells of the last; the target's vectors and pitch; the ring's d Q16 (0: none) and the second source's offset
 * from the first (bytes, modulo 2^32). The whole source in one request */
static inline void fxbh_fxu(fxbh_reqs *out, const u32 *tin, const u32 *tout, const u32 *src, u32 cnt, const u32 *g,
                            u32 sh, u32 src_pitch, u32 src_rows, u32 src_vec, u32 src_last, u32 tgt_vec, u32 tgt_pitch,
                            u32 ring, u32 ring_off)
{
    u32 *w = fxbh_next(out, FXBH_FXU), p;

    w[0] = cnt;
    w[1] = sh;
    w[2] = src_pitch;
    w[3] = (src_rows - 1u) * src_pitch;
    w[4] = 0;                                                  /* the first source row 0 */
    w[5] = src_rows;
    w[6] = src_vec;
    w[7] = tgt_vec;
    w[8] = tgt_pitch;
    w[9] = 0;
    w[10] = ~(1u << (src_last - 1u));
    w[11] = ring;
    for (p = 0; p < 4; p++) {
        w[12 + 4 * p] = p < cnt ? tin[p] : 0u;
        w[13 + 4 * p] = p < cnt ? tout[p] : 0u;
        w[14 + 4 * p] = p < cnt ? src[p] : 0u;
        w[15 + 4 * p] = p < cnt ? g[p] : 0u;
    }
    w[28] = ring_off;
}

static inline int fxbh_addr_ok(u32 m_in, u32 m_out, u32 scratch)
{
    const u32 m_bytes = 4u * FXBH_M_STRIDE;

    if ((m_in | m_out | scratch) & 63u)
        return 0;
    if (m_in > 0xffffffffu - m_bytes || m_out > 0xffffffffu - m_bytes || scratch > 0xffffffffu - FXBH_SCRATCH)
        return 0;
    if ((m_in + m_bytes > scratch && scratch + FXBH_SCRATCH > m_in) ||
        (m_out + m_bytes > scratch && scratch + FXBH_SCRATCH > m_out))
        return 0;
    return 1;
}

/* The stage: Bloom (halation 0) or Halation. The checks in the PC model's order, so that a refusal's code is the same */
static inline int fxbh_stage(const fxbh_set *s, u32 halation, u32 strength, const fxbh_shot *shot, u32 m_in, u32 m_out,
                             u32 scratch, fxbh_reqs *out)
{
    fxbh_src c;
    u32 gain, sigma, w0, w1, w2, f, f_t = 0, f_u = 0, d_max, i, rc, mi[4], mo[4], d[3], t[3], u[3], in[4], src[4];
    u32 n_u = 0, w_u[FXBH_RMAX + 1], g_u[3], sh_u = 0, n_t = 0, w_t[FXBH_RMAX + 1], g_t[3], sh_t = 0;
    u32 n_r = 0, w_r[FXBH_RMAX + 1], n_d, w_d[FXBH_RMAX + 1], g[4], sh, num[4], den[4], ring = 0;
    int e;

    for (out->n = 0, i = 0; i < FXBH_REQS; i++) {
        out->prog[i] = 0;
        out->bytes[i] = 0;
        for (rc = 0; rc < FXBH_WORDS; rc++)
            out->w[i][rc] = 0;
    }
    if (strength < 1u || strength > 5u)
        return FXBH_E_STRENGTH;
    if (shot->white > FXBH_WHITE_MAX || shot->wb_r < FXBH_WB_MIN || shot->wb_r > FXBH_WB_MAX ||
        shot->wb_b < FXBH_WB_MIN || shot->wb_b > FXBH_WB_MAX)
        return FXBH_E_SHOT;
    for (i = 0; i < 4; i++)
        if (shot->black_q[i] >= 4u * shot->white)
            return FXBH_E_SHOT;
    gain = s->gain[strength - 1u];
    sigma = s->sigma[strength - 1u];
    if (gain > FXBH_GAIN_MAX || s->col[0] > FXBH_COL_MAX || s->col[1] > FXBH_COL_MAX || s->col[2] > FXBH_COL_MAX)
        return FXBH_E_GAIN;
    if (halation) {
        w1 = w2 = 0;
        if (s->depth > FXBH_DEPTH_MAX || s->ring > FXBH_RING_MAX)
            return FXBH_E_RING;
    } else {
        w1 = s->w1;
        w2 = s->w2;
        if (w1 + w2 > FXBH_TAIL_MAX || (w2 && !w1))
            return FXBH_E_TAIL;
    }
    w0 = 1000u - w1 - w2;
    if ((e = fxbh_source(s, shot, halation, &c)) != FXBH_OK)
        return e;
    f = fxbh_scale(fxbh_min((c.s_max * 1000u + w0 - 1u) / w0, 0xffffu));   /* room for the levels' sum: D / w0 */
    if (w1) {
        d_max = fxbh_min(c.s_max << f, 0xffffu);
        f_t = fxbh_scale(fxbh_min((d_max * (w1 + w2) + w1 - 1u) / w1, 0xffffu));
        if (w2) {
            f_u = fxbh_scale(fxbh_min(d_max << f_t, 0xffffu));
            if ((e = fxbh_gauss(s->sigma2, 256u, &n_u, w_u)) != FXBH_OK)
                return e;
            num[0] = w2;
            den[0] = w1;
            if ((e = fxbh_gains(num, den, 1u, f_u, g_u, &sh_u)) != FXBH_OK)
                return e;
            g_u[1] = g_u[2] = g_u[0];
        }
        if ((e = fxbh_gauss(s->sigma1, 64u, &n_t, w_t)) != FXBH_OK)
            return e;
        num[0] = w1;
        den[0] = w0;
        if ((e = fxbh_gains(num, den, 1u, f_t, g_t, &sh_t)) != FXBH_OK)
            return e;
        g_t[1] = g_t[2] = g_t[0];
    }
    if (halation && s->depth &&
        (e = fxbh_gauss((s->ring * sigma + 500u) / 1000u, 16u, &n_r, w_r)) != FXBH_OK)
        return e;
    if ((e = fxbh_gauss(sigma, 16u, &n_d, w_d)) != FXBH_OK)
        return e;
    if (halation) {
        static const u8 ch[4] = {0, 1, 1, 2};
        u32 geff = fxbh_rdiv(gain * 1000u, 1000u - s->depth);  /* the whole ring's gain: its energy is 1 - d */

        for (i = 0; i < 4; i++) {
            u32 a = geff * s->col[ch[i]];                      /* the source R into balanced light: x wb_r / 128 */

            if ((a >> 7) > (0xffffffffu - FXBH_WB_MAX) / shot->wb_r)
                return FXBH_E_GAIN;
            num[i] = (a >> 7) * shot->wb_r + (((a & 127u) * shot->wb_r + 64u) >> 7);
            den[i] = 78125u * (i == 0 ? shot->wb_r : i == 3 ? shot->wb_b : 128u);   /* 10^7 / 128 */
        }
        if ((e = fxbh_gains(num, den, 4u, f, g, &sh)) != FXBH_OK)
            return e;
        ring = (s->depth * 65536u + 500u) / 1000u;
    } else {
        num[0] = gain * w0;
        den[0] = 10000000u;
        if ((e = fxbh_gains(num, den, 1u, f, g, &sh)) != FXBH_OK)
            return e;
        g[1] = g[2] = g[3] = g[0];
    }
    if (!fxbh_addr_ok(m_in, m_out, scratch))
        return FXBH_E_ADDR;

    for (i = 0; i < 4; i++) {
        mi[i] = m_in + i * FXBH_M_STRIDE;
        mo[i] = m_out + i * FXBH_M_STRIDE;
    }
    for (i = 0; i < 3; i++) {
        d[i] = scratch + i * FXBH_D_STRIDE;
        t[i] = scratch + 3u * FXBH_D_STRIDE + i * FXBH_T_STRIDE;
        u[i] = scratch + 3u * FXBH_D_STRIDE + 3u * FXBH_T_STRIDE + i * FXBH_U_STRIDE;
    }
    in[0] = mi[0];                                             /* Halation: slots R and G the source of p00 */
    in[1] = halation ? mi[0] : mi[1];
    in[2] = halation ? mi[0] : mi[2];
    in[3] = mi[3];
    fxbh_fxd(out, in, FXBH_M_PITCH, FXBH_D_H, FXBH_M_VEC, FXBH_D_VEC, d[0], FXBH_D_STRIDE, FXBH_D_PITCH, FXBH_D_H + 1u,
             &c, f);
    if (halation) {
        if (s->depth)
            fxbh_fxg(out, &d[0], 1u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n_r, w_r);
        fxbh_fxg(out, &d[1], 1u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n_d, w_d);
        src[0] = src[1] = src[2] = src[3] = d[1];
    } else {
        src[0] = d[0];
        src[1] = src[2] = d[1];
        src[3] = d[2];
        if (w1)
            fxbh_fxd(out, src, FXBH_D_PITCH, FXBH_T_H, FXBH_D_VEC, FXBH_T_VEC, t[0], FXBH_T_STRIDE, FXBH_T_PITCH,
                     FXBH_T_ROWS, 0, f_t);
        if (w2) {
            in[0] = t[0];
            in[1] = in[2] = t[1];
            in[3] = t[2];
            fxbh_fxd(out, in, FXBH_T_PITCH, FXBH_U_H, FXBH_T_VEC, FXBH_U_VEC, u[0], FXBH_U_STRIDE, FXBH_U_PITCH,
                     FXBH_U_H, 0, f_u);
            fxbh_fxg(out, u, 3u, FXBH_U_PITCH, FXBH_U_H, FXBH_U_VEC, FXBH_U_LAST, n_u, w_u);
        }
        if (w1)
            fxbh_fxg(out, t, 3u, FXBH_T_PITCH, FXBH_T_H, FXBH_T_VEC, FXBH_T_LAST, n_t, w_t);
        fxbh_fxg(out, d, 3u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n_d, w_d);
        if (w2)
            fxbh_fxu(out, t, t, u, 3u, g_u, sh_u, FXBH_U_PITCH, FXBH_U_H, FXBH_U_VEC, FXBH_U_LAST, FXBH_T_VEC,
                     FXBH_T_PITCH, 0, 0);
        if (w1)
            fxbh_fxu(out, d, d, t, 3u, g_t, sh_t, FXBH_T_PITCH, FXBH_T_H, FXBH_T_VEC, FXBH_T_LAST, FXBH_D_VEC - 1u,
                     FXBH_D_PITCH, 0, 0);
    }
    fxbh_fxu(out, mi, mo, src, 4u, g, sh, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, FXBH_M_VEC,
             FXBH_M_PITCH, ring, ring ? d[0] - d[1] : 0u);
    return FXBH_OK;
}

/* Halation's colour on the black-and-white tables: neutral, of the colour's luminance (Rec. 709 weights in balanced
 * linear light). The tables' own mix of R, G and B would weigh a coloured halo by its hue: a red one on a mix of little
 * red loses half of it */
static inline void fxbh_mono(fxbh_set *s)
{
    u32 y = (2126u * s->col[0] + 7152u * s->col[1] + 722u * s->col[2] + 5000u) / 10000u;

    s->col[0] = s->col[1] = s->col[2] = (u16)y;
}

/* Bloom's requests: 9 (FXD M -> D, D -> T, T -> U, FXG U, T, D, FXU U -> T, T -> D, D -> M), 6 with w2 0, 3 with w1 0.
 * 0, or FXBH_E_* (no request) */
static inline int fxbh_bloom(const fxbh_set *s, u32 strength, const fxbh_shot *shot, u32 m_in, u32 m_out, u32 scratch,
                             fxbh_reqs *out)
{
    return fxbh_stage(s, 0u, strength, shot, m_in, m_out, scratch, out);
}

/* Halation's requests: 4 (FXD, FXG R - the inner sigma, FXG G - the outer, FXU with the ring), 3 with depth 0; the gain
 * per plane */
static inline int fxbh_halation(const fxbh_set *s, u32 strength, const fxbh_shot *shot, u32 m_in, u32 m_out,
                                u32 scratch, fxbh_reqs *out)
{
    return fxbh_stage(s, 1u, strength, shot, m_in, m_out, scratch, out);
}

#endif
