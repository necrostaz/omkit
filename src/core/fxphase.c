/* The phase `raw` of the effects' pipeline, core's side (both build kinds; the driver's executor is platform fxraw.c):
 * whether it runs, its programs on the card, the lens's records, the driver's settings, its service.
 *
 * A release build: Bloom and Halation on the image engine in linear light and the lens on the mosaic, with the settings
 * of omk_fxset.h ([optics] effects = on, the default; lens = on, the default - off: no lens, Bloom and Halation stay).
 * The stages: the cells (FXK), each layer (FXD, FXG, FXU: its source above a threshold in the frame's
 * balanced light, its blur on a grid of 16 x 16 pixels, its addition into the small picture M), the mix into the copy
 * (FXM, FXC for the rows outside the area), the development's input swapped to the copy. Bloom's settings are its scale
 * v3 (omk_fxbh.h); Halation is Halation II (omk_fxh2.h): its source the frame's red from the cells before the lens, the
 * red's headroom above white kept, a compact light weighed up, a soft ceiling per plane, neutral on black-and-white
 * tables (the program FXP.DSP next to Bloom's; without it no Halation). The lens on the mosaic (omk_fxlens.h): its
 * stages `lensk` (the kernel: FXH.DSP, FXL.DSP, into the copy; the mix then adds the layers over it in place) and
 * `lensl` (its halo: FXW.DSP and Bloom's programs, before Bloom and Halation); the records of mode raw of the lens
 * tables (lens.c, OMKIT\LENS), the variant the look's lens item chooses; black-and-white tables in force take the
 * variant's black-and-white tables (no lateral colour). The strengths are the look's optics rows (0..5, W's snapshot of
 * the job): a strength 0 - that layer does not run; both 0 and no lens - no phase for the still. The stills of the look
 * without grain take the plain route. No cells' or copy's program on the card - no phase at all.
 *
 * A debug build: the same with [debug] fx_raw = effects (without the key: effects when [optics] effects is on, as a
 * release build), its settings changed by its keys, and the probes of the phase ([debug] fx_raw = lease | copy | mark |
 * cells, one unknown each):
 *   lease - a lease alone (fx_hold bytes, default the copy's: 456 blocks), taken at the step before the first development
 *           and held through both, given back after the last;
 *   copy  - the copy of the RAW by the image engine (OMKIT\DSP\FXC.DSP) into the lease, then the development's input
 *           swapped to it (fx_swap = off: the copy made, the input not swapped);
 *   mark  - copy, then the debug mark: a band of 16 rows of the copy raised (in the JPEG, not in the ORF);
 *   cells - the sums of the RAW's 4 x 4 cells per colour by the engine (OMKIT\DSP\FXK.DSP) into the lease, held to the
 *           step after the development for the dump; no copy, no swap (the probe R7: the engine's time).
 * The keys of `effects`: fx_bloom = thr, cap, margin, E, sigma1, sigma2, w1, w2 (permille of the range, codes, px of the
 * pyramid's levels 1 and 2, their weights in permille), fx_bloom_sigma = 5 sigmas of level 0 (px, strengths 1..5),
 * fx_bloom_gain = 5 gains (1/10000); fx_halo2 = thr, margin, E, ring, depth, sm, mref, bmax (permille of the range, codes,
 * the emission 0..15, the inner sigma and the ring's depth in permille, the weight's sigma in px, its reference in
 * permille of a clipped cell's emission, its most 1..64), fx_halo2_sigma = 5 outer sigmas, fx_halo2_gain = 5 gains,
 * fx_halo2_ring, fx_halo2_core = the ring's and the warm core's colour R, G, B, fx_halo2_cap = the caps R, G, B
 * (permille of white); fx_black (auto, the default - the frame's own per channel from the RAW's descriptor, 256 when not
 * plausible; or a black in codes for all channels), fx_white (4095); fx_mark = on - the debug mark too (after the mix);
 * fx_lens = off | on | kernel | layer (without the key [optics] lens's, as a release build's: both stages; one alone
 * is a probe, not the lens's light), fx_lens_set = <type>,<variant 1..4> for every still. Every job's step R logs the frame's black
 * (`black R Gr Gb B`) whatever the mode: the probe of it against the ORF's BlackLevel2.
 * The keys of all modes: fx_plain = off | on - the probes' stills of the look with no grain take the stock plain route
 * with the phase (`effects`: always); fx_dump = 0..8 - stills whose bands are written to OMKIT\FX (fx_dump_rows rows of
 * the copy at a quarter, the middle and three quarters of the area, default 8, and the cells' rows under them in M0 and
 * M: copied into an arena block before the lease's return, written when the camera does not use the card; the PC's
 * model compares them with the ORF); fx_lines - rows a request of the engine (the probes; `cells`: rows of cells);
 * fx_trace = on - a debug line at each step of W, R and F and before and after each request of the engine, in the RAM log
 * at once (it outlives a reset: a still that stops the camera before R's record is logged). Not with [debug] fx_probe or
 * mem_probe (the same crumb words; the probe's step and the phase's take the same place).
 *
 * A debug build's read-only probes of the pipeline ([debug] fx_probe = read; platform fxprobe.c) are set up here too, in
 * place of the phase. */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_dsp.h"
#include "omk_fx.h"
#include "omk_fxset.h"
#include "omk_look.h"
#include "omk_lens.h"
#include "omk_isp.h"
#include "omk_fxlens.h"

enum { MODE_OFF, MODE_LEASE, MODE_COPY, MODE_MARK, MODE_CELLS, MODE_EFFECTS };

#ifdef OMK_DEBUG
#define DUMP_ROWS 8                         /* rows of the copy a band (fxraw.h: 3 bands): ~260 KB of arena */
#define DUMP_MAX 8
#endif

static u32 on, plain, effects, tried, lens_told = ~0u;

/* A key of the CPU's optics layer (core 1.46 and before): [optics] other than effects and lens, or a set
 * [optics.<name>] of its test schedule */
static int old_key(const char *section, const char *key)
{
    static const char set[] = "optics.";
    u32 k;

    if (str_ieq(section, "optics"))
        return !str_ieq(key, "effects") && !str_ieq(key, "lens");
    for (k = 0; set[k] && (section[k] | 0x20) == set[k]; k++)
        ;
    return !set[k];
}

/* The optics layer's keys in OMKIT.INI: one line for all of them, none read (the effects' settings are fixed) */
static void old_keys(void)
{
    const char *s, *q, *v, *sec = "", *key = "";
    u32 i, n = 0;

    for (i = 0; i < cfg_count(); i++) {
        cfg_entry(i, &s, &q, &v);
        if (old_key(s, q) && !n++) {
            sec = s;
            key = q;
        }
    }
    if (n)
        log_printf(OMK_LOG_WARN, "config: %u keys of the optics layer are no longer read (the first: [%s] %s); [optics] "
                   "has effects and lens alone", n, sec, key);
}

/* [optics] effects (on by default): the effects in RAW, a release build's one switch */
static int effects_key(void)
{
    return cfg_bool("optics", "effects", 1);
}

/* Whether the phase runs this start and how: the one condition of both build kinds. A release build's effects run with
 * [optics] effects on; a debug build's mode is [debug] fx_raw's, without that key the release build's */
static u32 fxphase_wanted(void)
{
#ifdef OMK_DEBUG
    const char *t = cfg_str("debug", "fx_raw", 0);
    u32 mode;

    if (!t)
        t = effects_key() ? "effects" : "off";
    if (str_ieq(t, "off"))
        return MODE_OFF;
    mode = str_ieq(t, "lease") ? MODE_LEASE : str_ieq(t, "copy") ? MODE_COPY : str_ieq(t, "mark") ? MODE_MARK :
           str_ieq(t, "cells") ? MODE_CELLS : str_ieq(t, "effects") ? MODE_EFFECTS : MODE_OFF;
    if (!mode) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw = %s unknown (off, lease, copy, mark, cells, effects): off", t);
        return MODE_OFF;
    }
    if (!str_ieq(cfg_str("debug", "fx_probe", "off"), "off") || !str_ieq(cfg_str("debug", "mem_probe", "off"), "off")) {
        /* said when fx_raw was asked for; by default the probe simply takes the place */
        log_printf(cfg_str("debug", "fx_raw", 0) ? OMK_LOG_WARN : OMK_LOG_DEBUG, "fx: fx_raw off (fx_probe or mem_probe "
                   "on: the same crumbs and step)");
        return MODE_OFF;
    }
    return mode;
#else
    return effects_key() ? MODE_EFFECTS : MODE_OFF;
#endif
}

/* A program of the phase from OMKIT\DSP into its slot (dsp_prog_load: kept for good): 0, or its code (logged) */
static int prog_load(drv_fxr_prog *g, const char *file, u32 par, u32 res, u32 magic, u32 lines)
{
    dsp_prog_blocks b;
    int rc = dsp_prog_load(file, par, res, 0, &b);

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

/* 1 - a program's file is on the card (OMKIT\DSP; not said) */
static int prog_there(const char *file)
{
    char path[OMK_PATH_MAX];
    void *fp;

    if (omk_path(path, "DSP", file) || !(fp = drv_fopen(path, "r")))
        return 0;
    drv_fclose(fp);
    return 1;
}

/* The effects' programs: the cells, the copy and the mix, Bloom's three, Halation II's FXP (c->ready by what loaded).
 * Without the cells', the copy's or the mix's file on the card nothing is loaded and nothing said: no stage could run
 * (the caller says it once) */
static void effects_progs(drv_fxr_cfg *c)
{
    if (!prog_there(FXK_FILE) || !prog_there(FXC_FILE) || !prog_there(FXM_FILE))
        return;
    if (!prog_load(&c->pg[FXR_P_CELLS], FXK_FILE, FXK_PAR, FXK_RES, FXK_MAGIC, FXK_LINES))
        c->ready |= FX_BIT(FX_CELLS);
    if (!prog_load(&c->pg[FXR_P_COPY], FXC_FILE, FXC_PAR, FXC_RES, FXC_MAGIC, FXC_LINES) &&
        !prog_load(&c->pg[FXR_P_MIX], FXM_FILE, FXM_PAR, FXM_RES, FXM_MAGIC, FXM_LINES))
        c->ready |= FX_BIT(FX_MIX_STAGE);
    if (!prog_load(&c->pg[FXR_P_L0 + FXBH_FXD], FXD_FILE, FXD_PAR, FXSET_RES_LAYER, FXD_MAGIC, 1) &&
        !prog_load(&c->pg[FXR_P_L0 + FXBH_FXG], FXG_FILE, FXG_PAR, FXSET_RES_LAYER, FXG_MAGIC, 1) &&
        !prog_load(&c->pg[FXR_P_L0 + FXBH_FXU], FXU_FILE, FXU_PAR, FXSET_RES_LAYER, FXU_MAGIC, 1))
        c->ready |= FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION);
    if ((c->ready & FX_BIT(FX_HALATION)) &&
        prog_load(&c->pg[FXR_P_FXP], FXP_FILE, 4u * FXH2_FXP_WORDS, FXSET_RES_LAYER, FXP_MAGIC, 1))
        c->ready &= ~FX_BIT(FX_HALATION);   /* Halation II without its program: no Halation */
}

/* The lens on the mosaic, its stages c->lens (FX_BIT of FX_LENSK, FX_LENSL): the records of mode raw (lens.c) and the
 * stages' programs (c->ready by what loaded). The sets (variants) read (0 - none: c->lens 0, said) */
static u32 lens_load(drv_fxr_cfg *c)
{
    u32 n =lens_raw_read(c->lens_rec, c->lens_crc, DRV_LENS_SETS);

    if (!n) {
        log_printf(OMK_LOG_WARN, "fx: no lens table with records of mode raw in OMKIT\\LENS: no lens");
        c->lens = 0;
        return 0;
    }
    if ((c->lens & FX_BIT(FX_LENSL)) && !prog_load(&c->pg[FXR_P_FXW], FXW_FILE, FXLENS_FXW_BYTES, FXLENS_RES, FXW_MAGIC,
                                                    1) && (c->ready & FX_BIT(FX_BLOOM)))
        c->ready |= FX_BIT(FX_LENSL);
    /* a level on M (FXGM, FXA) or a ring (FXO, FXA): missing, a record with such a level refused at its still, the
     * others go */
    if ((c->ready & FX_BIT(FX_LENSL)) &&
        prog_load(&c->pg[FXR_P_FXA], FXA_FILE, FXLENS_FXA_BYTES, FXSET_RES_LAYER, FXA_MAGIC, 1) == 0) {
        prog_load(&c->pg[FXR_P_FXGM], FXGM_FILE, FXLENS_FXGM_BYTES, FXSET_RES_LAYER, FXGM_MAGIC, 1);
        prog_load(&c->pg[FXR_P_FXO], FXO_FILE, FXLENS_FXO_BYTES, FXSET_RES_LAYER, FXO_MAGIC, 1);
    }
    if ((c->lens & FX_BIT(FX_LENSK)) && !prog_load(&c->pg[FXR_P_FXH], FXH_FILE, FXLENS_FXH_BYTES, FXLENS_RES, FXH_MAGIC,
                                                    1) &&
        !prog_load(&c->pg[FXR_P_FXL], FXL_FILE, FXLENS_FXL_BYTES, FXLENS_RES, FXL_MAGIC, 1) &&
        (c->ready & FX_BIT(FX_MIX_STAGE))) {
        c->ready |= FX_BIT(FX_LENSK);
        /* not on the card (no warning: it may be missing): a record without a kernel goes by FXH and FXL (the same
         * copy, 0.2 s longer) */
        if (prog_there(FXB_FILE))
            prog_load(&c->pg[FXR_P_FXB], FXB_FILE, FXLENS_FXB_BYTES, FXLENS_RES, FXB_MAGIC, FXB_LINES);
    }
    c->stages |= c->lens;
    return n;
}

/* The effects' settings (omk_fxset.h; Bloom's scale v3, omk_fxbh.h; Halation II, omk_fxh2.h): a release build's, a
 * debug build's before its keys */
static const fxbh_set bloom_v3 = FXBH_BLOOM_V3;
static const fxh2_set halation_ii = FXH2_DEFAULT;

static void effects_cfg(drv_fxr_cfg *c)
{
    mem_copy(&c->bloom, &bloom_v3, sizeof(bloom_v3));
    mem_copy(&c->h2set, &halation_ii, sizeof(halation_ii));
    c->black = FXSET_BLACK_AUTO ? DRV_FXR_BLACK_AUTO : 256;
    c->white = FXSET_WHITE;
    c->plain = FXSET_PLAIN;
    c->swap = FXSET_SWAP;
    c->wait_ms = FXSET_WAIT_MS;
    c->stages = FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION) | FX_BIT(FX_MIX_STAGE);
    c->ready = FX_BIT(FX_MARK);             /* (the CPU's stage: a release build's plan never takes it) */
    c->lens = FXSET_LENS && cfg_bool("optics", "lens", 1) ? FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL) : 0;
}

#ifdef OMK_DEBUG

/* [debug] fx_lens over [optics] lens (effects_cfg's c->lens): its stages, then the records and programs (lens_load);
 * fx_lens_set */
static void lens_keys(drv_fxr_cfg *c)
{
    const char *t = cfg_str("debug", "fx_lens", c->lens ? "on" : "off"), *v;
    char type[16];
    u32 n, k, set;

    c->lens = str_ieq(t, "on") ? FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL) : str_ieq(t, "kernel") ? FX_BIT(FX_LENSK) :
              str_ieq(t, "layer") ? FX_BIT(FX_LENSL) : 0;
    if (!c->lens) {
        if (!str_ieq(t, "off"))
            log_printf(OMK_LOG_WARN, "fx: fx_lens = %s unknown (off, on, kernel, layer): off", t);
        return;
    }
    n = lens_load(c);
    if (!n)
        return;
    v = cfg_str("debug", "fx_lens_set", 0);
    if (v) {
        for (k = 0; v[k] && v[k] != ',' && k < sizeof(type) - 1; k++)
            type[k] = v[k];
        type[k] = 0;
        if (type[0] && v[k] == ',' && v[k + 1] >= '1' && v[k + 1] <= '0' + OMK_LENS_VARIANTS && !v[k + 2]) {
            set = lens_raw_find(type, (u32)(v[k + 1] - '0'));
            if (!set)                       /* read, but not on the card: every still's lens refused, as the look's */
                log_printf(OMK_LOG_WARN, "fx: fx_lens_set = %s: not on the card (no such table or variant in "
                           "OMKIT\\LENS): every still's lens refused", v);
            lens_raw_force(set ? set : DRV_LENS_ABSENT);
        } else {
            log_printf(OMK_LOG_WARN, "fx: fx_lens_set = %s: not a type and variant read (<type>,<1..%u>): the look's "
                       "choice", v, OMK_LENS_VARIANTS);
        }
    }
    log_printf(OMK_LOG_WARN, "fx: the lens on the mosaic (debug): %s%s, %u variants; %s", c->lens == FX_BIT(FX_LENSK) ?
               "the kernel alone" : c->lens == FX_BIT(FX_LENSL) ? "the layer alone" : "kernel and layer",
               (c->ready & c->lens) == c->lens ? "" : " - NO PROGRAM for a stage: every still's lens refused", n,
               v && lens_raw_now()
               ? "every still: fx_lens_set" : "the look's lens item");
}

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

/* Halation II's settings (omk_fxh2.h) from their keys over its defaults: fx_halo2 = thr, margin, E, ring, depth, sm,
 * mref, bmax; fx_halo2_sigma, fx_halo2_gain = 5 each; fx_halo2_ring, fx_halo2_core = the colours R, G, B; fx_halo2_cap =
 * the caps R, G, B */
static int h2_keys(drv_fxr_cfg *c)
{
    fxh2_set *s = &c->h2set;
    u16 v[8];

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

/* Halation II's settings to the log (each key's values; the black-and-white tables') */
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

/* The layers' settings from their keys over their defaults (effects_cfg) */
static int layer_keys(drv_fxr_cfg *c)
{
    fxbh_set *b = &c->bloom;
    u16 v[8];
    int n;

    v[0] = b->thr, v[1] = b->cap, v[2] = b->margin, v[3] = b->e, v[4] = b->sigma1, v[5] = b->sigma2, v[6] = b->w1;
    v[7] = b->w2;
    if (list_u16("fx_bloom", v, 8) < 0)
        return -1;
    b->thr = v[0], b->cap = v[1], b->margin = v[2], b->e = v[3], b->sigma1 = v[4], b->sigma2 = v[5], b->w1 = v[6];
    b->w2 = v[7];
    n = list_u16("fx_bloom_sigma", b->sigma, 5) | list_u16("fx_bloom_gain", b->gain, 5);
    if (n < 0 || h2_keys(c))
        return -1;
    if (!str_ieq(cfg_str("debug", "fx_black", "auto"), "auto")) {
        n = cfg_int("debug", "fx_black", 256);
        c->black = n < 0 || n > 1023 ? 256 : (u32)n;
    }
    n = cfg_int("debug", "fx_white", FXSET_WHITE);
    c->white = n < 1024 || n > 4095 ? FXSET_WHITE : (u32)n;
    return 0;
}

/* A debug build's settings by its mode and keys (`effects`: over effects_cfg's); 0, or -1 off (said) */
static int debug_cfg(drv_fxr_cfg *c, u32 mode)
{
    fx_geom g = {8384, 5240, 3912, 12, 12, 5184, 3888};    /* the sensor's frame (fxraw.h): the lease alone, the dump */
    const char *t;
    u32 hold, k, lines = (u32)cfg_int("debug", "fx_lines", FXC_LINES), dump = (u32)cfg_int("debug", "fx_dump", 0);

    c->swap = (u32)cfg_bool("debug", "fx_swap", FXSET_SWAP);
    c->trace = (u32)cfg_bool("debug", "fx_trace", 0);
    if (c->trace)
        log_printf(OMK_LOG_WARN, "fx: fx_trace on: every step of W, R and F and every request of the engine to the log");
    c->dump = dump > DUMP_MAX ? DUMP_MAX : dump;
    if (mode == MODE_LEASE) {
        /* the copy's lease as the plan makes it (omk_fx.h: the lead, the copy, the back guard) */
        hold = FX_LEAD + fx_al64(g.pitch * g.rows) + FX_GUARD;
        if (cfg_size("debug", "fx_hold", &hold) < 0 || hold < FX_LEAD + 2 * FX_GUARD || hold > (256u << 20)) {
            log_printf(OMK_LOG_WARN, "fx: fx_hold out of %u..256 MB: off", FX_LEAD + 2 * FX_GUARD);
            return -1;
        }
        c->plain = (u32)cfg_bool("debug", "fx_plain", 0);
        c->hold = hold;
        c->swap = 0;
        c->dump = 0;
    } else if (mode == MODE_EFFECTS) {
        if (layer_keys(c)) {
            log_printf(OMK_LOG_WARN, "fx: fx_bloom, fx_halo2 or their lists not numbers: off");
            return -1;
        }
        if (cfg_bool("debug", "fx_mark", 0))
            c->stages |= FX_BIT(FX_MARK);
        /* a probe of the ways a still goes on without a stage: that stage refused at its start on every still */
        t = cfg_str("debug", "fx_fail", "");
        for (k = 0; t[0] && k < FX_STAGES && !str_ieq(t, fx_stages[k].name); k++)
            ;
        if (t[0] && k < FX_MARK) {
            c->fail = FX_BIT(k);
            log_printf(OMK_LOG_WARN, "fx: fx_fail = %s: the stage refused at its start on every still (a probe)", t);
        } else if (t[0]) {
            log_printf(OMK_LOG_WARN, "fx: fx_fail = %s unknown (cells, lensk, lensl, bloom, halation, mix): none", t);
        }
        /* a probe of the engine's timeout: answers awaited less than they take (the pending request, H3's retries) */
        k = (u32)cfg_int("debug", "fx_wait_ms", FXSET_WAIT_MS);
        if (k != FXSET_WAIT_MS) {
            c->wait_ms = k < 1 ? 1 : k > FXSET_WAIT_MS ? FXSET_WAIT_MS : k;
            log_printf(OMK_LOG_WARN, "fx: fx_wait_ms %u: the engine's answers awaited %u ms, not %u (a probe of the timeout)",
                       k, c->wait_ms, FXSET_WAIT_MS);
        }
    } else {
        c->plain = (u32)cfg_bool("debug", "fx_plain", 0);
        c->stages = mode == MODE_CELLS ? FX_BIT(FX_CELLS) : FX_BIT(FX_MIX_STAGE) | (mode == MODE_MARK ? FX_BIT(FX_MARK) : 0);
        c->ready = FX_BIT(FX_MARK);
        if (!dsp_ready()) {
            log_printf(OMK_LOG_WARN, "fx: the DSP service not started: no program");
        } else if (mode == MODE_CELLS) {
            if (!prog_load(&c->pg[FXR_P_CELLS], FXK_FILE, FXK_PAR, FXK_RES, FXK_MAGIC, 0))
                c->ready |= FX_BIT(FX_CELLS);
        } else if (!prog_load(&c->pg[FXR_P_COPY], FXC_FILE, FXC_PAR, FXC_RES, FXC_MAGIC, 0)) {
            c->ready |= FX_BIT(FX_MIX_STAGE);
        }
        c->pg[FXR_P_COPY].lines = lines < 1 ? 1 : lines > g.rows ? g.rows : lines;
        k = (u32)cfg_int("debug", "fx_lines", FXK_LINES);
        c->pg[FXR_P_CELLS].lines = mode != MODE_CELLS ? FXK_LINES : k < 1 ? 1 : k > g.h / FX_CELL ? g.h / FX_CELL : k;
        c->wait_ms = FXSET_WAIT_MS;
    }
    if (c->dump) {
        c->dump_rows = (u32)cfg_int("debug", "fx_dump_rows", DUMP_ROWS) & ~1u;
        if (c->dump_rows < 2 || c->dump_rows > 64)
            c->dump_rows = DUMP_ROWS;
        /* the most a dump takes (fxraw.h: the header FXR_DUMP_HEAD 640, fxr_dump_max - the copy's bands, planes' rows) */
        c->dump_cap = 640u + 3u * (c->dump_rows * g.pitch + 8u * (c->dump_rows / FX_CELL ? c->dump_rows / FX_CELL : 1u) *
                                   fx_plane_row(&g));
        c->dump_buf = (u32)(uptr)mem_alloc(c->dump_cap);
        if (!c->dump_buf) {
            log_printf(OMK_LOG_WARN, "fx: no memory for the dump's block (%u bytes): no dump", c->dump_cap);
            c->dump = 0;
        }
    }
    return 0;
}

/* A debug build's lines after its setup */
static void debug_log(const drv_fxr_cfg *c, u32 mode)
{
    if (mode == MODE_EFFECTS) {
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): Bloom and Halation on the engine%s, the look's strengths; "
                   "the plain route for the stills without grain; dump %u stills", (c->ready & (FX_BIT(FX_BLOOM) |
                   FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_CELLS))) == (FX_BIT(FX_BLOOM) | FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_CELLS))
                   ? "" : " - NO PROGRAM: nothing runs", c->dump);
        log_printf(OMK_LOG_INFO, "fx: Bloom: threshold %u, ceiling %u, margin %u, E %u, sigma %u %u %u %u %u, pyramid "
                   "%u/%u with sigma %u/%u; gains %u %u %u %u %u", c->bloom.thr, c->bloom.cap, c->bloom.margin,
                   c->bloom.e, c->bloom.sigma[0], c->bloom.sigma[1], c->bloom.sigma[2], c->bloom.sigma[3],
                   c->bloom.sigma[4], c->bloom.w1, c->bloom.w2, c->bloom.sigma1, c->bloom.sigma2, c->bloom.gain[0],
                   c->bloom.gain[1], c->bloom.gain[2], c->bloom.gain[3], c->bloom.gain[4]);
        h2_log(c);
        log_printf(OMK_LOG_INFO, "fx: black %u%s, white %u", c->black == DRV_FXR_BLACK_AUTO ? 256u : c->black,
                   c->black == DRV_FXR_BLACK_AUTO ? " (auto: the frame's own per channel, if plausible)" : "", c->white);
    } else if (mode == MODE_LEASE) {
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): a lease alone of %u bytes, held from the step before the first "
                   "development to the step after the last%s", c->hold, c->plain ? "; the plain route" : "");
    } else if (mode == MODE_CELLS) {
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): cells (the source alone, no copy, no swap), %u rows of cells a "
                   "request%s; dump %u stills%s", c->pg[FXR_P_CELLS].lines, c->ready & FX_BIT(FX_CELLS) ? "" :
                   " - NO PROGRAM: nothing runs", c->dump, c->plain ? "; the plain route" : "");
    } else {
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): %s, input %s, %u rows a request%s; dump %u stills%s",
                   mode == MODE_MARK ? "copy and mark" : "copy", c->swap ? "swapped" : "NOT swapped (the copy alone)",
                   c->pg[FXR_P_COPY].lines, c->ready & FX_BIT(FX_MIX_STAGE) ? "" : " - NO PROGRAM: nothing runs",
                   c->dump, c->plain ? "; the plain route" : "");
    }
}

/* [debug] fx_probe = off | read, fx_before = off | on, fx_nodes (1..16; 16), fx_idle_ms (0..600000; 5000), fx_lease
 * (0..8 MB; 0 - none; needs fx_before: the lease probe B1 at the step before the mask's development): the read-only
 * probes for the effects' pipeline (platform fxprobe.c). Off with [debug] mem_probe on: both keep their crumbs in the
 * same 4 words. The phase is off while the probe is on (fxphase_wanted) */
static u32 probe_on;

static void probe_setup(void)
{
    const char *t = cfg_str("debug", "fx_probe", "off");
    int before = cfg_bool("debug", "fx_before", 0), nodes = cfg_int("debug", "fx_nodes", 16),
        idle = cfg_int("debug", "fx_idle_ms", 5000), rc = -1;
    u32 lease = 0;
    void *m;

    if (str_ieq(t, "off"))
        return;
    if (!str_ieq(t, "read")) {
        log_printf(OMK_LOG_WARN, "fx: fx_probe = %s unknown: off", t);
        return;
    }
    if (!str_ieq(cfg_str("debug", "mem_probe", "off"), "off")) {
        log_printf(OMK_LOG_WARN, "fx: fx_probe off (mem_probe on)");
        return;
    }
    nodes = nodes < 1 ? 1 : nodes > 16 ? 16 : nodes;
    idle = idle < 0 ? 0 : idle > 600000 ? 600000 : idle;
    m = mem_alloc(drv_fx_size());
    if (m)
        rc = drv_fx_setup((u32)before, (u32)nodes, (u32)idle, m, drv_fx_size());
    if (rc) {
        log_printf(OMK_LOG_ERROR, "fx: the probe not set up (%d, %u bytes): off", rc, drv_fx_size());
        mem_free(m);
        return;
    }
    log_printf(OMK_LOG_WARN, "fx: read only probe: W%s; %u nodes, idle %u ms", before ? ", 0190" : "", (u32)nodes,
               (u32)idle);
    if (cfg_size("debug", "fx_lease", &lease) > 0 && lease) {
        if (drv_fx_lease(lease))
            log_printf(OMK_LOG_WARN, "fx: fx_lease = %u not taken (needs fx_before = on, at most 8 MB)", lease);
        else
            log_printf(OMK_LOG_WARN, "fx: lease probe: %u bytes of the image work heap at the step before 0190, taken "
                       "without a wait and given back there (the JPEG's job of a plain still)", lease);
    }
    probe_on = 1;
}

#endif

/* A debug build's keys that want the phase or a probe at start, without a look: [debug] fx_raw given (a probe of the
 * phase's modes; effects too), fx_probe or mem_probe on. A release build: never - the effects are the look's */
int fxphase_early(void)
{
#ifdef OMK_DEBUG
    return cfg_str("debug", "fx_raw", 0) || !str_ieq(cfg_str("debug", "fx_probe", "off"), "off") ||
           !str_ieq(cfg_str("debug", "mem_probe", "off"), "off");
#else
    return 0;
#endif
}

/* At start (main.c, before the modules): the old keys' line; a debug build's early modes set up now */
void fxphase_boot(void)
{
    old_keys();
    if (fxphase_early())
        fxphase_setup();
}

/* After the modules: the effects asked for, nobody owns the look - nothing of them was set up (one line) */
void fxphase_modules(void)
{
    if (!tried && fxphase_wanted() == MODE_EFFECTS)
        log_printf(OMK_LOG_INFO, "fx: effects in RAW not set up: no module owns the look ([optics] effects alone does "
                   "nothing)");
}

/* The look's hooks failed after the setup (look.c): no phase - no step goes in (grain_fx), the strengths are not asked
 * for. The programs and the lens's records stay in the arena (kept for good by their loader), the DSP service stays */
void fxphase_lost(void)
{
    if (!on)
        return;
    on = effects = 0;
    drv_look_rows(0);
    log_printf(OMK_LOG_WARN, "fx: effects in RAW off: the look's hooks not installed (their programs stay in memory "
               "until the restart)");
}

/* Once: the look's owner takes its service (look_enable, before its hooks: the optics rows go in with them), or a debug
 * build's early mode at start */
void fxphase_setup(void)
{
    const u32 need = FX_BIT(FX_CELLS) | FX_BIT(FX_MIX_STAGE);
    drv_fxr_cfg c;
    u32 mode, sets = 0;
    void *m;
    int rc;

    if (tried)
        return;
    tried = 1;
    mode = fxphase_wanted();
    if (!mode) {
#ifdef OMK_DEBUG
        probe_setup();
#endif
        log_diag("fx: the raw phase off");
        return;
    }
    if (!dsp_ready())
        dsp_start();                        /* a release build: the phase is the service's first user */
    mem_set(&c, 0, sizeof(c));
    if (mode == MODE_EFFECTS)
        effects_cfg(&c);
#ifdef OMK_DEBUG
    if (debug_cfg(&c, mode))
        return;
#endif
    if (mode == MODE_EFFECTS) {
        if (!dsp_ready()) {
#ifdef OMK_DEBUG
            log_printf(OMK_LOG_WARN, "fx: the DSP service not started: no program");
#endif
        } else {
            effects_progs(&c);
#ifdef OMK_DEBUG
            lens_keys(&c);
#else
            if ((c.ready & need) == need && c.lens)
                sets = lens_load(&c);
#endif
        }
#ifndef OMK_DEBUG
        if ((c.ready & need) != need) {
            /* without the cells or the copy no stage can run: no phase, no lease for any still */
            log_printf(OMK_LOG_WARN, "fx: effects in RAW off: %s", dsp_ready() ? "their programs (OMKIT\\DSP) not on "
                       "the card or not loaded" : "the DSP service not started");
            return;
        }
        if (c.lens && (c.ready & c.lens) != c.lens)     /* the stills' lens refused (fxraw.c lens_prep) */
            log_printf(OMK_LOG_WARN, "fx: the lens's programs (OMKIT\\DSP: FXW, FXH, FXL) not all on the card or not "
                       "loaded: the stills that ask for a lens get none, refused");
#endif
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
    effects = mode == MODE_EFFECTS;
    if (effects) {
        drv_look_rows(1);                   /* the look's optics rows: their strengths are the effects' */
        fxphase_look();
    }
#ifdef OMK_DEBUG
    (void)need;
    (void)sets;
    debug_log(&c, mode);
#else
    log_printf(OMK_LOG_INFO, "fx: effects in RAW: Bloom%s, Halation%s, lens %s (%u variants); the look's strengths",
               c.ready & FX_BIT(FX_BLOOM) ? "" : " not loaded", c.ready & FX_BIT(FX_HALATION) ? "" : " not loaded",
               !c.lens ? "none" : (c.ready & c.lens) == c.lens ? "on" : "refused (programs)", sets);
#endif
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
        if (k == DRV_LENS_ABSENT)
            log_printf(OMK_LOG_WARN, "fx: lens not on the card (its table in OMKIT\\LENS): the stills without it, "
                       "refused");
        else
            log_printf(OMK_LOG_INFO, "fx: lens %s%s", k ? name : "none", k ? " on the stills (the phase raw)" : "");
    }
}

void fxphase_service(u32 now, int busy)
{
#ifdef OMK_DEBUG
    if (probe_on)
        drv_fx_service(now);
#endif
    if (!on)
        return;
    fxphase_look();                         /* also when the tables in force change without the module's call */
    drv_fxr_service(now, busy);
}

int fxphase_on(void)
{
    return on;
}

int fxphase_plain(void)
{
    return on && plain;
}
