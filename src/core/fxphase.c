/* The phase `raw` of the effects' pipeline, core's side (a debug build's for now: no stage of it changes a picture for
 * the user yet; the driver's executor is platform fxraw.c): the keys, the copy's program on the card, the blocks, the
 * driver's settings, its service.
 *
 * [debug] fx_raw = off | lease | copy | mark - the probes of the phase, one unknown each:
 *   lease - a lease alone (fx_hold bytes, default the copy's: 456 blocks), taken at the step before the first development
 *           and held through both, given back after the last;
 *   copy  - the copy of the RAW by the image engine (OMKIT\DSP\FXC.DSP) into the lease, then the development's input
 *           swapped to it (fx_swap = off: the copy made, the input not swapped);
 *   mark  - copy, then the debug mark: a band of 16 rows of the copy raised (in the JPEG, not in the ORF).
 * fx_plain = off | on - the stills of the look with no grain and no optics layer take the stock plain route with the
 * phase (no mask's development); fx_dump = 0..8 - stills whose bands are written to OMKIT\FX (fx_dump_rows rows of the
 * copy at a quarter, the middle and three quarters of the area, default 8, and the cells' rows under them in M0 and M:
 * copied into an arena block before the lease's return, written when the camera does not use the card; the PC's model
 * compares them with the ORF); fx_lines - rows a request of the engine (default the program's; `cells`: rows of
 * cells); fx_trace = on - a debug line at each step of W, R and F and before and after each request of the engine,
 * in the RAM log at once (it outlives a reset: a still that stops the camera before R's record is logged).
 *   cells - the sums of the RAW's 4 x 4 cells per colour by the engine (OMKIT\DSP\FXK.DSP) into the lease, held to the
 *           step after the development for the dump; no copy, no swap (the probe R7: the engine's time).
 *   effects - Bloom and Halation on the engine in linear light (the stage F1): the cells (FXK), each layer (FXD, FXG,
 *           FXU: its source above a threshold in the frame's balanced light, its blur on a grid of 16 x 16 pixels, its
 *           addition into the small picture M), the mix into the copy (FXM, FXC for the rows outside the area), the
 *           input swapped. The strengths are the look's optics rows (0..5, W's snapshot of the job); a strength 0 -
 *           that layer does not run, both 0 - no phase at all. The stills of the look without grain take the plain
 *           route. Needs [optics] layer = off (the CPU's layer of the release would add them a second time).
 *           Halation's source is the frame's red; on black-and-white tables (isp_mono) its colour is neutral, of the
 *           colour's luminance (omk_fxbh.h fxbh_mono), not the tables' own mix of a red halo.
 *           The layers' settings (omk_fxbh.h; the scale v3 by default): fx_bloom = thr, cap, margin, E, sigma1,
 *           sigma2, w1, w2 (permille of the range, codes, px of the pyramid's levels 1 and 2, their weights in
 *           permille), fx_bloom_sigma = 5 sigmas of level 0 (px, strengths 1..5), fx_bloom_gain = 5 gains (1/10000);
 *           fx_halation = thr, margin, E, ring, depth, R, G, B (the ring's inner sigma and depth in permille of the
 *           outer, the colour in permille), fx_halation_sigma = 5 outer sigmas, fx_halation_gain = 5 gains (these
 *           with fx_halation_model = v3, the default). Halation II (omk_fxh2.h; fx_halation_model = ii): its
 *           source from the cells before the lens (right after them, into its own 0.56 MB of the lease), the red's
 *           headroom above white kept, a compact light weighed up, a soft ceiling per plane (the program FXP.DSP
 *           next to Bloom's; without it no Halation): fx_halo2 = thr, margin, E, ring, depth, sm, mref, bmax
 *           (permille of the range, codes, the emission 0..15, the inner sigma and the ring's depth in permille, the
 *           weight's sigma in px, its reference in permille of a clipped cell's emission, its most 1..64),
 *           fx_halo2_sigma = 5 outer sigmas, fx_halo2_gain = 5 gains, fx_halo2_ring, fx_halo2_core = the ring's and
 *           the warm core's colour R, G, B, fx_halo2_cap = the caps R, G, B (permille of white); fx_black
 *           (auto, the default - the frame's own per channel from the RAW's descriptor, 256 when not plausible; or a
 *           black in codes for all channels), fx_white (4095); fx_mark = on - the
 *           debug mark too (after the mix). Every job's step R logs the frame's black (`black R Gr Gb B`) whatever the
 *           mode: the probe of it against the ORF's BlackLevel2.
 *           The lens on the mosaic (omk_fxlens.h; off by default): fx_lens = off | on | kernel | layer - its stages
 *           `lensk` (the kernel: OMKIT\DSP\FXH.DSP, FXL.DSP, into the copy; the mix then adds the layers over it in
 *           place) and `lensl` (its halo: FXW.DSP and Bloom's programs, before Bloom and Halation), both or one (a probe:
 *           one alone is not the lens's light); the records of mode raw of the lens tables (lens.c, OMKIT\LENS), the
 *           variant the look's lens item chooses, or fx_lens_set = <type>,<variant 1..4> for every still; the black-and-
 *           white tables in force take the variant's black-and-white tables (no lateral colour).
 * Not with [debug] fx_probe or mem_probe (the same crumb words; the probe's step and the phase's take the same place). */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_dsp.h"
#include "omk_fx.h"
#include "omk_look.h"
#include "omk_lens.h"
#include "omk_isp.h"
#include "omk_fxlens.h"

#ifdef OMK_DEBUG

#define FXC_FILE "FXC.DSP"                  /* OMKIT\DSP: the copy, rows of a step from a source to a destination */
#define FXC_PAR 16                          /* the source, the destination, the row step, rows - 1 */
#define FXC_RES 16                          /* the magic, rows done, two sums */
#define FXC_MAGIC 0x46584301u               /* the program's first result word */
#define FXC_LINES 1956                      /* rows a request: two for the frame (the PC's upper estimate 10.2 us a row:
                                               20 ms a request, the engine's deadline 100 ms, a job of ours <= 45 ms) */
#define FXK_FILE "FXK.DSP"                  /* OMKIT\DSP: the sums of the 4 x 4 cells per colour (the source) */
#define FXK_PAR 20
#define FXK_RES 24
#define FXK_MAGIC 0x46584b01u
#define FXK_LINES 486                       /* rows of cells a request: two for the area (upper 23.9 us a row: 12 ms) */
#define FXC_WAIT_MS 300                     /* our wait for an answer: the engine's own deadline is 100 ms */
#define FXM_FILE "FXM.DSP"                  /* the mix: RAW + the enlarged M - M0, clipped (44 bytes in, 16 out) */
#define FXM_MAGIC 0x46584d01u
#define FXM_LINES 486                       /* rows of cells a request (upper 25.4 ms, next to the live view 37.1) */
#define FXD_FILE "FXD.DSP"                  /* the layers' source and its grid */
#define FXD_MAGIC 0x46584401u
#define FXG_FILE "FXG.DSP"                  /* the gaussian on a grid */
#define FXG_MAGIC 0x46584701u
#define FXU_FILE "FXU.DSP"                  /* the grid enlarged x4 and added */
#define FXU_MAGIC 0x46585501u
#define FXW_FILE "FXW.DSP"                  /* the lens's layer: the light kept, the halo's sources (omk_fxlens.h) */
#define FXW_MAGIC 0x46585701u
#define FXH_FILE "FXH.DSP"                  /* the lens's kernel: the planes with the lateral colour */
#define FXH_MAGIC 0x46584801u
#define FXL_FILE "FXL.DSP"                  /* ... the softness, the light kept, the copy's rows */
#define FXL_MAGIC 0x46584c01u
#define FXGM_FILE "FXGM.DSP"                /* the lens's level on M: the gaussian on a plane of M */
#define FXGM_MAGIC 0x46584702u
#define FXA_FILE "FXA.DSP"                  /* ... M = Mk + the halo taken down from its scale */
#define FXA_MAGIC 0x46584101u
#define FXO_FILE "FXO.DSP"                  /* ... a ring on M: the taps around a circle, in place on a plane of M */
#define FXO_MAGIC 0x46584f01u
#define FXB_FILE "FXB.DSP"                  /* ... a record without a kernel: the area's rows black, the RAW outside */
#define FXB_MAGIC 0x46584201u
#define FXB_LINES 1944                      /* rows a request: two for the area */
#define FXP_FILE "FXP.DSP"                  /* Halation II's per-cell work on D: the weight, the layer (omk_fxh2.h) */
#define FXP_MAGIC 0x46585001u
#define FXLENS_RES 16
#define DUMP_ROWS 8                         /* rows of the copy a band (fxraw.h: 3 bands): ~260 KB of arena */
#define DUMP_MAX 8

static u32 on, plain, effects, lens_told = ~0u;

static int prog_load(drv_fxr_prog *g, const char *file, u32 par, u32 res, u32 magic, u32 lines);

/* The lens on the mosaic ([debug] fx_lens, fx_lens_set): its stages into c (records read, programs loaded) */
static void lens_keys(drv_fxr_cfg *c)
{
    const char *t = cfg_str("debug", "fx_lens", "off"), *v;
    char type[16], path[OMK_PATH_MAX];
    void *fp;
    u32 n, k, set;

    c->lens = str_ieq(t, "on") ? FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL) : str_ieq(t, "kernel") ? FX_BIT(FX_LENSK) :
              str_ieq(t, "layer") ? FX_BIT(FX_LENSL) : 0;
    if (!c->lens) {
        if (!str_ieq(t, "off"))
            log_printf(OMK_LOG_WARN, "fx: fx_lens = %s unknown (off, on, kernel, layer): off", t);
        return;
    }
    n = lens_raw_read(c->lens_rec, c->lens_crc, DRV_LENS_SETS);
    if (!n) {
        log_printf(OMK_LOG_WARN, "fx: fx_lens = %s: no lens table with records of mode raw in OMKIT\\LENS: no lens", t);
        c->lens = 0;
        return;
    }
    if (dsp_ready()) {
        if ((c->lens & FX_BIT(FX_LENSL)) && !prog_load(&c->pg[FXR_P_FXW], FXW_FILE, FXLENS_FXW_BYTES, FXLENS_RES,
                                                        FXW_MAGIC, 1) && (c->ready & FX_BIT(FX_BLOOM)))
            c->ready |= FX_BIT(FX_LENSL);
        /* a level on M (FXGM, FXA) or a ring (FXO, FXA): missing, a record with such a level refused at its still,
         * the others go */
        if ((c->ready & FX_BIT(FX_LENSL)) &&
            prog_load(&c->pg[FXR_P_FXA], FXA_FILE, FXLENS_FXA_BYTES, 8, FXA_MAGIC, 1) == 0) {
            prog_load(&c->pg[FXR_P_FXGM], FXGM_FILE, FXLENS_FXGM_BYTES, 8, FXGM_MAGIC, 1);
            prog_load(&c->pg[FXR_P_FXO], FXO_FILE, FXLENS_FXO_BYTES, 8, FXO_MAGIC, 1);
        }
        if ((c->lens & FX_BIT(FX_LENSK)) && !prog_load(&c->pg[FXR_P_FXH], FXH_FILE, FXLENS_FXH_BYTES, FXLENS_RES,
                                                        FXH_MAGIC, 1) &&
            !prog_load(&c->pg[FXR_P_FXL], FXL_FILE, FXLENS_FXL_BYTES, FXLENS_RES, FXL_MAGIC, 1) &&
            (c->ready & FX_BIT(FX_MIX_STAGE))) {
            c->ready |= FX_BIT(FX_LENSK);
            /* not on the card (no warning: it may be missing): a record without a kernel goes by FXH and FXL (the
             * same copy, 0.2 s longer) */
            if (omk_path(path, "DSP", FXB_FILE) == 0 && (fp = drv_fopen(path, "r")) != 0) {
                drv_fclose(fp);
                prog_load(&c->pg[FXR_P_FXB], FXB_FILE, FXLENS_FXB_BYTES, FXLENS_RES, FXB_MAGIC, FXB_LINES);
            }
        }
    }
    c->stages |= c->lens;
    v = cfg_str("debug", "fx_lens_set", 0);
    if (v) {
        for (k = 0; v[k] && v[k] != ',' && k < sizeof(type) - 1; k++)
            type[k] = v[k];
        type[k] = 0;
        set = v[k] == ',' && v[k + 1] >= '1' && v[k + 1] <= '9' && !v[k + 2] ? lens_raw_find(type, (u32)(v[k + 1] - '0'))
                                                                               : 0;
        if (set)
            lens_raw_force(set);
        else
            log_printf(OMK_LOG_WARN, "fx: fx_lens_set = %s: not a type and variant read (<type>,<1..%u>): the look's "
                       "choice", v, OMK_LENS_VARIANTS);
    }
    log_printf(OMK_LOG_WARN, "fx: the lens on the mosaic (debug): %s%s, %u variants; %s", c->lens == FX_BIT(FX_LENSK) ?
               "the kernel alone" : c->lens == FX_BIT(FX_LENSL) ? "the layer alone" : "kernel and layer",
               (c->ready & c->lens) == c->lens ? "" : " - NO PROGRAM for a stage: it does not run", n, v && lens_raw_now()
               ? "every still: fx_lens_set" : "the look's lens item");
}

/* The layers' defaults: the scale v3 (omk_fxbh.h FXBH_*_V3: even steps of the perceived effect on the PC's model) */
static const fxbh_set bloom_v3 = FXBH_BLOOM_V3;
static const fxbh_set halation_v3 = FXBH_HALATION_V3;
static const fxh2_set halation_ii = FXH2_DEFAULT;

/* Up to n numbers of a key, comma separated, into v (the rest kept): the count read, -1 a bad one */
static int list_u16(const char *key, u16 *v, u32 n)
{
    const char *t = cfg_str("debug", key, 0);
    u32 k = 0, x, d;

    if (!t)
        return 0;
    while (*t && k < n) {
        while (*t == ' ')
            t++;
        for (x = 0, d = 0; *t >= '0' && *t <= '9' && x <= 65535; t++, d++)
            x = x * 10 + (u32)(*t - '0');
        if (!d || x > 65535)
            return -1;
        v[k++] = (u16)x;
        while (*t == ' ')
            t++;
        if (*t == ',')
            t++;
        else if (*t)
            return -1;
    }
    return (int)k;
}

/* Halation II's model and settings (omk_fxh2.h) from their keys over its defaults: fx_halation_model = v3 (the
 * default) | ii; fx_halo2 = thr, margin, E, ring, depth, sm, mref, bmax; fx_halo2_sigma, fx_halo2_gain = 5 each;
 * fx_halo2_ring, fx_halo2_core = the colours R, G, B; fx_halo2_cap = the caps R, G, B */
static int h2_keys(drv_fxr_cfg *c)
{
    fxh2_set *s = &c->h2set;
    const char *m = cfg_str("debug", "fx_halation_model", "v3");
    u16 v[8];

    mem_copy(s, &halation_ii, sizeof(halation_ii));
    if (!str_ieq(m, "ii") && !str_ieq(m, "v3"))
        return -1;
    c->h2 = str_ieq(m, "ii");
    v[0] = s->thr, v[1] = s->margin, v[2] = s->e, v[3] = s->ring, v[4] = s->depth, v[5] = s->sm, v[6] = s->mref;
    v[7] = s->bmax;
    if (list_u16("fx_halo2", v, 8) < 0)
        return -1;
    s->thr = v[0], s->margin = v[1], s->e = v[2], s->ring = v[3], s->depth = v[4], s->sm = v[5], s->mref = v[6];
    s->bmax = v[7];
    return (list_u16("fx_halo2_sigma", s->sigma, 5) | list_u16("fx_halo2_gain", s->gain, 5) |
            list_u16("fx_halo2_ring", s->colr, 3) | list_u16("fx_halo2_core", s->colc, 3) |
            list_u16("fx_halo2_cap", s->cap, 3)) < 0 ? -1 : 0;
}

/* Halation II's settings to the log (the model, then each key's values; the black-and-white tables') */
static void h2_log(const drv_fxr_cfg *c)
{
    const fxh2_set *s = &c->h2set;
    fxh2_set m;

    mem_copy(&m, s, sizeof(m));
    fxh2_mono(&m);
    log_printf(OMK_LOG_INFO, "fx: Halation II%s: threshold %u, margin %u, E %u, ring %u, depth %u, weight sigma %u, "
               "reference %u, up to x%u; sigma %u %u %u %u %u; gains %u %u %u %u %u", c->ready & FX_BIT(FX_HALATION) ?
               "" : " - NO PROGRAM (FXP.DSP): no Halation", s->thr, s->margin, s->e, s->ring, s->depth, s->sm, s->mref,
               s->bmax, s->sigma[0], s->sigma[1], s->sigma[2], s->sigma[3], s->sigma[4], s->gain[0], s->gain[1],
               s->gain[2], s->gain[3], s->gain[4]);
    log_printf(OMK_LOG_INFO, "fx: Halation II: ring %u/%u/%u, core %u/%u/%u, caps %u/%u/%u; on black-and-white tables "
               "%u/%u/%u, %u/%u/%u, %u/%u/%u; its source the frame's red before the lens", s->colr[0], s->colr[1],
               s->colr[2], s->colc[0], s->colc[1], s->colc[2], s->cap[0], s->cap[1], s->cap[2], m.colr[0], m.colr[1],
               m.colr[2], m.colc[0], m.colc[1], m.colc[2], m.cap[0], m.cap[1], m.cap[2]);
}

/* The layers' settings from their keys over the scale v3 */
static int layer_keys(drv_fxr_cfg *c)
{
    fxbh_set *b = &c->bloom, *h = &c->halation;
    u16 v[8];
    int n;

    mem_copy(b, &bloom_v3, sizeof(bloom_v3));
    mem_copy(h, &halation_v3, sizeof(halation_v3));
    v[0] = b->thr, v[1] = b->cap, v[2] = b->margin, v[3] = b->e, v[4] = b->sigma1, v[5] = b->sigma2, v[6] = b->w1;
    v[7] = b->w2;
    if (list_u16("fx_bloom", v, 8) < 0)
        return -1;
    b->thr = v[0], b->cap = v[1], b->margin = v[2], b->e = v[3], b->sigma1 = v[4], b->sigma2 = v[5], b->w1 = v[6];
    b->w2 = v[7];
    v[0] = h->thr, v[1] = h->margin, v[2] = h->e, v[3] = h->ring, v[4] = h->depth, v[5] = h->col[0], v[6] = h->col[1];
    v[7] = h->col[2];
    if (list_u16("fx_halation", v, 8) < 0)
        return -1;
    h->thr = v[0], h->margin = v[1], h->e = v[2], h->ring = v[3], h->depth = v[4], h->col[0] = v[5], h->col[1] = v[6];
    h->col[2] = v[7];
    n = list_u16("fx_bloom_sigma", b->sigma, 5) | list_u16("fx_bloom_gain", b->gain, 5) |
        list_u16("fx_halation_sigma", h->sigma, 5) | list_u16("fx_halation_gain", h->gain, 5);
    if (n < 0 || h2_keys(c))
        return -1;
    if (str_ieq(cfg_str("debug", "fx_black", "auto"), "auto")) {
        c->black = DRV_FXR_BLACK_AUTO;      /* the frame's own (the RAW's descriptor), 256 when it is not plausible */
    } else {
        n = cfg_int("debug", "fx_black", 256);
        c->black = n < 0 || n > 1023 ? 256 : (u32)n;
    }
    n = cfg_int("debug", "fx_white", 4095);
    c->white = n < 1024 || n > 4095 ? 4095 : (u32)n;
    return 0;
}

/* A program of the phase from OMKIT\DSP into its slot (dsp_probe_load: kept for good): 0, or its code (logged) */
static int prog_load(drv_fxr_prog *g, const char *file, u32 par, u32 res, u32 magic, u32 lines)
{
    dsp_probe_blocks b;
    int rc = dsp_probe_load(file, par, res, 0, &b);

    if (rc) {
        log_printf(OMK_LOG_WARN, "fx: %s not loaded (%d): its stage does not run", file, rc);
        return rc;
    }
    g->prog = b.prog;
    g->cst = b.cst;
    g->cst_bytes = b.cst_bytes;
    g->cst_local = b.cst_local;
    g->par = b.par;
    g->par_local = b.par_local;
    g->res_local = b.res_local;
    g->par_bytes = par;
    g->res_words = res / 4;
    g->magic = magic;
    g->lines = lines;
    return 0;
}

void fxphase_setup(void)
{
    const char *t = cfg_str("debug", "fx_raw", "off");
    drv_fxr_cfg c;
    fxbh_set hm;
    fx_geom g = {8384, 5240, 3912, 12, 12, 5184, 3888};
    u32 hold = 0, mode, k, lines = (u32)cfg_int("debug", "fx_lines", FXC_LINES), dump = (u32)cfg_int("debug", "fx_dump", 0);
    void *m;
    int rc;

    if (str_ieq(t, "off"))
        return;
    mode = str_ieq(t, "lease") ? 1 : str_ieq(t, "copy") ? 2 : str_ieq(t, "mark") ? 3 : str_ieq(t, "cells") ? 4 :
           str_ieq(t, "effects") ? 5 : 0;
    if (!mode) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw = %s unknown (off, lease, copy, mark, cells, effects): off", t);
        return;
    }
    if (mode == 5 && cfg_bool("optics", "layer", 1)) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw = effects needs [optics] layer = off (the CPU's layer would add Bloom and "
                   "Halation a second time): off");
        return;
    }
    if (!str_ieq(cfg_str("debug", "fx_probe", "off"), "off") || !str_ieq(cfg_str("debug", "mem_probe", "off"), "off")) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw off (fx_probe or mem_probe on: the same crumbs and step)");
        return;
    }
    mem_set(&c, 0, sizeof(c));
    c.swap = (u32)cfg_bool("debug", "fx_swap", 1);
    c.plain = (u32)cfg_bool("debug", "fx_plain", 0);
    c.trace = (u32)cfg_bool("debug", "fx_trace", 0);
    if (c.trace)
        log_printf(OMK_LOG_WARN, "fx: fx_trace on: every step of W, R and F and every request of the engine to the log");
    c.dump = dump > DUMP_MAX ? DUMP_MAX : dump;
    if (mode == 1) {
        /* the copy's lease as the plan makes it (omk_fx.h: the lead, the copy, the back guard) */
        hold = FX_LEAD + fx_al64(g.pitch * g.rows) + FX_GUARD;
        if (cfg_size("debug", "fx_hold", &hold) < 0 || hold < FX_LEAD + 2 * FX_GUARD || hold > (256u << 20)) {
            log_printf(OMK_LOG_WARN, "fx: fx_hold out of %u..256 MB: off", FX_LEAD + 2 * FX_GUARD);
            return;
        }
        c.hold = hold;
        c.swap = 0;
        c.dump = 0;
    } else if (mode == 5) {
        if (layer_keys(&c)) {
            log_printf(OMK_LOG_WARN, "fx: fx_bloom, fx_halation or their gains not numbers: off");
            return;
        }
        c.plain = 1;                        /* the look's stills without grain: the plain route with the phase */
        c.stages = FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION) | FX_BIT(FX_MIX_STAGE) |
                   (cfg_bool("debug", "fx_mark", 0) ? FX_BIT(FX_MARK) : 0);
        c.ready = FX_BIT(FX_MARK);
        if (!dsp_ready()) {
            log_printf(OMK_LOG_WARN, "fx: the DSP service not started: no program");
        } else {
            if (!prog_load(&c.pg[FXR_P_CELLS], FXK_FILE, FXK_PAR, FXK_RES, FXK_MAGIC, FXK_LINES))
                c.ready |= FX_BIT(FX_CELLS);
            if (!prog_load(&c.pg[FXR_P_COPY], FXC_FILE, FXC_PAR, FXC_RES, FXC_MAGIC, FXC_LINES) &&
                !prog_load(&c.pg[FXR_P_MIX], FXM_FILE, 44, 16, FXM_MAGIC, FXM_LINES))
                c.ready |= FX_BIT(FX_MIX_STAGE);
            if (!prog_load(&c.pg[FXR_P_L0 + FXBH_FXD], FXD_FILE, 136, 8, FXD_MAGIC, 1) &&
                !prog_load(&c.pg[FXR_P_L0 + FXBH_FXG], FXG_FILE, 104, 8, FXG_MAGIC, 1) &&
                !prog_load(&c.pg[FXR_P_L0 + FXBH_FXU], FXU_FILE, 116, 8, FXU_MAGIC, 1))
                c.ready |= FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION);
            if (c.h2 && (c.ready & FX_BIT(FX_HALATION)) &&
                prog_load(&c.pg[FXR_P_FXP], FXP_FILE, 4u * FXH2_FXP_WORDS, 8, FXP_MAGIC, 1))
                c.ready &= ~FX_BIT(FX_HALATION);    /* Halation II without its program: no Halation */
        }
        lens_keys(&c);
        c.wait_ms = FXC_WAIT_MS;
    } else {
        c.stages = mode == 4 ? FX_BIT(FX_CELLS) : FX_BIT(FX_MIX_STAGE) | (mode == 3 ? FX_BIT(FX_MARK) : 0);
        c.ready = FX_BIT(FX_MARK);
        if (!dsp_ready()) {
            log_printf(OMK_LOG_WARN, "fx: the DSP service not started: no program");
        } else if (mode == 4) {
            if (!prog_load(&c.pg[FXR_P_CELLS], FXK_FILE, FXK_PAR, FXK_RES, FXK_MAGIC, 0))
                c.ready |= FX_BIT(FX_CELLS);
        } else if (!prog_load(&c.pg[FXR_P_COPY], FXC_FILE, FXC_PAR, FXC_RES, FXC_MAGIC, 0)) {
            c.ready |= FX_BIT(FX_MIX_STAGE);
        }
        c.pg[FXR_P_COPY].lines = lines < 1 ? 1 : lines > g.rows ? g.rows : lines;
        k = (u32)cfg_int("debug", "fx_lines", FXK_LINES);
        c.pg[FXR_P_CELLS].lines = mode != 4 ? FXK_LINES : k < 1 ? 1 : k > g.h / FX_CELL ? g.h / FX_CELL : k;
        c.wait_ms = FXC_WAIT_MS;
    }
    if (c.dump) {
        c.dump_rows = (u32)cfg_int("debug", "fx_dump_rows", DUMP_ROWS) & ~1u;
        if (c.dump_rows < 2 || c.dump_rows > 64)
            c.dump_rows = DUMP_ROWS;
        /* the most a dump takes (fxraw.h: the header FXR_DUMP_HEAD 640, fxr_dump_max - the copy's bands, planes' rows) */
        c.dump_cap = 640u + 3u * (c.dump_rows * g.pitch + 8u * (c.dump_rows / FX_CELL ? c.dump_rows / FX_CELL : 1u) *
                                  fx_plane_row(&g));
        c.dump_buf = (u32)(uptr)mem_alloc(c.dump_cap);
        if (!c.dump_buf) {
            log_printf(OMK_LOG_WARN, "fx: no memory for the dump's block (%u bytes): no dump", c.dump_cap);
            c.dump = 0;
        }
    }
    m = mem_alloc(drv_fxr_size());
    rc = m ? drv_fxr_setup(&c, m, drv_fxr_size()) : -10;
    if (rc) {
        log_printf(OMK_LOG_ERROR, "fx: the raw phase not set up (%d, %u bytes): off", rc, drv_fxr_size());
        mem_free(m);
        mem_free((void *)(uptr)c.dump_buf);
        return;
    }
    on = 1;
    plain = c.plain;
    effects = mode == 5;
    if (effects) {
        drv_look_rows(1);                   /* the look's optics rows without the CPU's layer: their strengths are ours */
        fxphase_look();
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): Bloom and Halation on the engine%s, the look's strengths; "
                   "the plain route for the stills without grain; dump %u stills", (c.ready & (FX_BIT(FX_BLOOM) |
                   FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_CELLS))) == (FX_BIT(FX_BLOOM) | FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_CELLS))
                   ? "" : " - NO PROGRAM: nothing runs", c.dump);
        log_printf(OMK_LOG_INFO, "fx: Bloom: threshold %u, ceiling %u, margin %u, E %u, sigma %u %u %u %u %u, pyramid "
                   "%u/%u with sigma %u/%u; gains %u %u %u %u %u", c.bloom.thr, c.bloom.cap, c.bloom.margin, c.bloom.e,
                   c.bloom.sigma[0], c.bloom.sigma[1], c.bloom.sigma[2], c.bloom.sigma[3], c.bloom.sigma[4], c.bloom.w1,
                   c.bloom.w2, c.bloom.sigma1, c.bloom.sigma2, c.bloom.gain[0], c.bloom.gain[1], c.bloom.gain[2],
                   c.bloom.gain[3], c.bloom.gain[4]);
        if (c.h2) {
            h2_log(&c);
        } else {
            mem_copy(&hm, &c.halation, sizeof(hm));
            fxbh_mono(&hm);
            log_printf(OMK_LOG_INFO, "fx: Halation: threshold %u, ceiling %u, margin %u, E %u, sigma %u %u %u %u %u, "
                       "ring %u depth %u, colour %u/%u/%u; gains %u %u %u %u %u", c.halation.thr, c.halation.cap,
                       c.halation.margin, c.halation.e, c.halation.sigma[0], c.halation.sigma[1], c.halation.sigma[2],
                       c.halation.sigma[3], c.halation.sigma[4], c.halation.ring, c.halation.depth, c.halation.col[0],
                       c.halation.col[1], c.halation.col[2], c.halation.gain[0], c.halation.gain[1], c.halation.gain[2],
                       c.halation.gain[3], c.halation.gain[4]);
            log_printf(OMK_LOG_INFO, "fx: Halation's source the frame's red; its colour on black-and-white tables "
                       "%u/%u/%u", hm.col[0], hm.col[1], hm.col[2]);
        }
        log_printf(OMK_LOG_INFO, "fx: black %u%s, white %u", c.black == DRV_FXR_BLACK_AUTO ? 256u : c.black,
                   c.black == DRV_FXR_BLACK_AUTO ? " (auto: the frame's own per channel, if plausible)" : "", c.white);
        return;
    }
    if (mode == 1)
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): a lease alone of %u bytes, held from the step before the first "
                   "development to the step after the last%s", hold, c.plain ? "; the plain route" : "");
    else if (mode == 4)
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): cells (the source alone, no copy, no swap), %u rows of cells a "
                   "request%s; dump %u stills%s", c.pg[FXR_P_CELLS].lines, c.ready & FX_BIT(FX_CELLS) ? "" : " - NO PROGRAM: nothing runs",
                   c.dump, c.plain ? "; the plain route" : "");
    else
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): %s, input %s, %u rows a request%s; dump %u stills%s",
                   mode == 3 ? "copy and mark" : "copy", c.swap ? "swapped" : "NOT swapped (the copy alone)", c.pg[FXR_P_COPY].lines,
                   c.ready & FX_BIT(FX_MIX_STAGE) ? "" : " - NO PROGRAM: nothing runs", c.dump,
                   c.plain ? "; the plain route" : "");
}

void fxphase_look(void)
{
    u8 v[OMK_OPTICS_ROWS];
    char name[24];
    u32 k;

    if (!on || !effects)
        return;
    look_optics_now(v);
    drv_fxr_look(v[OMK_OPTICS_BLOOM], v[OMK_OPTICS_HALATION], isp_mono() ? 1u : 0u);
    k = lens_raw_now();
    drv_fxr_lens(k);
    if (k != lens_told) {
        lens_told = k;
        lens_set_name(k, name, sizeof(name));
        log_printf(OMK_LOG_INFO, "fx: lens %s%s", k ? name : "none", k ? " on the stills (the phase raw)" : "");
    }
}

void fxphase_service(u32 now, int busy)
{
    if (!on)
        return;
    fxphase_look();                         /* also when the tables in force change without the module's call */
    drv_fxr_service(now, busy);
}

int fxphase_plain(void)
{
    return on && plain;
}

#endif
