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
 * cells).
 *   cells - the sums of the RAW's 4 x 4 cells per colour by the engine (OMKIT\DSP\FXK.DSP) into the lease, held to the
 *           step after the development for the dump; no copy, no swap (the probe R7: the engine's time).
 * Not with [debug] fx_probe or mem_probe (the same crumb words; the probe's step and the phase's take the same place). */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_dsp.h"
#include "omk_fx.h"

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
#define DUMP_ROWS 8                         /* rows of the copy a band (fxraw.h: 3 bands): ~260 KB of arena */
#define DUMP_MAX 8

static u32 on, plain;

void fxphase_setup(void)
{
    const char *t = cfg_str("debug", "fx_raw", "off");
    drv_fxr_cfg c;
    dsp_probe_blocks b;
    fx_geom g = {8384, 5240, 3912, 12, 12, 5184, 3888};
    u32 hold = 0, mode, lines = (u32)cfg_int("debug", "fx_lines", FXC_LINES), dump = (u32)cfg_int("debug", "fx_dump", 0);
    void *m;
    int rc;

    if (str_ieq(t, "off"))
        return;
    mode = str_ieq(t, "lease") ? 1 : str_ieq(t, "copy") ? 2 : str_ieq(t, "mark") ? 3 : str_ieq(t, "cells") ? 4 : 0;
    if (!mode) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw = %s unknown (off, lease, copy, mark, cells): off", t);
        return;
    }
    if (!str_ieq(cfg_str("debug", "fx_probe", "off"), "off") || !str_ieq(cfg_str("debug", "mem_probe", "off"), "off")) {
        log_printf(OMK_LOG_WARN, "fx: fx_raw off (fx_probe or mem_probe on: the same crumbs and step)");
        return;
    }
    mem_set(&c, 0, sizeof(c));
    c.swap = (u32)cfg_bool("debug", "fx_swap", 1);
    c.plain = (u32)cfg_bool("debug", "fx_plain", 0);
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
    } else {
        c.stages = mode == 4 ? FX_BIT(FX_CELLS) : FX_BIT(FX_MIX_STAGE) | (mode == 3 ? FX_BIT(FX_MARK) : 0);
        c.ready = FX_BIT(FX_MARK);
        if (!dsp_ready()) {
            log_printf(OMK_LOG_WARN, "fx: the DSP service not started: no program");
        } else if (mode == 4) {
            if (!(rc = dsp_probe_load(FXK_FILE, FXK_PAR, FXK_RES, 0, &b))) {
                c.ready |= FX_BIT(FX_CELLS);
                c.kprog = b.prog;
                c.kcst = b.cst;
                c.kcst_bytes = b.cst_bytes;
                c.kcst_local = b.cst_local;
                c.kpar = b.par;
                c.kpar_local = b.par_local;
                c.kres_local = b.res_local;
            } else {
                log_printf(OMK_LOG_WARN, "fx: %s not loaded (%d): no cells", FXK_FILE, rc);
            }
        } else if (!(rc = dsp_probe_load(FXC_FILE, FXC_PAR, FXC_RES, 0, &b))) {
            c.ready |= FX_BIT(FX_MIX_STAGE);
            c.prog = b.prog;
            c.cst = b.cst;
            c.cst_bytes = b.cst_bytes;
            c.cst_local = b.cst_local;
            c.par = b.par;
            c.par_local = b.par_local;
            c.res_local = b.res_local;
        } else {
            log_printf(OMK_LOG_WARN, "fx: %s not loaded (%d): no copy", FXC_FILE, rc);
        }
        c.lines = lines < 1 ? 1 : lines > g.rows ? g.rows : lines;
        c.klines = (u32)cfg_int("debug", "fx_lines", FXK_LINES);
        c.klines = mode != 4 ? FXK_LINES : c.klines < 1 ? 1 : c.klines > g.h / FX_CELL ? g.h / FX_CELL : c.klines;
        c.wait_ms = FXC_WAIT_MS;
        c.magic = FXC_MAGIC;
        c.kmagic = FXK_MAGIC;
    }
    if (c.dump) {
        c.dump_rows = (u32)cfg_int("debug", "fx_dump_rows", DUMP_ROWS) & ~1u;
        if (c.dump_rows < 2 || c.dump_rows > 64)
            c.dump_rows = DUMP_ROWS;
        /* the most a dump takes (fxraw.h: the header FXR_DUMP_HEAD 512, fxr_dump_max - the copy's bands, planes' rows) */
        c.dump_cap = 512u + 3u * (c.dump_rows * g.pitch + 8u * (c.dump_rows / FX_CELL ? c.dump_rows / FX_CELL : 1u) *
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
    if (mode == 1)
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): a lease alone of %u bytes, held from the step before the first "
                   "development to the step after the last%s", hold, c.plain ? "; the plain route" : "");
    else if (mode == 4)
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): cells (the source alone, no copy, no swap), %u rows of cells a "
                   "request%s; dump %u stills%s", c.klines, c.ready & FX_BIT(FX_CELLS) ? "" : " - NO PROGRAM: nothing runs",
                   c.dump, c.plain ? "; the plain route" : "");
    else
        log_printf(OMK_LOG_WARN, "fx: raw phase (debug): %s, input %s, %u rows a request%s; dump %u stills%s",
                   mode == 3 ? "copy and mark" : "copy", c.swap ? "swapped" : "NOT swapped (the copy alone)", c.lines,
                   c.ready & FX_BIT(FX_MIX_STAGE) ? "" : " - NO PROGRAM: nothing runs", c.dump,
                   c.plain ? "; the plain route" : "");
}

void fxphase_service(u32 now, int busy)
{
    if (on)
        drv_fxr_service(now, busy);
}

int fxphase_plain(void)
{
    return on && plain;
}

#endif
