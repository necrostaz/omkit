/* The phase `raw` of the effects' pipeline (a debug build's for now; core/fxphase.c, [debug] fx_raw): the executor of
 * omk_fx.h on the camera. The still's development is given a copy of its RAW in leased memory, which the stages write,
 * while the RAW itself - the ORF's data - is never written.
 *
 * Where (all on CPU 0 but H3):
 *   W   - after the planner, the creator's task: the mask route (graindrv.c, the list 0x6038d248, 0x60390190, 0x603902a0)
 *         gets the step R at entry 1 and the step F right after 0x603902a0; the plain route ([debug] fx_plain: the stock
 *         planner 0x6039ef2d's list 0x603a1045, 0x603a105e, 0x603a10be, no mask's development) gets R at entry 1 and F
 *         after 0x603a10be. Only the JPEG's job of a plain still (C+298 1, P+22 0): the ORF's preview job stays stock.
 *   R   - the job's task, before the first development: the wait for the pass of the step before; the descriptor h+36
 *         checked (fxraw.h); the plan (fx_plan_make: the stages asked for, those whose program is loaded, the heap's free
 *         blocks and the route's reserve); the lease (fxprobe.c's checks and call: the heap of mode 1, the top end, no
 *         wait, only while the heap keeps the reserve and neither of its locks is held); the guards; the stages
 *         (fx_run: the copy by the image engine in requests of at most `lines` rows, the debug mark by the CPU through
 *         the firmware's window); the swap: D+0 := fx_base(lease) - after the copy is whole, while D+0 is still the RAW.
 *         A failure before the swap gives the lease back at once (fxr_give).
 *   F   - the job's task, after the last development: the wait for its pass (the mask route's 0x901, the plain route's
 *         0x10be): only then does no pass read the copy. The dump ([debug] fx_dump, the core task writes the copy to the
 *         card while F waits), the guards checked, D+0 back, the lease back (fxr_give).
 *   H3  - the job's cleanup gate (graindrv.c, any CPU): a lease still held (F not run: the job cancelled, a pass ended
 *         badly) is given back here. The passes are over by then (the stock frees its own buffers there too).
 * The one return, fxr_give: D+0 back if it is still ours, then the lease - but never while a request of the engine is
 * pending (given up by our wait, it may still write into the lease): then the lease stays taken for good (an error in
 * the log; the heap keeps the reserve it was leased with).
 *
 * The lease's owner rows (own[]): taken by R under drv_lock (CPU 0), freed by the return (F or H3: h written 0 last). A
 * row's words: the handle, the lease, its base, the RAW's address before the swap, 1 when swapped.
 * The records go into a ring in the arena (uncached); the core task logs them (drv_fxr_service), and writes the dump.
 * The crumbs: the probes' 4 words (drv_probe_crumb, the magic of fxprobe.c's - one of the two runs at a time): kind 4 R,
 * 5 F, 6 H3; phases 1 entered, 2 planned, 3..5 the lease's call and return (fxprobe.c), 6 stages, 7 swapped, 8 the dump,
 * 9 done. */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_fx.h"
#include "fxprobe.h"
#include "fxraw.h"
#include "optprobe.h"

#ifdef OMK_DEBUG

#define H_P 4                               /* P = h+4 */
#define H_REQ 8                             /* P+4: the request C */
#define H_P22 26                            /* u8 P+22: not 0 - a multi-frame job */
#define H_RAW 36                            /* the developments' input descriptor D */
#define H_STEPS 10984                       /* 16 x {fn, the pass's callback, the pass not ended} */
#define H_CANCEL 11318                      /* u16: the job's cancel word (the cancel check's second argument) */
#define H_STEP 11312                        /* u16 the step being run */
#define H_NSTEPS 11314                      /* u16 the number of steps */
#define C_MODE 194
#define C_RAWJPEG 293
#define C_FILETYPE 298
#define FILE_JPEG 1
#define STEPS 16
#define STEP_D248 0x6038d248u               /* the mask route: the first step, */
#define STEP_MASK 0x60390190u               /* the mask's development (0x900), */
#define STEP_M901 0x603902a0u               /* the picture's (0x901) */
#define STEP_1045 0x603a1045u               /* the plain route (0x6039ef2d -> 0x603a1708): the first step, */
#define STEP_105E 0x603a105eu
#define STEP_10BE 0x603a10beu               /* the development straight into the outputs */
#define WIN_NOWAIT 1                        /* the window map's d1 bit 0: no wait for its semaphore */
#define CRUMB_MAGIC 0x42505846u             /* fxprobe.c's "FXPB" */
#define RING 8
#define OWN 2
#define DUMP_WAIT_MS 60000                  /* F's wait for the core task's dump; then it gives up (the core task only
                                               reads the lease: a late read after the return is harmless) */
#define DUMP_ACK_MS 2000
#define DUMP_CHUNK_MAX (256u * 1024)

enum { K_W = 0, K_R = 4, K_F = 5, K_H3 = 6 };   /* the records' kinds (the crumbs' too) */
/* Why a job's phase did not run or ended early (the record's why) */
enum {
    W_NONE, W_JOB, W_LIST, W_ROOM, W_WAIT, W_CPU, W_DESC, W_PLAN, W_LEASE, W_OWN, W_BANK, W_WRITER, W_SWAP, W_PASS,
    W_NOTHING, W_PENDING, W_GUARD, W_INPUT, W_COUNT
};
static const char *const why_text[W_COUNT] = {"", "not the JPEG's job of a plain still", "a list not as known", "no room in "
    "the list", "the step before ended badly", "not on CPU 0", "the RAW's descriptor not as known", "nothing to run",
    "no lease", "no owner row free", "the lease not in one bank of the bus", "the copy not made", "the swap refused (the "
    "input not the RAW's)", "the development's pass ended badly: the lease left for the job's end", "nothing held",
    "a request of the engine pending: the lease kept for good", "a guard of the lease overwritten",
    "the input not ours at the return"};
static const char *const stage_text[FX_STAGES] = {"cells", "lensk", "lensl", "bloom", "halation", "copy", "mark"};

typedef struct {
    u32 h, lease, base, orig, swapped, blocks, bytes, job, t0, planned, done;
    u32 dbytes, dpitch;                     /* what a dump writes from the base: the copy, or the cells' planes */
} fxr_own_t;

typedef struct {
    u32 seq;                                /* 0 while written; the record's number + 1 when done */
    u32 kind, job, h, ticks, cpu, why, detail;
    u32 mode, route, n, e[6];               /* C's mode | RAW+JPEG << 16 | type << 24; W: the list after us */
    u32 desc[5];
    u32 wait_rc, wait_us;                   /* R, F: the wait for the pass before */
    u32 want, planned, left, done, failed, skipped, swapped;
    u32 blocks, bytes, lease, base, orig;
    u32 free0, free1, free2, take_us, give_us;
    u32 st_us[FX_STAGES], reqs, dsp_rc, dsp_out, dsp_res[4];
    u32 guards, dump, dump_ms, dump_crc, held_us, total_us;
    u8 why_s[FX_STAGES];
} fxr_rec_t;

typedef struct {
    u32 on, stages, swap, hold, plain, dump_left;
    u32 ready;                              /* FX_BIT of the stages the phase can run */
    u32 prog, cst, cst_bytes, cst_local, par, par_local, res_local, lines, wait_ms, magic;
    u32 kprog, kcst, kcst_bytes, kcst_local, kpar, kpar_local, kres_local, klines, kmagic;   /* the cells' (FXK) */
    u32 jobs, logged, lost;
    fxr_own_t own[OWN];
    /* the dump: F asks (state 1), the core task writes (2 done, 3 failed), F may give up (abort) */
    u32 d_state, d_abort, d_bus, d_bytes, d_job, d_ms, d_crc, d_err, d_buf, d_chunk, d_head[FXR_H_WORDS];
    drv_dsp_res res;                        /* the engine's answers (here, not on the job task's stack) */
    fx_plan plan;                           /* R's plan (one job in the steps at a time: the job task) */
    fxr_rec_t ring[RING];
} fxr_t;

static u32 fxr_slot[16] __attribute__((aligned(64), section(".data.cpu_shared")));

static volatile fxr_t *fxr(void)
{
    return (volatile fxr_t *)((volatile u32 *)((u32)fxr_slot + DRV_UNCACHED))[0];
}

u32 drv_fw_job_wait(u8 *h);                 /* thunks.s: 0x6038a70c */
u32 drv_fw_job_cancel(u8 *p, u8 *flag);     /* thunks.s: 0x6038a8a5 */
u32 drv_fw_win_map(u32 bus, u32 flags);     /* thunks.s: 0x60411572 */
u32 drv_fw_win_unmap(u32 win);
u32 drv_fx_lease_take(u32 bytes, u32 route, u32 kind, u32 job, const u8 *h, u32 *addr, u32 *w);   /* fxprobe.c */
void drv_fx_lease_give(u32 addr, u32 kind, u32 job, const u8 *h, u32 *w);
const char *drv_fx_lease_why(u32 why);
u32 drv_fx_heap_free(void);
void drv_fx_heap_span(u32 *lo, u32 *hi);
void drv_tramp_fxr_raw(void);               /* thunks.s */
void drv_tramp_fxr_frame(void);

static void crumb(u32 kind, u32 phase, u32 job, const u8 *h)
{
    volatile u32 *c = drv_probe_crumb();

    c[1] = kind << 28 | phase << 24 | (job & 0xffffff);
    c[2] = drv_ticks();
    c[3] = (u32)h;
}

static volatile fxr_rec_t *take(volatile fxr_t *f, u32 kind, const u8 *h)
{
    u32 st = drv_lock(), seq = f->jobs++, i, c = *(const u32 *)(h + H_REQ);
    volatile fxr_rec_t *r;

    drv_unlock(st);
    r = &f->ring[seq % RING];
    r->seq = 0;
    for (i = 1; i < sizeof(fxr_rec_t) / 4; i++)
        ((volatile u32 *)r)[i] = 0;
    r->kind = kind;
    r->job = seq + 1;
    r->h = (u32)h;
    r->ticks = drv_ticks();
    r->cpu = drv_cpu();
    if (fx_dram(c, C_FILETYPE + 1))
        r->mode = *(const u16 *)(c + C_MODE) | (u32)*(const u8 *)(c + C_RAWJPEG) << 16 |
                  (u32)*(const u8 *)(c + C_FILETYPE) << 24;
    for (i = 0; i < 5; i++)
        r->desc[i] = *(const u32 *)(h + H_RAW + 4 * i);
    crumb(kind, 1, r->job, h);
    return r;
}

static void done(volatile fxr_rec_t *r, const u8 *h)
{
    r->seq = r->job;
    crumb(r->kind, 9, r->job, h);
}

/* The JPEG's job of a plain still: the one the phase runs in */
static int jpeg_job(const u8 *h)
{
    u32 c = *(const u32 *)(h + H_REQ);

    return fx_dram(c, C_FILETYPE + 1) && *(const u8 *)(c + C_FILETYPE) == FILE_JPEG && !h[H_P22];
}

static u32 step_fn(const u8 *h, u32 k)
{
    return *(const u32 *)(h + H_STEPS + 12 * k);
}

/* A step at entry k, the entries from k on one down (their words as they are) */
static void insert(u8 *h, u32 n, u32 k, u32 fn)
{
    u32 i;

    for (i = n; i > k; i--) {
        *(u32 *)(h + H_STEPS + 12 * i) = *(const u32 *)(h + H_STEPS + 12 * (i - 1));
        *(u32 *)(h + H_STEPS + 12 * i + 4) = *(const u32 *)(h + H_STEPS + 12 * (i - 1) + 4);
        *(u32 *)(h + H_STEPS + 12 * i + 8) = *(const u32 *)(h + H_STEPS + 12 * (i - 1) + 8);
    }
    *(u32 *)(h + H_STEPS + 12 * k) = fn;
    *(u32 *)(h + H_STEPS + 12 * k + 4) = 0;
    *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;
    *(u16 *)(h + H_NSTEPS) = (u16)(n + 1);
}

static void w_list(volatile fxr_rec_t *r, const u8 *h)
{
    u32 i;

    r->n = *(const u16 *)(h + H_NSTEPS);
    for (i = 0; i < 6 && i < r->n && i < STEPS; i++)
        r->e[i] = step_fn(h, i);
}

/* ---- W ---- */

/* graindrv.c's W after the ART planner, the mask route (the creator's task, CPU 0), the list's n steps: 1 - the phase
 * takes the job: R put at entry 1; the caller puts F right after the development 0x901 (drv_fxr_frame_fn) */
u32 drv_fxr_w(u8 *h, u32 n)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;

    if (!f || !f->on || !h || !jpeg_job(h))
        return 0;
    r = take(f, K_W, h);
    r->route = FX_ROUTE_MASK;
    if (n != 3 || step_fn(h, 0) != STEP_D248 || step_fn(h, 1) != STEP_MASK || step_fn(h, 2) != STEP_M901)
        r->why = W_LIST;
    else if (n + 6 > STEPS)                 /* R, F, the optics steps, the pass to the outputs, the selector's */
        r->why = W_ROOM;
    else
        insert(h, n, 1, (u32)drv_tramp_fxr_raw);
    w_list(r, h);
    done(r, h);
    return !r->why;
}

u32 drv_fxr_frame_fn(void)
{
    return (u32)drv_tramp_fxr_frame;
}

/* graindrv.c's W before the planner (a still of the look with no grain and no optics layer): 1 - the plain route of
 * the phase ([debug] fx_plain): the trampoline calls the stock planner and then drv_fxr_plain_after */
u32 drv_fxr_plain_want(const u8 *h)
{
    volatile fxr_t *f = fxr();

    return f && f->on && f->plain && h && jpeg_job(h);
}

/* thunks.s, after the stock planner 0x6039ef2d (the creator's task): R at entry 1, F after the development 0x10be */
void drv_fxr_plain_after(u8 *h)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    u32 n;

    if (!f || !f->on || !h)
        return;
    r = take(f, K_W, h);
    r->route = FX_ROUTE_PLAIN;
    n = *(const u16 *)(h + H_NSTEPS);
    if (n != 3 || step_fn(h, 0) != STEP_1045 || step_fn(h, 1) != STEP_105E || step_fn(h, 2) != STEP_10BE) {
        r->why = W_LIST;                    /* the planner's other lists (P+25, P+21 2...): the stock's, as they are */
    } else {
        insert(h, n, 1, (u32)drv_tramp_fxr_raw);
        insert(h, n + 1, n + 1, (u32)drv_tramp_fxr_frame);
    }
    w_list(r, h);
    done(r, h);
}

/* ---- the lease's owner rows and the one return ---- */

static volatile fxr_own_t *own_of(volatile fxr_t *f, const u8 *h)
{
    u32 i;

    for (i = 0; i < OWN; i++)
        if (f->own[i].h == (u32)h)
            return &f->own[i];
    return 0;
}

static volatile fxr_own_t *own_take(volatile fxr_t *f, const u8 *h)
{
    u32 st = drv_lock(), i;
    volatile fxr_own_t *o = 0;

    for (i = 0; i < OWN && !o; i++)
        if (!f->own[i].h) {
            o = &f->own[i];
            o->h = (u32)h;
        }
    drv_unlock(st);
    return o;
}

/* The input back if it is still ours, then the lease (not while a request of the engine is pending). W_NONE, or why
 * the lease stays */
static u32 fxr_give(volatile fxr_rec_t *r, volatile fxr_own_t *o, u8 *h, u32 kind)
{
    u32 w[2];

    if (o->swapped) {
        if (*(const u32 *)(h + H_RAW) == o->base)
            *(u32 *)(h + H_RAW) = o->orig;
        else
            r->detail = *(const u32 *)(h + H_RAW);  /* someone else's by now: left as it is */
        o->swapped = 0;
    }
    if (drv_dsp_pending())
        return W_PENDING;                   /* the row stays: H3 tries again, else the lease is the engine's for good */
    drv_fx_lease_give(o->lease, kind, r->job, h, w);
    r->free2 = w[0];
    r->give_us = w[1];
    r->held_us = drv_ticks_since(o->t0);
    o->lease = 0;
    o->h = 0;                               /* last */
    return W_NONE;
}

/* ---- R: the stages ---- */

typedef struct {
    volatile fxr_t *f;
    volatile fxr_rec_t *r;
    u8 *h;
    fx_geom g;
    u32 src, base;
} fxr_ctx_t;

/* The window to [bus, bus + len) (one bank): the address to reach bus by, 0 - none */
static u32 win_map(u32 bus, u32 len)
{
    u32 w;

    if (op_bus_kind(bus, len) != OP_BUS_WINDOW)
        return 0;
    w = drv_fw_win_map(bus, WIN_NOWAIT);
    if (w && !op_win_ok(bus, w)) {
        drv_fw_win_unmap(w);
        w = 0;
    }
    return w;
}

/* The copy (the stage `mix` with no layer: the program FXC on the engine) in requests of at most f->lines rows */
static int st_copy(fxr_ctx_t *x)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    volatile u32 *par = (volatile u32 *)f->par;
    drv_dsp_req q;
    u32 i, n, first, pitch = x->g.pitch;
    int rc;

    mem_set(&q, 0, sizeof(q));
    q.prog = f->prog;
    q.par = f->par;
    q.par_bytes = 16;
    q.par_local = f->par_local;
    q.cst = f->cst;
    q.cst_bytes = f->cst_bytes;
    q.cst_local = f->cst_local;
    q.res_local = f->res_local;
    q.res_words = 4;
    q.wait_ms = f->wait_ms;
    for (i = 0; (n = fxr_band(x->g.rows, f->lines, i, &first)); i++) {
        par[0] = x->src + first * pitch;
        par[1] = x->base + first * pitch;
        par[2] = pitch;
        par[3] = n - 1;
        rc = drv_dsp_run(&q, (drv_dsp_res *)&f->res);
        r->reqs++;
        if (rc) {
            r->dsp_rc = (u32)rc;
            return 1;
        }
        if (f->res.outcome != DRV_DSP_OK || f->res.res_n < 4 || f->res.res[0] != f->magic || f->res.res[1] != n) {
            r->dsp_out = f->res.outcome | f->res.rejected << 8;
            r->dsp_res[0] = f->res.res[0];
            r->dsp_res[1] = f->res.res[1];
            r->dsp_res[2] = f->res.res[2];
            r->dsp_res[3] = f->res.res[3];
            r->detail = first;
            return 1;
        }
        if (drv_fw_job_cancel(x->h + H_P, x->h + H_CANCEL)) {
            r->detail = 0xcc000000u | first;
            return 1;
        }
    }
    return 0;
}

/* The debug mark (the CPU through the window: 16 rows, 134 KB) */
/* The source (the program FXK on the engine): the sums of the area's 4 x 4 cells per colour of the mosaic into the
 * planes M0 (p00, p01, p10, p11; a plane's row fx_plane_row, the cells of the RAW row from its pixel 0), in requests of at
 * most f->klines rows of cells. Its parameters: the RAW's first row of the band, the plane p00's row, the plane's row
 * pitch, the plane stride, rows of cells - 1; its answer: magic, rows of cells, the four planes' lane sums */
static int st_cells(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    volatile u32 *par = (volatile u32 *)f->kpar;
    drv_dsp_req q;
    u32 i, n, first, row = fx_plane_row(&x->g), cells = x->g.h / FX_CELL;
    int rc;

    mem_set(&q, 0, sizeof(q));
    q.prog = f->kprog;
    q.par = f->kpar;
    q.par_bytes = 20;
    q.par_local = f->kpar_local;
    q.cst = f->kcst;
    q.cst_bytes = f->kcst_bytes;
    q.cst_local = f->kcst_local;
    q.res_local = f->kres_local;
    q.res_words = 6;
    q.wait_ms = f->wait_ms;
    for (i = 0; (n = fxr_band(cells, f->klines, i, &first)); i++) {
        par[0] = x->src + (x->g.y + first * FX_CELL) * x->g.pitch;
        par[1] = x->base + p->m0 + first * row;
        par[2] = row;
        par[3] = p->plane_bytes;
        par[4] = n - 1;
        rc = drv_dsp_run(&q, (drv_dsp_res *)&f->res);
        r->reqs++;
        if (rc) {
            r->dsp_rc = (u32)rc;
            return 1;
        }
        if (f->res.outcome != DRV_DSP_OK || f->res.res_n < 6 || f->res.res[0] != f->kmagic || f->res.res[1] != n) {
            r->dsp_out = f->res.outcome | f->res.rejected << 8;
            r->dsp_res[0] = f->res.res[0];
            r->dsp_res[1] = f->res.res[1];
            r->dsp_res[2] = f->res.res[2];
            r->dsp_res[3] = f->res.res[3];
            r->detail = first;
            return 1;
        }
        r->dsp_res[0] = f->res.res[2];      /* the last request's lane sums (the PC's model checks them) */
        r->dsp_res[1] = f->res.res[3];
        r->dsp_res[2] = f->res.res[4];
        r->dsp_res[3] = f->res.res[5];
    }
    return 0;
}

static int st_mark(fxr_ctx_t *x)
{
    u32 y0 = fxr_mark_y(&x->g), bus = x->base + y0 * x->g.pitch, w = win_map(bus, FXR_MARK_ROWS * x->g.pitch), y;

    if (!w)
        return 1;
    for (y = 0; y < FXR_MARK_ROWS; y++)
        fxr_mark_row((volatile u32 *)(w + y * x->g.pitch), x->g.width, x->g.x, x->g.w, FXR_MARK_ADD);
    drv_fw_win_unmap(w);
    return 0;
}

static int op_stage(void *ctx, const fx_plan *p, u32 s, u32 done_bits)
{
    fxr_ctx_t *x = (fxr_ctx_t *)ctx;
    u32 t = drv_ticks();
    int rc;

    (void)p;
    (void)done_bits;
    crumb(K_R, 6, x->r->job, x->h);
    rc = s == FX_MIX_STAGE ? st_copy(x) : s == FX_MARK ? st_mark(x) : s == FX_CELLS ? st_cells(x, p) : 1;   /* (the others: no
                                                                                      program yet) */
    x->r->st_us[s] = drv_ticks_since(t);
    return rc;
}

static int op_swap(void *ctx, const fx_plan *p)
{
    fxr_ctx_t *x = (fxr_ctx_t *)ctx;
    volatile fxr_own_t *o = own_of(x->f, x->h);
    u32 st;

    (void)p;
    if (!x->f->swap || !o)
        return 1;                           /* the probe of the copy alone ([debug] fx_swap = off) */
    st = drv_lock();
    if (*(const u32 *)(x->h + H_RAW) != x->src) {
        drv_unlock(st);
        return 1;
    }
    *(u32 *)(x->h + H_RAW) = x->base;
    o->swapped = 1;
    drv_unlock(st);
    crumb(K_R, 7, x->r->job, x->h);
    return 0;
}

/* The guards: write (put 1) or count the words not as written */
static u32 guards(u32 lease, u32 base, u32 bytes, int put)
{
    u32 w = win_map(lease, bytes), n = 0, back;

    if (!w)
        return put ? 1 : 0x10000;
    back = base + (bytes - FX_LEAD - FX_GUARD);    /* the end of the areas (the plan's: bytes = FX_LEAD + areas + guard) */
    if (put) {
        fxr_guard_put((volatile u32 *)(w + (base - FX_GUARD - lease)), lease);
        fxr_guard_put((volatile u32 *)(w + (back - lease)), lease);
    } else {
        n = fxr_guard_bad((const volatile u32 *)(w + (base - FX_GUARD - lease)), lease) |
            fxr_guard_bad((const volatile u32 *)(w + (back - lease)), lease) << 8;
    }
    drv_fw_win_unmap(w);
    return n;
}

/* R (thunks.s: drv_tramp_fxr_raw; the job's task) */
u32 drv_fxr_raw(u8 *h)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    volatile fxr_own_t *o;
    volatile fx_plan *p;
    fxr_ctx_t x;
    fx_req q;
    fx_have hv;
    fx_out out;
    fx_ops ops;
    u32 k, t, rc, lo, hi, w[3], addr, why, t0 = drv_ticks();

    if (!h)
        return 0;
    crumb(K_R, 0, 0, h);
    k = *(const u16 *)(h + H_STEP);
    t = drv_ticks();
    rc = drv_fw_job_wait(h);                /* the pass of the step before, if it made one */
    t = drv_ticks_since(t);
    if (f && f->on) {
        r = take(f, K_R, h);
        r->wait_rc = rc;
        r->wait_us = t;
        r->want = f->stages;
        r->route = step_fn(h, 2) == STEP_MASK ? FX_ROUTE_MASK : FX_ROUTE_PLAIN;   /* R is entry 1 */
        p = &f->plan;
        mem_set((void *)p, 0, sizeof(*p));
        drv_fx_heap_span(&lo, &hi);
        if (rc)
            r->why = W_WAIT;
        else if (drv_cpu())
            r->why = W_CPU;
        else if (!jpeg_job(h))
            r->why = W_JOB;
        else if ((r->detail = fxr_geom(h + H_RAW, lo, hi, &x.g)) != FXR_DESC_OK)
            r->why = W_DESC;
        if (r->why)
            goto out;
        if (f->hold) {                      /* the lease alone (no stage): its size, held through the developments */
            p->bytes = f->hold;
            p->blocks = (f->hold + FX_HEAP_BLOCK - 1) / FX_HEAP_BLOCK;
        } else {
            q.stages = f->stages;
            mem_set(q.value, 0, sizeof(q.value));
            hv.ready = f->ready;
            hv.heap_free = drv_fx_heap_free();
            hv.route = r->route;
            hv.debug = 1;
            fx_plan_make(&q, &hv, &x.g, (fx_plan *)p);
            r->left = p->left;
            for (k = 0; k < FX_STAGES; k++)
                r->why_s[k] = p->why[k];
            if (!p->n) {
                r->why = W_PLAN;
                goto out;
            }
            for (k = 0; k < p->n; k++)
                r->planned |= FX_BIT(p->st[k]);
        }
        r->blocks = p->blocks;
        r->bytes = p->bytes;
        crumb(K_R, 2, r->job, h);
        why = drv_fx_lease_take(p->bytes, r->route, K_R, r->job, h, &addr, w);
        r->free0 = w[0];
        r->free1 = w[1];
        r->take_us = w[2];
        if (why) {
            r->why = W_LEASE;
            r->detail = why;
            goto out;
        }
        r->lease = addr;
        r->base = fx_base(addr);
        r->orig = *(const u32 *)(h + H_RAW);
        o = own_take(f, h);
        if (!o) {
            drv_fx_lease_give(addr, K_R, r->job, h, w);
            r->free2 = w[0];
            r->why = W_OWN;
            goto out;
        }
        o->lease = addr;
        o->base = r->base;
        o->orig = r->orig;
        o->swapped = 0;
        o->blocks = p->blocks;
        o->bytes = p->bytes;
        o->job = r->job;
        o->t0 = drv_ticks();
        o->planned = o->done = o->dbytes = o->dpitch = 0;
        if (guards(addr, r->base, p->bytes, 1)) {
            r->why = W_BANK;
            fxr_give(r, o, h, K_R);
            goto out;
        }
        if (!f->hold) {
            x.f = f;
            x.r = r;
            x.h = h;
            x.src = r->orig;
            x.base = r->base;
            ops.ctx = &x;
            ops.stage = op_stage;
            ops.swap = op_swap;
            fx_run((const fx_plan *)p, &ops, &out);
            r->done = out.done;
            r->failed = out.failed;
            r->skipped = out.skipped;
            r->swapped = out.swapped;
            o->planned = r->planned;
            o->done = out.done;
            o->dbytes = p->writer < FX_STAGES ? p->copy_bytes : 4 * p->plane_bytes;
            o->dpitch = p->writer < FX_STAGES ? x.g.pitch : fx_plane_row(&x.g);
            if (p->writer == FX_STAGES ? !(out.done & FX_BIT(FX_CELLS)) : !(out.done & FX_BIT(p->writer))) {
                r->why = W_WRITER;          /* nothing for the development: the lease back now */
                k = fxr_give(r, o, h, K_R);
                if (k)
                    r->why = k;
            } else if (f->swap && !out.swapped) {
                r->why = W_SWAP;            /* (the copy kept to F all the same: its guards, the dump) */
            }
        }
out:
        r->total_us = drv_ticks_since(t0);
        done(r, h);
    }
    k = *(const u16 *)(h + H_STEP);
    if (k < STEPS)
        *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;   /* as the stock step: no pass of its own to wait for */
    return 0;
}

/* ---- F and H3 ---- */

/* F's dump: the core task writes the copy while F waits (the job's task, CPU 0; drv_wake wakes the core task) */
static void dump(volatile fxr_t *f, volatile fxr_rec_t *r, volatile fxr_own_t *o, const u8 *h)
{
    u32 t, hd[FXR_H_WORDS], i;
    fx_geom g;

    if (!f->dump_left || !f->d_buf || f->d_state == 1 || f->d_state == 4 || !o->dbytes || !o->dpitch)
        return;
    g.pitch = FXR_PITCH_PX / FXR_PACK * 16u;    /* the one shape R takes (fxraw.h) */
    g.width = FXR_PITCH_PX;
    g.rows = FXR_H;
    g.w = FXR_AW;
    g.h = FXR_AH;
    g.x = (FXR_W - FXR_AW) / 2u;
    g.y = (FXR_H - FXR_AH) / 2u;
    fxr_dump_head(hd, &g, h + H_RAW, o->job, o->planned, o->done, o->swapped, o->lease, o->base);
    hd[FXR_H_BYTES] = o->dbytes;            /* the copy, or the cells' planes (rows of dpitch bytes) */
    hd[FXR_H_PITCH] = o->dpitch;
    hd[FXR_H_ROWS] = o->dbytes / o->dpitch;
    for (i = 0; i < FXR_H_WORDS; i++)
        f->d_head[i] = hd[i];
    f->d_head[FXR_H_DESC] = o->orig;        /* the RAW's address, not the copy's */
    f->d_bus = o->base;
    f->d_bytes = hd[FXR_H_BYTES];
    f->d_job = o->job;
    f->d_abort = 0;
    f->d_err = 0;
    f->dump_left--;
    f->d_state = 1;
    crumb(K_F, 8, r->job, h);
    drv_wake();
    t = drv_ticks();
    while (f->d_state == 1 || f->d_state == 4) {    /* 4: being written */
        if (drv_ticks_since(t) >= DUMP_WAIT_MS * 1000u) {
            f->d_abort = 1;
            break;
        }
        drv_sleep(20);
    }
    if (f->d_abort) {                       /* given up: the core task stops at its next chunk */
        t = drv_ticks();
        while ((f->d_state == 1 || f->d_state == 4) && drv_ticks_since(t) < DUMP_ACK_MS * 1000u)
            drv_sleep(20);
    }
    r->dump = f->d_state | f->d_abort << 4 | f->d_err << 8;
    r->dump_ms = f->d_ms;
    r->dump_crc = f->d_crc;
}

/* F (thunks.s: drv_tramp_fxr_frame; the job's task, after the last development) */
u32 drv_fxr_frame(u8 *h)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    volatile fxr_own_t *o;
    u32 k, t, rc, why, t0 = drv_ticks();

    if (!h)
        return 0;
    crumb(K_F, 0, 0, h);
    t = drv_ticks();
    rc = drv_fw_job_wait(h);                /* the development's pass (0x901, or 0x10be): no pass reads the copy after */
    t = drv_ticks_since(t);
    if (f && f->on) {
        r = take(f, K_F, h);
        r->wait_rc = rc;
        r->wait_us = t;
        o = own_of(f, h);
        if (!o) {
            r->why = W_NOTHING;
        } else {
            r->lease = o->lease;
            r->base = o->base;
            r->orig = o->orig;
            r->swapped = o->swapped;
            r->blocks = o->blocks;
            if (rc) {
                r->why = W_PASS;            /* the pass may not be over: H3 gives it back */
            } else {
                dump(f, r, o, h);
                r->guards = guards(o->lease, o->base, o->bytes, 0);
                if (o->swapped && *(const u32 *)(h + H_RAW) != o->base)
                    r->why = W_INPUT;
                why = fxr_give(r, o, h, K_F);
                if (why)
                    r->why = why;
                else if (r->guards && !r->why)
                    r->why = W_GUARD;
            }
        }
        r->total_us = drv_ticks_since(t0);
        done(r, h);
    }
    k = *(const u16 *)(h + H_STEP);
    if (k < STEPS)
        *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;
    return 0;
}

/* H3 (graindrv.c, the job's cleanup gate, any CPU): a lease the job still holds given back */
void drv_fxr_h3(u8 *h)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    volatile fxr_own_t *o;
    u32 why;

    if (!f || !f->on || !h || !(o = own_of(f, h)) || !o->lease)
        return;
    r = take(f, K_H3, h);
    r->lease = o->lease;
    r->base = o->base;
    r->orig = o->orig;
    r->swapped = o->swapped;
    why = fxr_give(r, o, h, K_H3);
    r->why = why ? why : W_NONE;
    done(r, h);
}

/* ---- the core task ---- */

u32 drv_fxr_size(void)
{
    return sizeof(fxr_t);
}

/* Core task, at start (after the DSP service and the program's load): the settings; mem an arena block of drv_fxr_size
 * bytes, dump a block of dump_chunk bytes for the dump's chunks (0 - no dump). 0, or -2 a bad setting */
int drv_fxr_setup(const drv_fxr_cfg *c, void *mem, u32 bytes)
{
    volatile u32 *cr = drv_probe_crumb();
    volatile fxr_t *f = (volatile fxr_t *)mem;
    u32 i;

    if (cr[0] == CRUMB_MAGIC)
        log_printf(OMK_LOG_INFO, "fx: crumbs before: kind %u job %u phase %u at %u us h %08x", cr[1] >> 28,
                   cr[1] & 0xffffff, cr[1] >> 24 & 15, cr[2], cr[3]);
    if (!mem || bytes < sizeof(fxr_t) || (c->hold && (c->hold < FX_LEAD + 2 * FX_GUARD || c->hold > 256u << 20)) ||
        (!c->hold && (!c->stages || ((c->ready & FX_BIT(FX_MIX_STAGE)) && (!c->prog || !c->lines || !c->par)) ||
                      ((c->ready & FX_BIT(FX_CELLS)) && (!c->kprog || !c->klines || !c->kpar)))) ||
        (c->dump && (!c->dump_buf || c->dump_chunk < 4096 || c->dump_chunk > DUMP_CHUNK_MAX)))
        return -2;
    for (i = 0; i < sizeof(fxr_t) / 4; i++)
        ((volatile u32 *)f)[i] = 0;
    f->stages = c->stages;
    f->swap = c->swap;
    f->hold = c->hold;
    f->plain = c->plain;
    f->dump_left = c->dump;
    f->ready = c->ready;
    f->prog = c->prog;
    f->cst = c->cst;
    f->cst_bytes = c->cst_bytes;
    f->cst_local = c->cst_local;
    f->par = c->par;
    f->par_local = c->par_local;
    f->res_local = c->res_local;
    f->lines = c->lines;
    f->wait_ms = c->wait_ms;
    f->magic = c->magic;
    f->kprog = c->kprog;
    f->kcst = c->kcst;
    f->kcst_bytes = c->kcst_bytes;
    f->kcst_local = c->kcst_local;
    f->kpar = c->kpar;
    f->kpar_local = c->kpar_local;
    f->kres_local = c->kres_local;
    f->klines = c->klines;
    f->kmagic = c->kmagic;
    f->d_buf = c->dump_buf;
    f->d_chunk = c->dump_chunk;
    cr[1] = cr[2] = cr[3] = 0;
    cr[0] = CRUMB_MAGIC;
    f->on = 1;
    ((volatile u32 *)((u32)fxr_slot + DRV_UNCACHED))[0] = (u32)mem;
    return 0;
}

static void stage_list(char *s, u32 n, u32 bits)
{
    u32 i, k = 0, j;
    const char *t;

    s[0] = 0;
    for (i = 0; i < FX_STAGES; i++) {
        if (!(bits >> i & 1))
            continue;
        if (k && k + 1 < n)
            s[k++] = ',';
        for (t = stage_text[i], j = 0; t[j] && k + 1 < n; j++)
            s[k++] = t[j];
        s[k] = 0;
    }
    if (!k && n > 1) {
        s[0] = '-';
        s[1] = 0;
    }
}

static void report(volatile fxr_rec_t *r)
{
    char a[48], b[48], c[48];
    u32 j = r->job, lv = r->why ? OMK_LOG_WARN : OMK_LOG_INFO, s;
    const char *why = r->why < W_COUNT ? why_text[r->why] : "?";

    if (r->kind == K_W) {
        log_printf(lv, "fx: raw W job %u h %08x C %04x/%u/%u, %s route: list %u: %08x %08x %08x %08x %08x %08x%s%s", j,
                   r->h, r->mode & 0xffff, r->mode >> 16 & 0xff, r->mode >> 24, r->route == FX_ROUTE_PLAIN ? "plain" :
                   "mask", r->n, r->e[0], r->e[1], r->e[2], r->e[3], r->e[4], r->e[5], r->why ? ": " : "", why);
        return;
    }
    if (r->kind == K_R) {
        stage_list(a, sizeof(a), r->want);
        stage_list(b, sizeof(b), r->planned);
        log_printf(lv, "fx: raw R job %u h %08x cpu %u, %s route, wait %u us rc %x; desc %08x %08x %08x %08x %08x; "
                   "asked %s, planned %s%s%s (%u)", j, r->h, r->cpu, r->route == FX_ROUTE_PLAIN ? "plain" : "mask",
                   r->wait_us, r->wait_rc, r->desc[0], r->desc[1], r->desc[2], r->desc[3], r->desc[4], a, b,
                   r->why ? ": " : "", r->why == W_LEASE ? drv_fx_lease_why(r->detail) : why, r->detail);
        for (s = 0; s < FX_STAGES; s++)
            if (r->left >> s & 1)
                log_printf(OMK_LOG_WARN, "fx: raw R job %u: %s left out (why %u)", j, stage_text[s], r->why_s[s]);
        if (r->lease || r->free0) {
            stage_list(a, sizeof(a), r->done);
            stage_list(c, sizeof(c), r->failed | r->skipped);
            log_printf(OMK_LOG_INFO, "fx: raw R job %u lease %u bytes (%u blocks) at %08x, base %08x, free %u -> %u, "
                       "take %u us; done %s, failed %s; copy %u us in %u requests, mark %u us, cells %u us; %s %08x -> %08x; "
                       "%u us", j, r->bytes, r->blocks, r->lease, r->base, r->free0, r->free1, r->take_us, a, c,
                       r->st_us[FX_MIX_STAGE], r->reqs, r->st_us[FX_MARK], r->st_us[FX_CELLS], r->swapped ? "swapped" : "not swapped",
                       r->orig, r->swapped ? r->base : r->orig, r->total_us);
        }
        if (r->done & FX_BIT(FX_CELLS))
            log_printf(OMK_LOG_INFO, "fx: raw R job %u cells: the last request's lane sums %08x %08x %08x %08x", j,
                       r->dsp_res[0], r->dsp_res[1], r->dsp_res[2], r->dsp_res[3]);
        if (r->dsp_rc || r->dsp_out)
            log_printf(OMK_LOG_WARN, "fx: raw R job %u engine: rc %d, outcome %x, result %08x %08x %08x %08x at row %u", j,
                       (int)r->dsp_rc, r->dsp_out, r->dsp_res[0], r->dsp_res[1], r->dsp_res[2], r->dsp_res[3],
                       r->detail);
        if (r->free2)
            log_printf(OMK_LOG_INFO, "fx: raw R job %u lease back at R: free %u, return %u us", j, r->free2, r->give_us);
        return;
    }
    log_printf(lv, "fx: raw %s job %u h %08x cpu %u, wait %u us rc %x: lease %08x (%u blocks) %s, RAW %08x; guards %s; "
               "free %u after, return %u us, held %u ms; %u us%s%s", r->kind == K_F ? "F" : "H3", j, r->h, r->cpu,
               r->wait_us, r->wait_rc, r->lease, r->blocks, r->swapped ? "swapped" : "not swapped", r->orig,
               r->guards == 0x10000 ? "not read" : r->guards ? "OVERWRITTEN" : "whole", r->free2, r->give_us,
               r->held_us / 1000, r->total_us, r->why ? ": " : "", why);
    if (r->dump)
        log_printf((r->dump & 0xff) == 2 ? OMK_LOG_INFO : OMK_LOG_WARN, "fx: raw F job %u dump: state %u, %u ms, "
                   "crc %08x%s (error %u)", j, r->dump & 15, r->dump_ms, r->dump_crc, r->dump & 0xf0 ? ", given up" : "",
                   r->dump >> 8);
}

/* The dump (core task): the copy, chunk by chunk through the window into the arena block, then to the card */
static void dump_write(volatile fxr_t *f)
{
    char path[OMK_PATH_MAX], name[16] = "FX000000.BIN";
    u32 t0 = drv_ticks(), done_b = 0, n, w, i, crc = 0, job = f->d_job, err = 0;
    u8 *buf = (u8 *)f->d_buf;
    void *fp;

    f->d_state = 4;
    for (i = 7; i >= 2; i--, job /= 10)
        name[i] = (char)('0' + job % 10);
    if (omk_dir("FX") || omk_path(path, "FX", name)) {
        err = 1;
        goto out;
    }
    fp = drv_fopen(path, "wb");
    if (!fp) {
        err = 2;
        goto out;
    }
    for (i = 0; i < FXR_H_WORDS; i++)
        ((u32 *)buf)[i] = f->d_head[i];
    if (drv_fwrite(buf, 1, FXR_DUMP_HEAD, fp) != FXR_DUMP_HEAD)
        err = 3;
    while (!err && done_b < f->d_bytes) {
        if (f->d_abort) {
            err = 4;
            break;
        }
        n = f->d_bytes - done_b < f->d_chunk ? f->d_bytes - done_b : f->d_chunk;
        for (i = 0; !(w = win_map(f->d_bus + done_b, n)) && i < 50; i++)
            drv_sleep(2);
        if (!w) {
            err = 5;
            break;
        }
        for (i = 0; i < n / 4; i++)
            ((u32 *)buf)[i] = ((const volatile u32 *)w)[i];
        drv_fw_win_unmap(w);
        crc = crc32_update(crc, buf, n);
        if (drv_fwrite(buf, 1, n, fp) != n)
            err = 6;
        done_b += n;
    }
    if (drv_fclose(fp) && !err)
        err = 7;
out:
    f->d_crc = crc;
    f->d_err = err;
    f->d_ms = drv_ticks_since(t0) / 1000;
    log_printf(err ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: raw dump %s: %u of %u bytes in %u ms, crc %08x%s", name, done_b,
               f->d_bytes, f->d_ms, crc, err ? " - failed" : "");
    f->d_state = err ? 3 : 2;
}

/* Core task: the dump F asks for, then the records to the log */
void drv_fxr_service(u32 now)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    u32 seq;

    (void)now;
    if (!f || !f->on)
        return;
    if (f->d_state == 1)
        dump_write(f);
    while (f->logged != f->jobs) {
        seq = f->logged;
        if (f->jobs - seq > RING) {
            f->lost += f->jobs - seq - RING;
            log_printf(OMK_LOG_WARN, "fx: raw: %u records lost", f->jobs - seq - RING);
            f->logged = f->jobs - RING;
            continue;
        }
        r = &f->ring[seq % RING];
        if (r->seq != seq + 1)
            break;                          /* still being written */
        report(r);
        f->logged = seq + 1;
    }
}

#endif
