/* Halation II's requests to the image engine in the phase `raw` - plain C, no firmware call, no floating point and
 * 32-bit arithmetic alone, as omk_fxbh.h (whose programs FXD, FXG and FXU it uses), so that core and the host tests
 * (tests/host/test_fxh2.c) run it as it is and the PC's model computes the same words.
 *
 * Halation is the light the film's base sends back to its red layer. The halo of the first version (omk_fxbh.h) took
 * its source from M after the lens and Bloom, cut the source at the white of the balanced light and grew with the
 * source's area alone: a window gave the same halo as a street lamp, a small light none, and a lens left nothing of it.
 * This one:
 *   - takes its source from M0, the cells as the RAW gives them, before the lens (the lens's own halo and blur do not
 *     feed it, a black-and-white still gets it the same), into its own working memory `hsrc` (3 planes of the grid D)
 *     right after the stage `cells`; the addition into M comes at its own stage, after the lens and Bloom;
 *   - keeps the red's headroom over the white (no ceiling: a red brighter than the balanced white gives more), and
 *     lets a cell emit only where its red is clipped in the RAW itself (the knee at the sensor's white): a window whose
 *     red is not clipped gives its light alone, a lamp clipped in the RAW more;
 *   - weighs the emission of a compact source up (the light lost to the clipping is the larger the smaller the
 *     source): w = clip(K / m, 1, Bmax), m the emission blurred over sm px (the clipped share around a cell), K = mref
 *     of a fully clipped cell's emission - a light of 10 to 20 px gets a visible halo, a large one no more;
 *   - shapes the halo as a ring (the difference of two gaussians, as the base's reflection) plus a warm core (the
 *     inner gaussian with its own colour), and bounds each plane softly: cap (1 - e^(-x / cap)).
 *
 * The program FXP (one image, two modes) does the per-cell work on the grid D:
 *   mode 0, the weight: R = s, G = e, B = m -> R = G = round(s / 2^k) + round(v(m) e / 2^(8 + k)), v = w - 1 in Q8
 *     by the tangents of 256 (K / m - 1) at m_j = K 2^(-j/2), j = 0..12: v = min(256 (Bmax - 1), max_j sat0(a_j -
 *     sat15(round(m b0 / 2^(sh - j))))), b0 = round(2^(sh + 8) / K), a_j = round(256 (2^(1 + j/2) - 1)) (the
 *     program's own constants); k the least shift with no saturation;
 *   mode 1, the layer: R = c (the core, the inner gaussian), G = A (the outer) -> r = sat0(A - (c dq) >> 16); for each
 *     plane x = min(sat15(round(r a / 2^sh)) + sat15(round(c b / 2^sh)), 30000) (the share of the plane's cap in Q11),
 *     L = min(x, min_j(g_j + (x s_j) >> 16), 2048) (the tangents of 1 - e^(-x) at 6 points, the program's constants)
 *     -> R, G, B.
 * The requests, all on whole planes: the source - FXD M0 -> D (slot R the source s, slots G and B the emission e; with
 * no weight R and G both s and B none), [FXG sm on B, FXP weight], FXG inner on R, FXG outer on G, FXP layer: 6 (4);
 * the addition - FXU D -> M (sources R, G, G, B; gains cap_p r4_p 128 / (1000 2048 wb_p)): 1.
 *
 * The integer formulas (rounding half up unless said; bq_p, r4_p, wb_p as in omk_fxbh.h; m = 4 white):
 *   T' = bq_0 + ceil(128 round(thr r4_0 / 1000) / wb_r); X = round(512 margin / wb_r); K' = bq_0 + r4_0 - X;
 *   s_max = min(sat(m - T') + E min(sat(m - K'), X), 65535); f = scale(s_max) (omk_fxbh.h)
 *   the weight (bmax > 1 and mref > 0): s_d = min(s_max 2^f, 65535), e_d = min(E X 2^f, 65535), vmax = 256 (bmax - 1),
 *   k the least 0..7 with (s_d >> k) + 1 + (vmax e_d >> (8 + k)) + 1 <= 65535; K = round(mref E X 2^f / 1000) >= 1;
 *   sh the largest 12..15 with b0 <= 32767
 *   the layer: gain_eff = round(gain 1000 / (1000 - depth)); per plane q = round(round(g col wb_r / 128) 2^16 / (10^4
 *   cap)) (g: gain_eff for the ring, gain for the core); a, b = round(q 2^(sh + 11 + k - f - 16) / r4_0) at the
 *   largest sh <= 15 with all six <= 32767; dq = round(depth 65536 / 1000)
 *   the black-and-white tables: a neutral layer of the colour's luminance (fxh2_mono) */
#ifndef OMK_FXH2_H
#define OMK_FXH2_H

#include "omk_fxbh.h"

/* The settings, 27 half-words: thr permille of the range (balanced light), margin codes, E 0..15; the outer sigma per
 * strength (px); the inner sigma permille of the outer, the ring's depth permille; the weight's mask sigma (px), mref
 * permille of a clipped cell's emission, bmax (1: no weight); the ring's colour, the core's colour (permille, the core
 * not divided by 1 - depth), each plane's cap (permille of white); the strength's gain (1/10000) */
typedef struct {
    u16 thr, margin, e;
    u16 sigma[5];
    u16 ring, depth;
    u16 sm, mref, bmax;
    u16 colr[3], colc[3], cap[3];
    u16 gain[5];
} fxh2_set;

/* The defaults: a ring of 36 px peaking 36 px from a point (500/250: even, no gap at its centre), the weight up to x32
 * for a light of a few px, a warm core, the red's cap at 12 % of white */
#define FXH2_DEFAULT \
    {600, 256, 8, {36, 36, 36, 36, 36}, 500, 250, 64, 300, 32, {1000, 280, 100}, {250, 200, 90}, {120, 84, 48}, \
     {412, 644, 925, 1265, 1710}}

#define FXH2_FXP 3u                         /* fxbh_reqs.prog: the program FXP (0..2 those of omk_fxbh.h) */
#define FXH2_FXP_WORDS 18u
#define FXH2_HSRC (3u * FXBH_D_STRIDE)      /* the source's working memory: 3 planes of D, 562176 bytes */
#define FXH2_E_COMP (-10)                   /* bmax above 64, mref above 1000; no shift fits the weight's numbers */
#define FXH2_E_CAP (-11)                    /* a cap not 1..1000 */
#define FXH2_BMAX 64u
#define FXH2_SH_MIN 12u

static inline const char *fxh2_why(int code)
{
    return code == FXH2_E_COMP ? "comp" : code == FXH2_E_CAP ? "cap" : fxbh_why(code);
}

/* round(num 2^sh / den), half up, den below 2^31: 0 and the quotient, or 1 when it does not fit 32 bits */
static inline int fxh2_div(u32 num, u32 sh, u32 den, u32 *out)
{
    u32 q = num / den, r = num % den, i;

    for (i = 0; i <= sh; i++) {
        if (q & 0x80000000u)
            return 1;
        q <<= 1;
        r <<= 1;
        if (r >= den) {
            r -= den;
            q |= 1u;
        }
    }
    *out = (q >> 1) + (q & 1u);
    return 0;
}

/* The plan of a still: the source's constants and scale, the weight's and the layer's numbers, the addition's gains */
typedef struct {
    fxbh_src c;
    u32 f, k, comp;
    u32 w_sh, w_b0, w_vmax;                 /* FXP weight */
    u32 l_sh, l_dq, l_a[3], l_b[3];         /* FXP layer */
    u32 g[4], g_sh;                         /* FXU */
} fxh2_plan_t;

static inline u32 fxh2_y709(const u16 *v)
{
    return (2126u * v[0] + 7152u * v[1] + 722u * v[2] + 5000u) / 10000u;
}

/* The black-and-white tables: the ring's and the core's colour and the caps of the colour's luminance (Rec. 709) */
static inline void fxh2_mono(fxh2_set *s)
{
    u32 r = fxh2_y709(s->colr), c = fxh2_y709(s->colc), k = fxh2_y709(s->cap), i;

    for (i = 0; i < 3; i++) {
        s->colr[i] = (u16)r;
        s->colc[i] = (u16)c;
        s->cap[i] = (u16)(k ? k : 1u);
    }
}

/* The source's constants: slot 0 the whole source (no ceiling, the knee at the sensor's white), slots 1..3 the
 * emission alone (comp), or 0..2 the source and 3 none */
static inline int fxh2_source_consts(const fxh2_set *s, const fxbh_shot *shot, u32 comp, fxbh_src *c, u32 *r4)
{
    u32 p, t4, tp, xp, kp, m = 4u * shot->white, wb = shot->wb_r, a;

    for (p = 0; p < 4; p++)
        r4[p] = m - shot->black_q[p];
    if (s->thr > 1000u)
        return FXBH_E_LEVEL;
    if (s->e > 15u || 4u * s->margin >= fxbh_min(fxbh_min(r4[0], r4[1]), fxbh_min(r4[2], r4[3])))
        return FXBH_E_KNEE;
    t4 = (s->thr * r4[0] + 500u) / 1000u;
    tp = fxbh_min(shot->black_q[0] + (128u * t4 + wb - 1u) / wb, 0xffffu);
    xp = fxbh_rdiv(512u * s->margin, wb);
    if (xp > 0xffffu || s->e * xp > 0xffffu || xp >= r4[0])
        return FXBH_E_KNEE;
    kp = shot->black_q[0] + r4[0] - xp;
    for (p = 0; p < 4; p++) {
        c->cp[p] = 0xffffu;
        c->kp[p] = kp;
        c->xp[p] = xp;
        c->tp[p] = comp ? 0xffffu : tp;
    }
    c->tp[0] = tp;
    if (!comp) {
        c->tp[3] = 0xffffu;
        c->kp[3] = 0xffffu;
        c->xp[3] = 0;
    }
    c->e = s->e;
    a = (m > tp ? m - tp : 0u) + s->e * fxbh_min(m > kp ? m - kp : 0u, xp);
    c->s_max = fxbh_min(a, 0xffffu);
    return FXBH_OK;
}

/* The layer's coefficients (see the head) */
static inline int fxh2_layer(const fxh2_set *s, u32 gain, const fxbh_shot *shot, u32 r4, fxh2_plan_t *pl)
{
    u32 q[6], co[6], i, sh, wb = shot->wb_r, geff = fxbh_rdiv(gain * 1000u, 1000u - s->depth), ok;
    int e2;

    for (i = 0; i < 6; i++) {
        u32 x = (i < 3 ? geff : gain) * (i < 3 ? s->colr[i] : s->colc[i - 3u]), num;

        if ((x >> 7) > (0xffffffffu - FXBH_WB_MAX) / wb)
            return FXBH_E_GAIN;
        num = (x >> 7) * wb + (((x & 127u) * wb + 64u) >> 7);
        if (fxh2_div(num, 16u, 10000u * s->cap[i % 3u], &q[i]))
            return FXBH_E_GAIN;
    }
    for (sh = 16; sh-- > 0;) {
        e2 = (int)(sh + 11u + pl->k) - (int)pl->f - 16;
        for (ok = 1, i = 0; i < 6 && ok; i++)
            if ((e2 >= 0 ? fxh2_div(q[i], (u32)e2, r4, &co[i]) : fxh2_div(q[i], 0, r4 << (u32)-e2, &co[i])) ||
                co[i] > 0x7fffu)
                ok = 0;
        if (ok) {
            pl->l_sh = sh;
            for (i = 0; i < 3; i++) {
                pl->l_a[i] = co[i];
                pl->l_b[i] = co[3 + i];
            }
            pl->l_dq = (s->depth * 65536u + 500u) / 1000u;
            return FXBH_OK;
        }
    }
    return FXBH_E_GAIN;
}

/* The plan (the checks in the PC model's order, so that a refusal's code is the same) */
static inline int fxh2_plan(const fxh2_set *s, u32 strength, const fxbh_shot *shot, fxh2_plan_t *pl)
{
    static const u8 ch[4] = {0, 1, 1, 2};
    u32 r4[4], w[FXBH_RMAX + 1], n, gain, sigma, i, s_d, e_d, kk, num[4], den[4];
    int e;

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
    for (i = 0; i < 3; i++)
        if (s->colr[i] > FXBH_COL_MAX || s->colc[i] > FXBH_COL_MAX)
            gain = FXBH_GAIN_MAX + 1u;
    if (gain > FXBH_GAIN_MAX)
        return FXBH_E_GAIN;
    for (i = 0; i < 3; i++)
        if (s->cap[i] < 1u || s->cap[i] > 1000u)
            return FXH2_E_CAP;
    if (s->depth > FXBH_DEPTH_MAX || s->ring < 1u || s->ring > FXBH_RING_MAX)
        return FXBH_E_RING;
    if (s->bmax > FXH2_BMAX || s->mref > 1000u)
        return FXH2_E_COMP;
    pl->comp = s->bmax > 1u && s->mref > 0u;
    if ((e = fxh2_source_consts(s, shot, pl->comp, &pl->c, r4)) != FXBH_OK)
        return e;
    pl->f = fxbh_scale(pl->c.s_max);
    pl->k = 0;
    if (pl->comp) {
        if ((e = fxbh_gauss(s->sm, 16u, &n, w)) != FXBH_OK)
            return e;
        s_d = fxbh_min(pl->c.s_max << pl->f, 0xffffu);
        e_d = fxbh_min((pl->c.e * pl->c.xp[0]) << pl->f, 0xffffu);
        pl->w_vmax = 256u * (s->bmax - 1u);
        while (pl->k <= 7u && (s_d >> pl->k) + 1u + ((pl->w_vmax * e_d) >> (8u + pl->k)) + 1u > 0xffffu)
            pl->k++;
        kk = fxbh_rdiv(s->mref * ((pl->c.e * pl->c.xp[0]) << pl->f), 1000u);
        if (pl->k > 7u || kk < 1u)
            return FXH2_E_COMP;
        for (pl->w_sh = 15u; pl->w_sh >= FXH2_SH_MIN && fxbh_rdiv(1u << (pl->w_sh + 8u), kk) > 0x7fffu; pl->w_sh--)
            ;
        if (pl->w_sh < FXH2_SH_MIN)
            return FXH2_E_COMP;
        pl->w_b0 = fxbh_rdiv(1u << (pl->w_sh + 8u), kk);
    }
    if ((e = fxbh_gauss(fxbh_rdiv(s->ring * sigma, 1000u), 16u, &n, w)) != FXBH_OK ||
        (e = fxbh_gauss(sigma, 16u, &n, w)) != FXBH_OK)
        return e;
    if ((e = fxh2_layer(s, gain, shot, r4[0], pl)) != FXBH_OK)
        return e;
    for (i = 0; i < 4; i++) {
        num[i] = s->cap[ch[i]] * r4[i];
        den[i] = 16000u * (i == 0 ? shot->wb_r : i == 3 ? shot->wb_b : 128u);
    }
    return fxbh_gains(num, den, 4u, 0, pl->g, &pl->g_sh);
}

static inline int fxh2_addr_ok(u32 m_in, u32 m_out, u32 hsrc)
{
    const u32 mb = 4u * FXBH_M_STRIDE;

    if ((m_in | m_out | hsrc) & 63u)
        return 0;
    if (m_in > 0xffffffffu - mb || m_out > 0xffffffffu - mb || hsrc > 0xffffffffu - FXH2_HSRC)
        return 0;
    if ((m_in + mb > hsrc && hsrc + FXH2_HSRC > m_in) || (m_out + mb > hsrc && hsrc + FXH2_HSRC > m_out))
        return 0;
    return 1;
}

static inline void fxh2_clear(fxbh_reqs *out)
{
    u32 i, k;

    for (out->n = 0, i = 0; i < FXBH_REQS; i++) {
        out->prog[i] = 0;
        out->bytes[i] = 0;
        for (k = 0; k < FXBH_WORDS; k++)
            out->w[i][k] = 0;
    }
}

/* FXP: the mode, the 3 planes of D (row 0) and the plan's numbers of the mode */
static inline void fxh2_fxp(fxbh_reqs *out, u32 mode, const u32 *d, const fxh2_plan_t *pl)
{
    u32 n = out->n++, *w = out->w[n], i;

    out->prog[n] = FXH2_FXP;
    out->bytes[n] = 4u * FXH2_FXP_WORDS;
    w[0] = mode;
    w[1] = FXBH_D_H;
    w[2] = FXBH_D_VEC - 1u;
    w[3] = FXBH_D_PITCH;
    for (i = 0; i < 3; i++)
        w[4 + i] = d[i];
    if (!mode) {
        w[7] = pl->w_sh;
        w[8] = pl->w_b0;
        w[9] = pl->w_vmax;
        w[10] = pl->k;
    } else {
        w[7] = pl->l_sh;
        w[11] = pl->l_dq;
        for (i = 0; i < 3; i++) {
            w[12 + i] = pl->l_a[i];
            w[15 + i] = pl->l_b[i];
        }
    }
}

/* The source: FXD M0 -> D in hsrc, [FXG sm on B, FXP weight], FXG inner on R, FXG outer on G, FXP layer - 6 requests (4
 * with no weight) into out. 0, or FXBH_E_* / FXH2_E_* (no request) */
static inline int fxh2_source(const fxh2_set *s, u32 strength, const fxbh_shot *shot, u32 m0, u32 hsrc, fxh2_plan_t *pl,
                              fxbh_reqs *out)
{
    u32 d[3], in[4], w[FXBH_RMAX + 1], n, i, sigma;
    int e;

    fxh2_clear(out);
    if ((e = fxh2_plan(s, strength, shot, pl)) != FXBH_OK)
        return e;
    if (!fxh2_addr_ok(m0, m0, hsrc))
        return FXBH_E_ADDR;
    sigma = s->sigma[strength - 1u];
    for (i = 0; i < 3; i++)
        d[i] = hsrc + i * FXBH_D_STRIDE;
    in[0] = in[1] = in[2] = in[3] = m0;
    fxbh_fxd(out, in, FXBH_M_PITCH, FXBH_D_H, FXBH_M_VEC, FXBH_D_VEC, d[0], FXBH_D_STRIDE, FXBH_D_PITCH, FXBH_D_H + 1u,
             &pl->c, pl->f);
    if (pl->comp) {
        fxbh_gauss(s->sm, 16u, &n, w);
        fxbh_fxg(out, &d[2], 1u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n, w);
        fxh2_fxp(out, 0, d, pl);
    }
    fxbh_gauss(fxbh_rdiv(s->ring * sigma, 1000u), 16u, &n, w);
    fxbh_fxg(out, &d[0], 1u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n, w);
    fxbh_gauss(sigma, 16u, &n, w);
    fxbh_fxg(out, &d[1], 1u, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, n, w);
    fxh2_fxp(out, 1u, d, pl);
    return FXBH_OK;
}

/* The addition: FXU from hsrc (R, G, G, B) into M - 1 request into out */
static inline int fxh2_add(const fxh2_set *s, u32 strength, const fxbh_shot *shot, u32 m_in, u32 m_out, u32 hsrc,
                           fxh2_plan_t *pl, fxbh_reqs *out)
{
    u32 mi[4], mo[4], src[4], i;
    int e;

    fxh2_clear(out);
    if ((e = fxh2_plan(s, strength, shot, pl)) != FXBH_OK)
        return e;
    if (!fxh2_addr_ok(m_in, m_out, hsrc))
        return FXBH_E_ADDR;
    for (i = 0; i < 4; i++) {
        mi[i] = m_in + i * FXBH_M_STRIDE;
        mo[i] = m_out + i * FXBH_M_STRIDE;
    }
    src[0] = hsrc;
    src[1] = src[2] = hsrc + FXBH_D_STRIDE;
    src[3] = hsrc + 2u * FXBH_D_STRIDE;
    fxbh_fxu(out, mi, mo, src, 4u, pl->g, pl->g_sh, FXBH_D_PITCH, FXBH_D_H, FXBH_D_VEC - 1u, FXBH_D_LAST, FXBH_M_VEC,
             FXBH_M_PITCH, 0, 0);
    return FXBH_OK;
}

#endif
