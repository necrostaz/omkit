/* The effects' pipeline (src/core/include/omk_fx.h): the table, the plan for every subset of the stages asked for, the
 * lease's layout and the heap's reserve, the executor's ways out of a failure */
#include <stdio.h>
#include <string.h>
#include "omk_fx.h"

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed = 1; } } while (0)

/* The camera's still (the RAW's descriptor on the camera: 0x107, 5240 pixels in 8384 bytes, 5208 x 3912 read, the area
 * 5184 x 3888; its place in the rows here an example) */
static const fx_geom cam = {8384, 5240, 3912, 12, 12, 5184, 3888};
#define ALL ((1u << FX_STAGES) - 1u)
/* The platform's numbers the planner takes through fx_have (firmware 1.100's: src/platform/om5m2/fw1100/fxlease.h, checked
 * there by test_fxprobe.c): the heap's block and the reserves of the mask and the plain route */
#define BLOCK 72064u
#define RES_MASK (373u + 560u + 70u + 560u + 560u + 64u)
#define RES_PLAIN (912u + 560u + 64u)

static void test_table(void)
{
    u32 s, writers = 0;

    for (s = 0; s < FX_STAGES; s++) {
        CHECK(fx_stages[s].phase == FX_RAW);                   /* no stage of the phase frame yet: the grain is stock */
        CHECK(fx_stages[s].name && fx_stages[s].fast_ms <= fx_stages[s].live_ms);
        if (fx_stages[s].needs & FX_W_COPY)
            writers |= FX_BIT(s);
        if (fx_stages[s].cls == FX_LAYER && s != FX_LENSL)
            CHECK((fx_stages[s].needs & (FX_W_M | FX_W_COPY | FX_W_M0)) == FX_W_M);   /* a layer writes M alone */
    }
    /* the lens's layer, the first, also writes M0: the light the lens keeps, so that M - M0, which the mix adds, is the
     * halo and the layers' additions alone (the kernel keeps the same light in the copy) */
    CHECK((fx_stages[FX_LENSL].needs & (FX_W_M | FX_W_COPY | FX_W_M0)) == (FX_W_M | FX_W_M0));
    CHECK(writers == (FX_BIT(FX_LENSK) | FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_MARK)));
    CHECK(fx_stages[FX_CELLS].cls == FX_SOURCE && fx_stages[FX_MIX_STAGE].cls == FX_MIX && (fx_stages[FX_MARK].needs & FX_DEBUG));
    CHECK(fx_geom_ok(&cam));
    {
        fx_geom g = cam;

        g.w = 5182;                                            /* not a whole number of cells */
        CHECK(!fx_geom_ok(&g));
        g = cam;
        g.width = 5241;                                        /* more pixels than the row holds */
        CHECK(!fx_geom_ok(&g));
        g = cam;
        g.y = 30;                                              /* past the rows */
        CHECK(!fx_geom_ok(&g));
    }
}

static u32 plan(u32 want, u32 ready, u32 heap, fx_plan *p)
{
    fx_req r;
    fx_have h;

    memset(&r, 0, sizeof(r));
    memset(&h, 0, sizeof(h));
    r.stages = want;
    h.ready = ready;
    h.heap_free = heap;
    h.block = BLOCK;
    h.reserve = RES_MASK;
    h.debug = 1;
    h.hsrc = 0;
    return fx_plan_make(&r, &h, &cam, p);
}

static int has(const fx_plan *p, u32 s)
{
    u32 i;

    for (i = 0; i < p->n; i++)
        if (p->st[i] == s)
            return 1;
    return 0;
}

static void test_plans(void)
{
    fx_plan p;
    u32 plane = 1312 * 2 * 972;             /* the engine's rows of cells: 5240 pixels -> 1312 cells (FXK) */

    CHECK(plane % 64 == 0 && fx_plane_bytes(&cam) == plane);
    CHECK(plan(0, ALL, 4096, &p) == 0 && p.left == 0);
    /* the probe of the swap: the mix alone, a plain copy */
    CHECK(plan(FX_BIT(FX_MIX_STAGE), ALL, 4096, &p) == 1 && p.st[0] == FX_MIX_STAGE && p.force && !p.effects);
    CHECK(p.copy == 0 && p.copy_bytes == 8384u * 3912u && !p.m0 && !p.m && !p.scratch);
    CHECK(p.bytes == FX_LEAD + 8384u * 3912u + FX_GUARD && p.blocks == 456);
    CHECK(fx_base(0xdb64e380u) == 0xdb64f000u && fx_base(0xdb64f000u) == 0xdb650000u && 0x1000 <= FX_LEAD);
    /* the mark: the copy and the band */
    CHECK(plan(FX_BIT(FX_MARK), ALL, 4096, &p) == 2 && p.st[0] == FX_MIX_STAGE && p.st[1] == FX_MARK && p.force);
    /* the source alone (its probe): no copy */
    CHECK(plan(FX_BIT(FX_CELLS), ALL, 4096, &p) == 1 && p.writer == FX_STAGES && !p.copy_bytes && p.m0 == 0);
    CHECK(p.bytes == FX_LEAD + 4 * plane + FX_GUARD);
    /* Bloom: the source, the layer, the mix; Bloom and Halation - in the order of the table */
    CHECK(plan(FX_BIT(FX_BLOOM), ALL, 4096, &p) == 3 && p.st[0] == FX_CELLS && p.st[1] == FX_BLOOM &&
          p.st[2] == FX_MIX_STAGE && p.writer == FX_MIX_STAGE && p.effects == FX_BIT(FX_BLOOM) && !p.force);
    CHECK(plan(FX_BIT(FX_HALATION) | FX_BIT(FX_BLOOM), ALL, 4096, &p) == 4 && p.st[1] == FX_BLOOM && p.st[2] == FX_HALATION);
    CHECK(p.scratch == 0 && p.m0 == 4 * plane && p.m == p.m0 + 4 * plane && p.copy == (p.m + 4 * plane + 4095) / 4096 * 4096);
    CHECK(p.scratch_bytes == 4 * plane && p.bytes == FX_LEAD + p.copy + p.copy_bytes + FX_GUARD && p.blocks == 880);
    /* the lens's kernel alone writes the copy itself; it needs no cells */
    CHECK(plan(FX_BIT(FX_LENSK), ALL, 4096, &p) == 1 && p.st[0] == FX_LENSK && p.writer == FX_LENSK);
    CHECK(!p.m && !p.m0 && p.scratch_bytes == 4 * plane && p.copy == (4 * plane + 4095) / 4096 * 4096);
    /* everything: the mix writes the copy after the kernel */
    CHECK(plan(FX_EFFECTS, ALL, 4096, &p) == 6 && p.writer == FX_MIX_STAGE && p.st[5] == FX_MIX_STAGE);
    CHECK(p.fast_ms == 24 + 204 + 56 + 30 + 21 + 51 && p.live_ms == 35 + 245 + 77 + 43 + 31 + 75);
    CHECK(p.jobs == 1 + 6 + 2 + 1 + 1 + 2);
    {   /* the lens's stages by the record's plan (fast | live << 16): the sums and the jobs by them */
        fx_req r;
        fx_have h = {ALL, 4096, BLOCK, RES_MASK, 1, 0, {0}};

        memset(&r, 0, sizeof(r));
        r.stages = FX_EFFECTS;
        h.est[FX_LENSL] = 131u | 156u << 16;
        h.est[FX_LENSK] = 31u | 38u << 16;
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 6 && p.fast_ms == 24 + 31 + 131 + 30 + 21 + 51);
        CHECK(p.live_ms == 35 + 38 + 156 + 43 + 31 + 75 && p.jobs == 1 + 1 + 4 + 1 + 1 + 2);
    }
    /* not ready: left out with its reason, the rest goes */
    CHECK(plan(FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION), ALL & ~FX_BIT(FX_HALATION), 4096, &p) == 3 && !has(&p, FX_HALATION));
    CHECK(p.left == FX_BIT(FX_HALATION) && p.why[FX_HALATION] == FX_WHY_NOT_READY);
    /* no source: the layers out, the kernel alone writes the copy; no writer: everything out */
    CHECK(plan(FX_BIT(FX_BLOOM) | FX_BIT(FX_LENSL), ALL & ~FX_BIT(FX_CELLS), 4096, &p) == 0);
    CHECK(p.why[FX_BLOOM] == FX_WHY_NO_SOURCE && p.why[FX_LENSL] == FX_WHY_NO_SOURCE);
    CHECK(plan(FX_BIT(FX_BLOOM) | FX_BIT(FX_LENSK), ALL & ~FX_BIT(FX_CELLS), 4096, &p) == 1 && p.writer == FX_LENSK &&
          p.why[FX_BLOOM] == FX_WHY_NO_SOURCE);
    CHECK(plan(FX_BIT(FX_BLOOM), ALL & ~FX_BIT(FX_MIX_STAGE), 4096, &p) == 0 && p.why[FX_BLOOM] == FX_WHY_NO_WRITER);
    /* a debug stage in a release build */
    {
        fx_req r;
        fx_have h = {ALL, 4096, BLOCK, RES_MASK, 0, 0, {0}};

        memset(&r, 0, sizeof(r));
        r.stages = FX_BIT(FX_MARK);
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 0 && p.why[FX_MARK] == FX_WHY_DEBUG);
    }
    /* the heap: the reserve kept after the lease, or nothing at all */
    CHECK(plan(FX_BIT(FX_BLOOM), ALL, 880 + RES_MASK, &p) == 3);
    CHECK(plan(FX_BIT(FX_BLOOM), ALL, 874 + RES_MASK, &p) == 0 && p.why[FX_BLOOM] == FX_WHY_HEAP &&
          p.why[FX_CELLS] == FX_WHY_HEAP && !p.writer);
    CHECK(plan(FX_BIT(FX_BLOOM), ALL, 0xffffffffu, &p) == 0 && p.why[FX_BLOOM] == FX_WHY_HEAP);
    CHECK(plan(FX_EFFECTS, ALL, 3534, &p) > 0);                   /* the camera's heap before the mask's development */
    {
        fx_req r;
        fx_have h = {ALL, 880 + RES_PLAIN, BLOCK, RES_PLAIN, 1, 0, {0}};

        memset(&r, 0, sizeof(r));
        r.stages = FX_BIT(FX_BLOOM);
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 3);          /* the plain route keeps less */
    }
    /* Halation II's source (omk_fxh2.h: 3 planes of D, 562176 bytes): its own area at the lease's bottom, below the
     * scratch, while Halation is planned - 8 blocks more; none for Bloom alone */
    {
        fx_req r;
        fx_have h = {ALL, 4096, BLOCK, RES_MASK, 1, 562176u, {0}};
        fx_plan q;

        memset(&r, 0, sizeof(r));
        r.stages = FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION);
        CHECK(plan(r.stages, ALL, 4096, &q) == 4 && !q.hsrc_bytes);
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 4 && p.hsrc == 0 && p.hsrc_bytes == 565248u &&
              p.scratch == q.scratch + 565248u && p.m0 == q.m0 + 565248u && p.blocks == q.blocks + 8u &&
              p.blocks == 888u);
        h.heap_free = 888 + RES_MASK;
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 4);
        h.heap_free = 887 + RES_MASK;
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 0 && p.why[FX_HALATION] == FX_WHY_HEAP);
        r.stages = FX_BIT(FX_BLOOM);
        h.heap_free = 4096;
        CHECK(fx_plan_make(&r, &h, &cam, &p) == 3 && !p.hsrc_bytes && p.blocks == 880u);
    }
    /* a bad geometry */
    {
        fx_req r;
        fx_have h = {ALL, 4096, BLOCK, RES_MASK, 1, 0, {0}};
        fx_geom g = cam;

        g.h = 3887;
        memset(&r, 0, sizeof(r));
        r.stages = FX_BIT(FX_BLOOM);
        CHECK(fx_plan_make(&r, &h, &g, &p) == 0 && p.why[FX_BLOOM] == FX_WHY_GEOM);
    }
}

/* Every subset asked for, everything ready, the heap ample: the plan's rules */
static void test_subsets(void)
{
    fx_plan p;
    u32 want, i, k, n;

    for (want = 1; want <= ALL; want++) {
        n = plan(want, ALL, 4096, &p);
        for (i = 1; i < n; i++)
            CHECK(p.st[i - 1] < p.st[i]);                      /* the table's order */
        for (i = 0; i < n; i++)
            CHECK(want >> p.st[i] & 1 || p.st[i] == FX_CELLS || p.st[i] == FX_MIX_STAGE);   /* added: source, writer */
        if (!n) {
            CHECK(!(want & (FX_EFFECTS | FX_BIT(FX_MIX_STAGE) | FX_BIT(FX_MARK) | FX_BIT(FX_CELLS))));
            continue;
        }
        CHECK(!(want & FX_EFFECTS) || p.effects == (want & FX_EFFECTS));
        if (p.effects & FX_SOURCED)
            CHECK(has(&p, FX_CELLS));
        if (p.effects & FX_LAYERS)
            CHECK(has(&p, FX_MIX_STAGE) && p.writer == FX_MIX_STAGE && p.m);
        if (p.writer < FX_STAGES)
            CHECK(has(&p, p.writer) && p.copy_bytes);
        if (has(&p, FX_MARK))
            for (k = 0; k < n; k++)
                CHECK(p.st[k] <= FX_MARK);
        /* the areas inside the lease, apart from each other */
        CHECK((!p.copy_bytes || p.copy % 4096 == 0) && p.m0 % 64 == 0 && p.m % 64 == 0 && p.scratch % 64 == 0);
        CHECK(p.bytes <= p.blocks * BLOCK && p.blocks * BLOCK - p.bytes < BLOCK);
        CHECK(!p.scratch_bytes || p.scratch == 0);
        CHECK(!p.m0 || p.m0 >= p.scratch_bytes);
        CHECK(!p.m || p.m >= p.m0 + 4 * p.plane_bytes);
        CHECK(p.copy >= (p.m ? p.m + 4 * p.plane_bytes : p.m0 ? p.m0 + 4 * p.plane_bytes : p.scratch_bytes));
        CHECK(FX_LEAD + p.copy + p.copy_bytes + FX_GUARD == p.bytes);
        CHECK(p.left == 0);
    }
}

/* The executor: a stage fails as the test says; what ran, what not, the swap */
typedef struct {
    u32 fail;                                   /* FX_BIT of the stages that fail */
    int swap_rc;
    u32 order[FX_STAGES], n, swaps, mix_done;
} model;

static int m_stage(void *ctx, const fx_plan *p, u32 s, u32 done)
{
    model *m = ctx;

    (void)p;
    if (s == FX_MIX_STAGE)
        m->mix_done = done;
    m->order[m->n++] = s;
    return m->fail >> s & 1 ? -1 : 0;
}

static int m_swap(void *ctx, const fx_plan *p)
{
    model *m = ctx;

    (void)p;
    m->swaps++;
    return m->swap_rc;
}

static u32 run(u32 want, u32 fail, int swap_rc, fx_out *o, model *m)
{
    fx_plan p;
    fx_ops ops;

    memset(m, 0, sizeof(*m));
    m->fail = fail;
    m->swap_rc = swap_rc;
    ops.ctx = m;
    ops.stage = m_stage;
    ops.swap = m_swap;
    CHECK(plan(want, ALL, 4096, &p) > 0);
    return fx_run(&p, &ops, o);
}

static void test_run(void)
{
    fx_out o;
    model m;
    u32 bh = FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION);

    CHECK(run(bh, 0, 0, &o, &m) == 1 && o.swapped && m.swaps == 1 && m.n == 4);
    CHECK(o.done == (bh | FX_BIT(FX_CELLS) | FX_BIT(FX_MIX_STAGE)) && !o.failed && !o.skipped);
    /* a layer fails: left out, the other layer and the mix go, swapped */
    CHECK(run(bh, FX_BIT(FX_BLOOM), 0, &o, &m) == 1 && o.failed == FX_BIT(FX_BLOOM) && (o.done & FX_BIT(FX_HALATION)));
    /* both layers fail: the copy is made but nothing to show - no swap */
    CHECK(run(bh, bh, 0, &o, &m) == 0 && !o.swapped && m.swaps == 0 && (o.done & FX_BIT(FX_MIX_STAGE)));
    /* the source fails: every layer skipped, no swap */
    CHECK(run(bh, FX_BIT(FX_CELLS), 0, &o, &m) == 0 && o.skipped == bh && m.n == 2 && !m.swaps);
    /* the writer fails: nothing after it, no swap */
    CHECK(run(bh | FX_BIT(FX_MARK), FX_BIT(FX_MIX_STAGE), 0, &o, &m) == 0 && m.n == 4 && !m.swaps);
    CHECK(!(o.done & FX_BIT(FX_MARK)) && o.failed == FX_BIT(FX_MIX_STAGE));
    /* the mark fails: the copy is good, swapped */
    CHECK(run(FX_BIT(FX_MARK), FX_BIT(FX_MARK), 0, &o, &m) == 1 && o.failed == FX_BIT(FX_MARK));
    /* the probe of the swap: the mix alone */
    CHECK(run(FX_BIT(FX_MIX_STAGE), 0, 0, &o, &m) == 1 && m.n == 1);
    /* the swap refused */
    CHECK(run(bh, 0, -1, &o, &m) == 0 && !o.swapped && m.swaps == 1);
    /* the kernel with layers: the mix writes; the kernel failing leaves the layers and the mix (from the RAW) */
    CHECK(run(FX_EFFECTS, FX_BIT(FX_LENSK), 0, &o, &m) == 1 && o.failed == FX_BIT(FX_LENSK) && (o.done & bh));
    CHECK(!(m.mix_done & FX_BIT(FX_LENSK)));                    /* the mix told: it reads the RAW */
    CHECK(run(FX_EFFECTS, 0, 0, &o, &m) == 1 && (m.mix_done & FX_BIT(FX_LENSK)));
    CHECK(run(FX_BIT(FX_LENSK), FX_BIT(FX_LENSK), 0, &o, &m) == 0 && !m.swaps);
    /* the source alone: run, never swapped */
    CHECK(run(FX_BIT(FX_CELLS), 0, 0, &o, &m) == 0 && o.done == FX_BIT(FX_CELLS) && !m.swaps);
    /* the mix's source (fx_mix_kernel): the kernel's copy only with the lens's layer done or not planned - a pinhole's
     * kernel writes black over the frame, its layer gives the light back */
    {
        fx_plan p;
        u32 lens = FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL);

        CHECK(plan(FX_EFFECTS, ALL, 4096, &p) > 0);
        CHECK(run(FX_EFFECTS, 0, 0, &o, &m) == 1 && fx_mix_kernel(&p, m.mix_done));          /* all done */
        /* the layer failed - any way: an early refusal (no room, its plan, FXA/FXGM/FXO missing, the window busy for
         * the heights or the zeros, a block's address) or a request (FXW, a level) - the stage returns 1 */
        CHECK(run(FX_EFFECTS, FX_BIT(FX_LENSL), 0, &o, &m) == 1 && o.failed == FX_BIT(FX_LENSL));
        CHECK((m.mix_done & FX_BIT(FX_LENSK)) && !fx_mix_kernel(&p, m.mix_done));            /* the RAW */
        /* the cells failed (FXK's request refused): the lens's layer skipped with Bloom and Halation, the kernel done */
        CHECK(run(FX_EFFECTS, FX_BIT(FX_CELLS), 0, &o, &m) == 1 && (o.skipped & FX_BIT(FX_LENSL)));
        CHECK((m.mix_done & FX_BIT(FX_LENSK)) && !fx_mix_kernel(&p, m.mix_done));            /* the RAW */
        /* the lens alone, its layer failed: the mix makes the plain copy from the RAW - the still as without the lens */
        CHECK(plan(lens, ALL, 4096, &p) > 0);
        CHECK(run(lens, FX_BIT(FX_LENSL), 0, &o, &m) == 1 && !fx_mix_kernel(&p, m.mix_done));
        CHECK(run(lens, 0, 0, &o, &m) == 1 && fx_mix_kernel(&p, m.mix_done));
        /* the kernel alone in the plan (a debug build's fx_lens = kernel): its copy is taken */
        CHECK(plan(FX_BIT(FX_LENSK), ALL, 4096, &p) > 0);
        CHECK(fx_mix_kernel(&p, FX_BIT(FX_LENSK)) && !fx_mix_kernel(&p, 0));
    }
}

int main(void)
{
    test_table();
    test_plans();
    test_subsets();
    test_run();
    if (!failed)
        puts("ok");
    return failed;
}
