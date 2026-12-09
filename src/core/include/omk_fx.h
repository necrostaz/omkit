/* The effects' pipeline of a still: the table of stages, the planner and the executor - plain C, no firmware call, so
 * that core, the driver's worker task and the host tests (tests/host/test_fx.c) run it as it is.
 *
 * A still's effects are stages of one pipeline in two phases. The phase `raw` runs before the development, on the still's
 * RAW (Bayer, 12 bits, linear light, the black level not taken off): its stages - the lens, Bloom, Halation - read the
 * RAW and write their result into a copy of it in leased memory, and the development is given the copy for its input, so
 * the picture is developed with the effects while the RAW file stays as shot. The phase `frame` runs after the
 * development and has no stage of its own yet: the grain is the development's own (the firmware's grain block blends it
 * at the end of its pass, after the tone, so it comes last by itself).
 *
 * The stages, in their fixed order (the order is the table's, the choice only says which run):
 *   CELLS    source: the sums of every 4 x 4 cell per colour of the mosaic -> M0 (a small picture of 4 planes)
 *   LENSK    kernel: the lens's kernel on the mosaic, RAW -> the copy (it writes the result itself; omk_fxlens.h)
 *   LENSL    layer: the lens's halo: M0 := the light the lens keeps (in place, as the kernel keeps it in the copy),
 *            M = M0 + the halo
 *   BLOOM    layer: M += Bloom's addition (its source: M, the light after the lens)
 *   HALATION layer: M += Halation's addition (its source: M after Bloom)
 *   MIX      mix: the copy = (the copy after LENSK, in place, else the RAW) + the 4x enlarged M - M0, clipped to 12
 *            bits; with no layer a plain copy of the RAW (the first program of the phase: the probe of the development's
 *            input)
 *   MARK     a debug build's probe: a band of the copy raised, so the developed picture shows it and the RAW file not
 * A layer never knows the picture or another layer: it reads M and adds to it. The copy is written by one stage alone
 * (LENSK, or MIX), the development's input is swapped only when it is whole.
 *
 * Plan (fx_plan_make): the stages asked for (the still's settings, taken when its job is made), less those without their
 * program or tables; a layer needs CELLS, and something has to write the copy (LENSK or MIX). The working memory is laid
 * out in one leased block: the copy, then M0 and M (only with a layer), then one scratch area that each stage in turn
 * reuses. The lease is taken from the firmware's image work heap only when, after it, the heap keeps the reserve the
 * still's own buffers and the playback take later with a wait without a deadline (fx_reserve): otherwise no stage runs
 * (the still is developed without the effects, a warning).
 *
 * Run (fx_run): the stages one by one through the caller's ops; a stage that fails is left out, the others go on - the
 * copy's writer failing ends the phase without the swap (the still without the effects). The swap is the caller's (one
 * word of the job), and so is the lease's return: both at the one end of the step, also after a failure. */
#ifndef OMK_FX_H
#define OMK_FX_H

#include "omk_types.h"

enum { FX_RAW, FX_FRAME };                  /* phases */
enum { FX_SOURCE, FX_KERNEL, FX_LAYER, FX_MIX, FX_PROBE };  /* classes */
enum { FX_CELLS, FX_LENSK, FX_LENSL, FX_BLOOM, FX_HALATION, FX_MIX_STAGE, FX_MARK, FX_STAGES };  /* stages = order */

/* What a stage reads and writes (fx_stage.needs) */
#define FX_R_RAW 0x01                       /* the RAW, the developments' input as shot */
#define FX_R_COPY 0x02                      /* the copy (the result) */
#define FX_W_COPY 0x04
#define FX_R_M0 0x08                        /* the small picture of the cells, as the source made it */
#define FX_W_M0 0x10
#define FX_R_M 0x20                         /* the small picture the layers add to */
#define FX_W_M 0x40
#define FX_TABLES 0x80                      /* tables made from the preset (not on the still: at the preset's choice) */
#define FX_DEBUG 0x100                      /* a debug build's stage */

/* The still's geometry in the phase `raw` (the RAW's descriptor): a row of `pitch` bytes holds `width` pixels packed 10 to
 * 16 bytes; `rows` rows; the picture's area w x h at (x, y). The small pictures: a cell of FX_CELL x FX_CELL pixels */
#define FX_CELL 4
typedef struct {
    u32 pitch, width, rows;
    u32 x, y, w, h;
} fx_geom;

/* The stage's working memory, by kind (fx_stage.scratch): none; one plane of the small picture (16 bits); four */
enum { FX_SCR_NONE, FX_SCR_PLANE, FX_SCR_PLANES4 };

typedef struct {
    const char *name;
    u8 phase, cls, scratch;
    u16 needs;
    u16 fast_ms, live_ms;                   /* the engine's time, an estimate: alone ("fast") and next to the live view */
} fx_stage;

/* The table: the estimates are the programs' upper times on the PC's models of the engine (alone, and with the live
 * view's 2.4 us a stream command); the lens's kernel takes 8.6 MB of its scratch, or of M's area when a layer is planned
 * (5 bands, more bands in less), its layer 1.9 MB at most, Bloom's and Halation's grids 0.6 MB, the copy and the small
 * pictures are exact */
static const fx_stage fx_stages[FX_STAGES] = {
    {"cells", FX_RAW, FX_SOURCE, FX_SCR_NONE, FX_R_RAW | FX_W_M0 | FX_W_M, 24, 35},
    {"lensk", FX_RAW, FX_KERNEL, FX_SCR_PLANES4, FX_R_RAW | FX_W_COPY | FX_TABLES, 204, 245},
    {"lensl", FX_RAW, FX_LAYER, FX_SCR_PLANE, FX_R_M0 | FX_W_M0 | FX_W_M | FX_TABLES, 56, 77},
    {"bloom", FX_RAW, FX_LAYER, FX_SCR_PLANES4, FX_R_M | FX_W_M | FX_TABLES, 30, 43},
    {"halation", FX_RAW, FX_LAYER, FX_SCR_PLANES4, FX_R_M | FX_W_M | FX_TABLES, 21, 31},
    {"mix", FX_RAW, FX_MIX, FX_SCR_NONE, FX_R_RAW | FX_R_COPY | FX_W_COPY | FX_R_M0 | FX_R_M, 51, 75},
    {"mark", FX_RAW, FX_PROBE, FX_SCR_NONE, FX_R_COPY | FX_W_COPY | FX_DEBUG, 1, 2},
};

#define FX_BIT(s) (1u << (s))
#define FX_LAYERS (FX_BIT(FX_LENSL) | FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION))
#define FX_EFFECTS (FX_LAYERS | FX_BIT(FX_LENSK))
#define FX_SOURCED FX_LAYERS                /* the stages that read the cells (M0) */
#define FX_JOB_MS 45                        /* a job of the engine at most this long (its deadline 100 ms, x2 margin) */

/* The image work heap: blocks of FX_HEAP_BLOCK bytes. After a lease the heap must keep what the still's own buffers and
 * the playback take later with a wait without a deadline - and they wait holding the heap's lock, which our lease's
 * return needs too: a lease that leaves less could stop the camera for good. The mask route: the mask's plane (373
 * blocks) and the developed picture (560) - measured on the camera, the free blocks at the step before the mask's
 * development and after the picture's (3534 and 2601: 933) - the layer's small picture (70) and the buffer of the pass
 * to the outputs (560, the picture's size), the playback's picture (560: entered while the still is written), and
 * FX_HEAP_MARGIN for what is not known */
#define FX_HEAP_BLOCK 72064u
#define FX_HEAP_MASK 373u
#define FX_HEAP_FRAME 560u
#define FX_HEAP_SMALL 70u
#define FX_HEAP_XFER 560u
#define FX_HEAP_PLAY 560u
#define FX_HEAP_MARGIN 64u
#define FX_RESERVE_BLOCKS (FX_HEAP_MASK + FX_HEAP_FRAME + FX_HEAP_SMALL + FX_HEAP_XFER + FX_HEAP_PLAY + FX_HEAP_MARGIN)
/* The plain route (no mask's development, no developed picture in the heap: the development writes the outputs
 * straight from the RAW): its developments take the outputs alone, at most the size of the heap of the allocator's
 * mode 2 (912 blocks, 65.6 MB: the stock plain still lives in it), the playback's picture and the margin */
#define FX_HEAP_PLAIN 912u
#define FX_RESERVE_PLAIN (FX_HEAP_PLAIN + FX_HEAP_PLAY + FX_HEAP_MARGIN)
#define FX_GUARD 64u
/* The lease's base: the heap gives 128-aligned blocks; the areas start at fx_base() - the first 4 KB boundary past the
 * front guard (the development's input aligned as the firmware's own RAW buffers are; its own need is not known) */
#define FX_ALIGN 4096u
#define FX_LEAD (FX_GUARD + FX_ALIGN)            /* the most fx_base() can be past the lease, with its guard */

static inline uptr fx_base(uptr lease)
{
    return (lease + FX_GUARD + FX_ALIGN - 1u) & ~(uptr)(FX_ALIGN - 1u);
}

enum { FX_ROUTE_MASK, FX_ROUTE_PLAIN };     /* the still's route: with the mask's development (the grain), or without */

static inline u32 fx_reserve(u32 route)
{
    return route == FX_ROUTE_PLAIN ? FX_RESERVE_PLAIN : FX_RESERVE_BLOCKS;
}

/* The still's settings, taken when its job is made: the stages asked for and a value each (a strength, a variant) */
typedef struct {
    u32 stages;                             /* FX_BIT(stage) */
    u16 value[FX_STAGES];
} fx_req;

/* What is ready now: the stages whose program is loaded and whose tables are made (FX_BIT), the free blocks of the image
 * work heap at the step (0xffffffff - not known: no lease), the still's route (FX_ROUTE_*) and whether the build may run
 * a debug stage; est - a stage's estimate by its tables (fast | live << 16, ms; 0 - the table's: the lens's stages by
 * the record's plan) */
typedef struct {
    u32 ready;
    u32 heap_free;
    u32 route;
    u32 debug;
    u32 hsrc;                               /* bytes of Halation's own working memory (II: its source, omk_fxh2.h; 0 -
                                               none), an area of the lease while Halation is planned */
    u32 est[FX_STAGES];
} fx_have;

/* Why a stage asked for is not in the plan */
enum { FX_WHY_NONE, FX_WHY_NOT_READY, FX_WHY_NO_SOURCE, FX_WHY_NO_WRITER, FX_WHY_HEAP, FX_WHY_DEBUG, FX_WHY_GEOM };

typedef struct {
    u32 n;                                  /* stages to run, in order */
    u8 st[FX_STAGES];
    u8 why[FX_STAGES];                      /* per stage asked for and left out: FX_WHY_* */
    u32 left;                               /* FX_BIT of the stages asked for and left out */
    u32 writer;                             /* the stage that writes the copy (FX_LENSK or FX_MIX_STAGE; FX_STAGES - none) */
    u32 effects;                            /* FX_BIT of the effects in the plan (the swap needs one, or `force`) */
    u32 force;                              /* the plan is a probe of the swap itself (MIX or MARK asked for alone) */
    /* the lease: the areas' offsets from fx_base(lease) (bytes, 64-aligned) and the lease's size: FX_LEAD, the areas,
     * the back guard */
    u32 copy, m0, m, scratch, bytes, blocks;
    u32 copy_bytes, plane_bytes, scratch_bytes;
    u32 fast_ms, live_ms, jobs;             /* the estimates of the plan */
    u32 hsrc, hsrc_bytes;                   /* Halation's own working memory (fx_have.hsrc): its offset and bytes */
} fx_plan;

static inline u32 fx_al64(u32 n)
{
    return (n + 63u) & ~63u;
}

/* The small picture as the engine writes it (the source's program FXK): a plane's row - the cells of the whole RAW row
 * from its pixel 0, rounded up to the engine's 32 lanes (5240 pixels: 1310 -> 1312 cells, 2624 bytes; the area's cells
 * from x / FX_CELL on), 16 bits a cell; the area's rows of cells down; a plane's bytes */
#define FX_LANES 32u
static inline u32 fx_plane_row(const fx_geom *g)
{
    return ((g->width + FX_CELL - 1) / FX_CELL + FX_LANES - 1) / FX_LANES * FX_LANES * 2u;
}

static inline u32 fx_plane_bytes(const fx_geom *g)
{
    return fx_al64(fx_plane_row(g) * (g->h / FX_CELL));
}

static inline u32 fx_scratch_bytes(const fx_geom *g, u32 kind)
{
    return kind == FX_SCR_PLANES4 ? 4u * fx_plane_bytes(g) : kind == FX_SCR_PLANE ? fx_plane_bytes(g) : 0;
}

/* The geometry the stages are made for: a whole number of cells inside the rows, 10 pixels to 16 bytes */
static inline int fx_geom_ok(const fx_geom *g)
{
    return g->w && g->h && !(g->w % FX_CELL) && !(g->h % FX_CELL) && !(g->x % 2) && !(g->y % 2) && g->width <= g->pitch / 16u * 10u &&
           g->x + g->w <= g->width && g->y + g->h <= g->rows && !(g->pitch % 16u);
}

/* The heap keeps the route's reserve after a lease of `blocks`: 1 */
static inline int fx_heap_ok(u32 heap_free, u32 blocks, u32 route)
{
    return heap_free != 0xffffffffu && heap_free >= blocks && heap_free - blocks >= fx_reserve(route);
}

static inline void fx_leave(fx_plan *p, u32 s, u32 why)
{
    p->left |= FX_BIT(s);
    p->why[s] = (u8)why;
}

/* The plan of the phase `raw` for the request r, what is ready (h) and the geometry g. 0 - nothing to run (p->left and
 * p->why say why the stages asked for are not there), else the number of stages */
static inline u32 fx_plan_make(const fx_req *r, const fx_have *h, const fx_geom *g, fx_plan *p)
{
    u32 want = r->stages & (FX_BIT(FX_STAGES) - 1u), run, s, k, scr = 0, i;

    for (i = 0; i < sizeof(*p); i++)
        ((u8 *)p)[i] = 0;
    if (!want)
        return 0;
    if (!fx_geom_ok(g)) {
        for (s = 0; s < FX_STAGES; s++)
            if (want >> s & 1)
                fx_leave(p, s, FX_WHY_GEOM);
        return 0;
    }
    run = 0;
    for (s = 0; s < FX_STAGES; s++) {
        if (!(want >> s & 1))
            continue;
        if ((fx_stages[s].needs & FX_DEBUG) && !h->debug)
            fx_leave(p, s, FX_WHY_DEBUG);
        else if (!(h->ready >> s & 1))
            fx_leave(p, s, FX_WHY_NOT_READY);
        else
            run |= FX_BIT(s);
    }
    /* the layers need the source: asked for or not, it runs with them */
    if (run & FX_SOURCED) {
        if (h->ready & FX_BIT(FX_CELLS)) {
            run |= FX_BIT(FX_CELLS);
            p->left &= ~FX_BIT(FX_CELLS);
            p->why[FX_CELLS] = FX_WHY_NONE;
        } else {
            for (s = 0; s < FX_STAGES; s++)
                if (run & FX_SOURCED & FX_BIT(s))
                    fx_leave(p, s, FX_WHY_NO_SOURCE);
            run &= ~FX_SOURCED;
        }
    }
    if (!run)
        return 0;                           /* every stage asked for left out */
    if (run == FX_BIT(FX_CELLS)) {          /* the source alone (a probe of it): no copy, no writer, no swap */
        p->writer = FX_STAGES;
        goto layout;
    }
    /* the writer of the copy: the lens's kernel, else the mix; with layers the mix always */
    if ((run & FX_LAYERS) || !(run & FX_BIT(FX_LENSK)))
        run |= FX_BIT(FX_MIX_STAGE);
    if ((run & FX_BIT(FX_MIX_STAGE)) && !(h->ready & FX_BIT(FX_MIX_STAGE))) {
        for (s = 0; s < FX_STAGES; s++)
            if (run & FX_BIT(s))
                fx_leave(p, s, FX_WHY_NO_WRITER);
        return 0;
    }
    p->left &= ~FX_BIT(FX_MIX_STAGE);
    p->why[FX_MIX_STAGE] = FX_WHY_NONE;
    p->writer = run & FX_BIT(FX_MIX_STAGE) ? FX_MIX_STAGE : FX_LENSK;
    p->effects = run & FX_EFFECTS;
    p->force = !p->effects && (want & (FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_MARK))) != 0;
    if (!p->effects && !p->force) {
        p->writer = 0;
        return 0;                           /* nothing that changes the picture: the step has no work */
    }
layout:
    /* the lease's layout: [guard, up to the 4 KB boundary][hsrc][scratch][M0][M][copy][guard]. The heap gives the
     * lease at the top of its free node, so the copy, the largest area, lies at the top and the scratch at the bottom,
     * where the stages use only its start (the layers' grids, 0.6 MB): a lease of 880 blocks at the heap's top
     * (0xd7adba00, camera) has the bus's 128 MiB bank boundary 0xd8000000 5.3 MB above its start - in the scratch's
     * unused part, so every area the engine and the CPU's window use lies in one bank. Halation II's source (0.56 MB,
     * 8 blocks more) lies below the scratch: the boundary stays in the scratch's unused part, 5.9 MB into the lease */
    p->copy_bytes = p->writer < FX_STAGES ? fx_al64(g->pitch * g->rows) : 0;
    p->plane_bytes = fx_plane_bytes(g);
    for (s = 0; s < FX_STAGES; s++)
        if (run >> s & 1 && fx_scratch_bytes(g, fx_stages[s].scratch) > scr)
            scr = fx_scratch_bytes(g, fx_stages[s].scratch);
    p->scratch_bytes = scr;
    k = 0;
    if ((run & FX_BIT(FX_HALATION)) && h->hsrc) {
        p->hsrc = k;                        /* Halation's own (II), below the scratch: the areas above keep their places */
        p->hsrc_bytes = (h->hsrc + FX_ALIGN - 1u) & ~(FX_ALIGN - 1u);
        k += p->hsrc_bytes;
    }
    if (scr) {
        p->scratch = k;
        k += scr;
    }
    if (run & FX_BIT(FX_CELLS)) {
        p->m0 = k;                          /* 4 planes: R, Gr, Gb, B */
        k += 4u * p->plane_bytes;
    }
    if (run & FX_LAYERS) {
        p->m = k;
        k += 4u * p->plane_bytes;
    }
    if (p->copy_bytes)
        k = (k + FX_ALIGN - 1u) & ~(FX_ALIGN - 1u);   /* the developments' input on a 4 KB boundary, as fx_base */
    p->copy = k;
    k += p->copy_bytes;
    p->bytes = FX_LEAD + k + FX_GUARD;
    p->blocks = (p->bytes + FX_HEAP_BLOCK - 1u) / FX_HEAP_BLOCK;
    if (!fx_heap_ok(h->heap_free, p->blocks, h->route)) {
        for (s = 0; s < FX_STAGES; s++)
            if (run & FX_BIT(s))
                fx_leave(p, s, FX_WHY_HEAP);
        p->writer = 0;
        p->effects = 0;
        p->force = 0;
        return 0;
    }
    for (s = 0; s < FX_STAGES; s++)
        if (run >> s & 1) {
            p->st[p->n++] = (u8)s;
            k = h->est[s] ? h->est[s] >> 16 : fx_stages[s].live_ms;
            p->fast_ms += h->est[s] ? h->est[s] & 0xffffu : fx_stages[s].fast_ms;
            p->live_ms += k;
            p->jobs += (k + FX_JOB_MS - 1u) / FX_JOB_MS;
        }
    return p->n;
}

/* The executor's calls into its caller (the driver's worker on the camera; a model in the host tests). stage: run the
 * jobs of stage s of the plan one at a time - 0 done, else failed (the stage left out); done - FX_BIT of the stages done
 * before it (the mix reads the copy when the kernel made it, else the RAW). swap: the development's input := the copy
 * (lease + p->copy) - 0 done */
typedef struct {
    void *ctx;
    int (*stage)(void *ctx, const fx_plan *p, u32 s, u32 done);
    int (*swap)(void *ctx, const fx_plan *p);
} fx_ops;

typedef struct {
    u32 done, failed, skipped;              /* FX_BIT of the stages */
    u32 swapped;                            /* 1 - the development reads the copy */
} fx_out;

/* Run the plan. A layer that fails is left out (it writes M only by its last job: M stays as before it); the source
 * failing leaves every layer out (M0 and M not made); the writer failing - no swap (the RAW, never written, is developed
 * as shot); the mark failing - the copy stays good. The swap when the writer is done and an effect is (or the plan is a
 * probe of the swap). Returns 1 - swapped */
static inline int fx_run(const fx_plan *p, const fx_ops *o, fx_out *r)
{
    u32 i, s, effects = 0, writer_ok = 0, no_source = 0;

    r->done = r->failed = r->skipped = r->swapped = 0;
    for (i = 0; i < p->n; i++) {
        s = p->st[i];
        if (no_source && fx_stages[s].cls == FX_LAYER) {
            r->skipped |= FX_BIT(s);
            continue;
        }
        if (o->stage(o->ctx, p, s, r->done)) {
            r->failed |= FX_BIT(s);
            if (s == FX_CELLS)
                no_source = 1;
            if (s == p->writer)
                return 0;                   /* the copy not whole: nothing after it is worth running */
            continue;
        }
        r->done |= FX_BIT(s);
        if (FX_EFFECTS & FX_BIT(s))
            effects++;
        if (s == p->writer)
            writer_ok = 1;
    }
    if (writer_ok && (effects || p->force) && !o->swap(o->ctx, p))
        r->swapped = 1;
    return r->swapped;
}

#endif
