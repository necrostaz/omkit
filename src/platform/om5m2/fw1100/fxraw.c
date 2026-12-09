/* The phase `raw` of the effects' pipeline (both build kinds; core/fxphase.c sets it up): the executor of omk_fx.h on
 * the camera. The still's development is given a copy of its RAW in leased memory, which the stages write,
 * while the RAW itself - the ORF's data - is never written.
 *
 * Where (all on CPU 0 but H3):
 *   W   - after the planner, the creator's task: the mask route (graindrv.c, the list 0x6038d248, 0x60390190, 0x603902a0)
 *         gets the step R at entry 1 and the step F right after 0x603902a0; the plain route (the stills without grain: the
 *         stock planner 0x6039ef2d's list 0x603a1045, 0x603a105e, 0x603a10be, no mask's development) gets R at entry 1 and F
 *         after 0x603a10be. Only the JPEG's job of a plain still (C+298 1, P+22 0): the ORF's preview job stays stock.
 *   R   - the job's task, before the first development: the wait for the pass of the step before; the descriptor h+36
 *         checked (fxraw.h); the plan (fx_plan_make: the stages asked for, those whose program is loaded, the heap's free
 *         blocks and the route's reserve); the lease (fxlease.c's checks and call: the heap of mode 1, the top end, no
 *         wait, only while the heap keeps the reserve and neither of its locks is held); the guards; the stages
 *         (fx_run: the copy by the image engine in requests of at most `lines` rows, the debug mark by the CPU through
 *         the firmware's window); the swap: D+0 := fx_base(lease) - after the copy is whole, while D+0 is still the RAW.
 *         A failure before the swap gives the lease back at once (fxr_give).
 *   F   - the job's task, after the last development: the wait for its pass (the mask route's 0x901, the plain route's
 *         0x10be): only then does no pass read the copy. A debug build's dump ([debug] fx_dump, the core task writes the
 *         copy to the card while F waits), the guards checked, D+0 back, the lease back (fxr_give).
 *   H3  - the job's cleanup gate (graindrv.c, any CPU): a lease still held (F not run: the job cancelled, a pass ended
 *         badly) is given back here. The passes are over by then (the stock frees its own buffers there too).
 * The one return, fxr_give: D+0 back if it is still ours, then the lease - but never while a request of the engine is
 * pending (given up by our wait, it may still write into the lease): then H3 tries again, and a row H3 too cannot free
 * stays taken until the engine answers (a warning; the heap keeps the reserve it was leased with): the next R finds the
 * request answered and gives the lease back (kept_back). With both rows kept so, R takes no lease: the phase is off
 * while the engine keeps them (a warning, once).
 *
 * The lease's owner rows (own[]): taken by R under drv_lock (CPU 0), freed by the return (F or H3: h written 0 last). A
 * row's words: the handle, the lease, its base, the RAW's address before the swap, 1 when swapped.
 * The records go into a ring in the arena (uncached); the core task logs them (drv_fxr_service): a release build one line
 * a still and its warnings in words, a debug build the full record, and writes the dump.
 * A debug build's own (not compiled into a release build): the trace ([debug] fx_trace), the crumbs (the probes' 4 words,
 * drv_probe_crumb, the magic of fxprobe.c's - one of the two runs at a time: kind 4 R, 5 F, 6 H3; phases 1 entered,
 * 2 planned, 3..5 the lease's call and return (fxlease.c), 6 stages, 7 swapped, 8 the dump, 9 done), the dump, the
 * stage `mark`, the lease alone (`hold`), the full report and the fields only it reads - at the end of each structure,
 * so that the stages read the same offsets in both kinds (tools/buildcheck.py --same compares their code). */
/* the plan, the executor and the lens's tables: functions of their own in both kinds (buildcheck.py --same) */
#define OMK_FX_FN static __attribute__((noipa, unused))
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_fx.h"
#include "omk_fxlens.h"
#include "omk_lens.h"
#include "fxlease.h"
#include "fxraw.h"
#include "optprobe.h"

#define H_P 4                               /* P = h+4 */
#define H_REQ 8                             /* P+4: the request C */
#define H_P22 26                            /* u8 P+22: not 0 - a multi-frame job */
#define H_RAW 36                            /* the developments' input descriptor D */
#define D_WB_R 4466                         /* u16 D+4466, D+4468: the frame's white balance, R and B, Q7 (= the ORF's
                                               WB_RBLevels, read on the camera) */
#define D_WB_B 4468
#define H_STEPS 10984                       /* 16 x {fn, the pass's callback, the pass not ended} */
#define H_CANCEL 11318                      /* u16: the job's cancel word (the cancel check's second argument) */
#define H_STEP 11312                        /* u16 the step being run */
#define H_NSTEPS 11314                      /* u16 the number of steps */
#define C_MODE 194
#define C_RAWJPEG 293
#define C_FILETYPE 298
#define C_EXIF 28                           /* C+28: S, the still's shooting parameters - the source of its EXIF (the
                                               header's builder 0x6033085c copies S after the job's end) */
#define S_EXIF_END 0xff9                    /* S: UserComment's end (pictprof.c S_USERCOMMENT, EXIF_TEXT) */
#define FILE_JPEG 1
#define STEPS 16
#define STEP_D248 0x6038d248u               /* the mask route: the first step, */
#define STEP_MASK 0x60390190u               /* the mask's development (0x900), */
#define STEP_M901 0x603902a0u               /* the picture's (0x901) */
#define STEP_1045 0x603a1045u               /* the plain route (0x6039ef2d -> 0x603a1708): the first step, */
#define STEP_105E 0x603a105eu
#define STEP_10BE 0x603a10beu               /* the development straight into the outputs */
#define WIN_NOWAIT 1                        /* the window map's d1 bit 0: no wait for its semaphore */
#define RING 8
#define OWN 2
#define SNAPS 4                             /* W's snapshots of the look's strengths, by the job's handle */
#define DUMP_PIECE (64u * 1024)             /* the window mapped for at most this much of a segment at a time */
#ifdef OMK_DEBUG
#define FXR_DEBUG 1                         /* the plan may take a debug stage (`mark`) */
#define CRUMB_MAGIC 0x42505846u             /* fxprobe.c's "FXPB" */
#define DUMP_MAX_BYTES (1024u * 1024)       /* the dump's arena block at most (fxr_dump_max of the rows asked) */
#define DUMP_ROWS_MAX 64u
#else
#define FXR_DEBUG 0
#endif
/* The stages are functions of their own in both kinds (never inlined into their caller, which differs between the
 * kinds): tools/buildcheck.py --same compares them */
#define FXR_STAGE __attribute__((noipa))

enum { K_W = 0, K_R = 4, K_F = 5, K_H3 = 6 };   /* the records' kinds (the crumbs' too) */
/* Why a job's phase did not run or ended early (the record's why) */
enum {
    W_NONE, W_JOB, W_LIST, W_ROOM, W_WAIT, W_CPU, W_DESC, W_PLAN, W_LEASE, W_OWN, W_BANK, W_WRITER, W_SWAP, W_PASS,
    W_NOTHING, W_PENDING, W_GUARD, W_INPUT, W_OFF, W_SNAP, W_KEPT, W_COUNT
};
static const char *const why_text[W_COUNT] = {"", "not the JPEG's job of a plain still", "a list not as known", "no room in "
    "the list", "the step before ended badly", "not on CPU 0", "the RAW's descriptor not as known", "nothing to run",
    "no lease", "no owner row free", "the lease not in one bank of the bus", "the copy not made", "the swap refused (the "
    "input not the RAW's)", "the development's pass ended badly: the lease left for the job's end", "nothing held",
    "a request of the engine pending: the lease kept until it answers", "a guard of the lease overwritten",
    "the input not ours at the return", "no effect asked (the look's strengths 0)", "its strengths lost (more than 4 "
    "stills waiting for the step R)", "the phase off while the engine keeps two leases (a request unanswered)"};
static const char *const stage_text[FX_STAGES] = {"cells", "lensk", "lensl", "bloom", "halation", "copy", "mark"};

typedef struct {
    u32 h, lease, base, orig, swapped, blocks, bytes, job, t0;
    u32 input;                              /* the copy's address: the developments' input once swapped */
    u32 kept;                               /* 1 - H3 too found a request of the engine pending: the row is kept until the
                                               engine answers (kept_back) */
#ifdef OMK_DEBUG
    u32 planned, done;
    u32 look, wb;                           /* the job's strengths and white balance (R's, for the dump) */
    u32 dwhat, dcopy, dm0, dm, dplane;      /* what a dump may take (1 the copy, 2 M0, 4 M) and the areas' offsets from
                                               the base, a plane's bytes */
    u32 black, ob[2], bsrc;                 /* R's black of the layers, the frame's (fxr_rec_t), for the dump */
    u32 lens, lcrc, lbytes;                 /* R's lens (fxr_rec_t), its record's CRC and bytes, for the dump */
    u32 edge;                               /* R filled M0's right edge (st_edge), for the dump */
#endif
} fxr_own_t;

typedef struct {
    u32 seq;                                /* 0 while written; the record's number + 1 when done */
    u32 kind, job, h, ticks, cpu, why, detail;
    u32 route;
    u32 wait_rc, wait_us;                   /* R, F: the wait for the pass before */
    u32 want, planned, left, done, failed, skipped, swapped;
    u32 look;                               /* R: W's snapshot (Bloom | Halation << 8 | 1 << 16 found | mono << 17 |
                                               the lens's set << 20) */
    u32 wb;                                 /* R: the frame's white balance R | B << 16 (Q7) */
    u32 blocks, bytes, lease, base, orig, input;
    u32 st_us[FX_STAGES], reqs, dsp_rc, dsp_out, dsp_res[4];
    u32 guards, total_us;
    u8 why_s[FX_STAGES];
    u32 ob[2];                              /* R: the frame's black, D+240..246 (R | Gr << 16, Gb | B << 16, quarters) */
    u32 black, bsrc;                        /* R: the black the layers take; FXR_BS_* | the check's FXR_BLACK_* << 8 */
    u32 bq[4];                              /* R: the layers' black per plane (R, Gr, Gb, B), quarters of a code */
    u32 lens;                               /* R: the lens's set | black and white << 8 | the kernel's bands << 16 |
                                               its working memory in M << 24 | M0's right edge filled << 25 | the
                                               kernel by FXB (a record without one) << 26 */
    u32 lrc;                                /* R: the lens's refusal: LR_* << 8 | omk_fxlens.h's code (8 bits) */
    u32 est;                                /* R: the plan's estimate, ms: fast | live << 16 */
    u32 h2_us, h2_rc;                       /* R: Halation II's source after the cells: its time (us) and result (0
                                               made; omk_fxh2.h's code; H2_REQ - a request failed) */
#ifdef OMK_DEBUG                            /* the full report's alone */
    u32 mode, n, e[6];                      /* C's mode | RAW+JPEG << 16 | type << 24; W: the list after us */
    u32 desc[5];
    u32 cross;                              /* R: the areas across a bank of the bus: 1 scratch used, 2 M0, 4 M, 8 copy */
    u32 free0, free1, free2, take_us, give_us;
    u32 alloc;                              /* the allocator's mode, last allocation's mode, flags (a byte each) */
    u32 dump, dump_us, dump_bytes, held_us;
    u32 obc[2];                             /* R: the frame's black's copy D+256..262 (made before the firmware's
                                               correction) */
    u32 q_us[3];                            /* R: the requests' sums from the post (drv_dsp_res): to the setter, the
                                               setter to the callback (the engine), the callback to the wait's end */
#endif
} fxr_rec_t;

typedef struct {
    u32 on, stages, swap, plain;
    u32 ready;                              /* FX_BIT of the stages the phase can run */
    u32 wait_ms;
    drv_fxr_prog pg[FXR_PROGS];
    u32 look;                               /* the look's strengths now (core: drv_fxr_look): Bloom | Halation << 8 |
                                               mono << 17 (the black-and-white tables in force) */
    u32 white, black;                       /* the copy's white (the sensor's: 4095); the RAW's black (a setting: the
                                               frame's own is not found in the descriptor yet) */
    fxbh_set bloom;
    u32 snap_h[SNAPS], snap_v[SNAPS], snap_n;   /* W's: the job's handle and the strengths it was made with */
    u32 jobs, logged, lost;
    drv_dsp_res res;                        /* the engine's answers (here, not on the job task's stack) */
    fx_plan plan;                           /* R's plan (one job in the steps at a time: the job task) */
    u32 off_told;                           /* the core task's: the phase off while the engine keeps the leases, said */
    u32 back, back_told;                    /* R's: kept leases given back; the core task's: said */
    fxbh_reqs reqs;                         /* a layer's requests (here, not on the job task's stack: 816 bytes) */
    /* the lens on the mosaic (omk_fxlens.h): its stages, the set now (core: drv_fxr_lens), the records by set - 1
     * (core's arena: kept for good) and their CRCs; R's: the record parsed, the tables of tab_key (set | mono << 8 |
     * 1 << 16; 0 - none: made again for another set or colour), the plans and a block's words (here, not on the job
     * task's stack) */
    u32 lens, lset, lrec[DRV_LENS_SETS], tab_key;
    fxlens_rec rec;
    fxlens_tab tab;
    fxlens_ll ll;
    fxlens_lk lk;
    u32 blk[FXLENS_FXL_WORDS];
    /* Halation II (omk_fxh2.h; the only Halation): its settings; R's: its source made (1: the plan's hsrc), the job's
     * settings (black and white: fxh2_mono) and its plan (here, not on the job task's stack: R's frame is near its
     * limit) */
    u32 h2ok;
    fxh2_set h2set, h2job;
    fxh2_plan_t h2plan;
    /* the rows and records last before the debug build's tail: their sizes differ between the kinds (a debug tail each),
     * and the stages' fields above keep their places in both (tools/buildcheck.py --same) */
    fxr_own_t own[OWN];
    fxr_rec_t ring[RING];
#ifdef OMK_DEBUG
    u32 hold, dump_left, trace;
    u32 fail;                               /* [debug] fx_fail: the stages refused at their start (op_stage) */
    /* the dump: F fills the block and hands it over (state 1), the core task writes it (4 while writing) and frees it
     * (0); F skips a still while the block is not free */
    u32 d_state, d_buf, d_cap, d_rows, d_head[FXR_H_WORDS];
    u32 lcrc[DRV_LENS_SETS];                /* the lens's records' CRCs, for the dump */
#endif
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
void drv_tramp_fxr_raw(void);               /* thunks.s */
void drv_tramp_fxr_frame(void);

#ifdef OMK_DEBUG
static void crumb(u32 kind, u32 phase, u32 job, const u8 *h)
{
    volatile u32 *c = drv_probe_crumb();

    c[1] = kind << 28 | phase << 24 | (job & 0xffffff);
    c[2] = drv_ticks();
    c[3] = (u32)h;
}

/* [debug] fx_trace: a debug line of a step (W, R, F) or of a request of the engine, in the RAM log at once - it outlives a
 * reset, so a still that stops the camera shows the step it stopped at (R's record is logged only after the still) */
static void tr(volatile fxr_t *f, const char *fmt, ...)
{
    va_list ap;

    if (!f || !f->trace)
        return;
    va_start(ap, fmt);
    log_vprintf(OMK_LOG_DEBUG, fmt, ap);
    va_end(ap);
}
#define FXR_CRUMB(kind, phase, job, h) crumb(kind, phase, job, h)
#define FXR_TR(f, ...) tr(f, __VA_ARGS__)
#else
/* A release build: neither the crumbs nor the trace - no call, no text, the arguments not even read (some are the debug
 * build's fields of the record) */
#define FXR_CRUMB(kind, phase, job, h) ((void)0)
#define FXR_TR(f, ...) ((void)0)
#endif

static volatile fxr_rec_t *take(volatile fxr_t *f, u32 kind, const u8 *h)
{
    u32 st = drv_lock(), seq = f->jobs++, i;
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
#ifdef OMK_DEBUG
    {
        u32 c = *(const u32 *)(h + H_REQ);

        if (fx_dram(c, C_FILETYPE + 1))
            r->mode = *(const u16 *)(c + C_MODE) | (u32)*(const u8 *)(c + C_RAWJPEG) << 16 |
                      (u32)*(const u8 *)(c + C_FILETYPE) << 24;
        for (i = 0; i < 5; i++)
            r->desc[i] = *(const u32 *)(h + H_RAW + 4 * i);
    }
#endif
    FXR_CRUMB(kind, 1, r->job, h);
    return r;
}

static void done(volatile fxr_rec_t *r, const u8 *h)
{
    (void)h;                                /* (the crumb's: a debug build's) */
    r->seq = r->job;
    FXR_CRUMB(r->kind, 9, r->job, h);
}

/* The phase's flag into the JPEG's EXIF (fxraw.h fxr_exif_*): in the JPEG's own S (C+28), which the header's builder
 * copies after the job's end, in this task (0x60424f6f); written through S's address as the firmware gives it, on CPU 0
 * as the builder reads it */
static void exif_flag(const u8 *h, u32 code)
{
    u32 c = *(const u32 *)(h + H_REQ), s;
    char t[FXR_EXIF_FLAG];

    if (!fx_dram(c, C_FILETYPE + 1))
        return;
    s = *(const u32 *)(c + C_EXIF);
    if (!fx_dram(s, S_EXIF_END))
        return;
    fxr_exif_text(t, code);
    drv_exif_flag((u8 *)(uptr)s, t, FXR_EXIF_FLAG);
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

/* The list as W left it (a debug build's report) */
static void w_list(volatile fxr_rec_t *r, const u8 *h)
{
#ifdef OMK_DEBUG
    u32 i;

    r->n = *(const u16 *)(h + H_NSTEPS);
    for (i = 0; i < 6 && i < r->n && i < STEPS; i++)
        r->e[i] = step_fn(h, i);
#else
    (void)r;
    (void)h;
#endif
}

/* ---- W ---- */

/* The look's strengths the job is made with (W, the creator's task): R takes them, not those of its own time - a preset
 * changed while the still is processed does not change it */
static void snap(volatile fxr_t *f, const u8 *h)
{
    u32 st = drv_lock(), i, k = f->snap_n % SNAPS;

    for (i = 0; i < SNAPS; i++)
        if (f->snap_h[i] == (u32)h)
            k = i;                          /* the handle again: a new job in the same object */
    f->snap_h[k] = (u32)h;
    f->snap_v[k] = f->look | 1u << 16 | (f->lset & 0xff) << 20;
    f->snap_n++;
    drv_unlock(st);
}

static u32 snap_of(volatile fxr_t *f, const u8 *h)
{
    u32 i;

    for (i = 0; i < SNAPS; i++)
        if (f->snap_h[i] == (u32)h)
            return f->snap_v[i];
    return 0;
}

/* R (the descriptor checked): the frame's black from the descriptor (fxraw.h: D+240..246, REC filled it before the
 * job's steps; read only), checked; the layers' black - the frame's with [debug] fx_black = auto, else the setting.
 * Every R that gets here records it: the probe against the ORF's BlackLevel2 (= D+240..246 >> 2) */
static void black_take(volatile fxr_t *f, volatile fxr_rec_t *r, const u8 *h)
{
    u32 q[4], src, why, i, set = f->black == DRV_FXR_BLACK_AUTO ? FXR_BLACK_DEF : f->black;

    fxr_black_read(h + H_RAW, q);
    r->ob[0] = q[0] | q[1] << 16;
    r->ob[1] = q[2] | q[3] << 16;
#ifdef OMK_DEBUG
    {
        u32 c[4];                           /* the copy before the firmware's correction: the probe's */

        fxr_black_read(h + H_RAW + (FXR_D_OB_COPY - FXR_D_OB), c);
        r->obc[0] = c[0] | c[1] << 16;
        r->obc[1] = c[2] | c[3] << 16;
    }
#endif
    r->black = fxr_black_pick(set, f->black == DRV_FXR_BLACK_AUTO, q, &src, &why);
    r->bsrc = src | why << 8;
    /* the layers' black per plane (quarters of a code, omk_fxbh.h): the frame's own 4 when it is taken, else the
     * setting on every plane */
    for (i = 0; i < 4; i++)
        r->bq[i] = src == FXR_BS_FRAME ? q[i] : 4u * r->black;
}

/* Core task: the look's strengths now (0 - none: not the look's slot, or its rows say 0) and whether the tables in
 * force are black and white */
void drv_fxr_look(u32 bloom, u32 halation, u32 mono)
{
    volatile fxr_t *f = fxr();

    if (f)
        f->look = (bloom & 0xff) | (halation & 0xff) << 8 | (mono ? 1u : 0u) << 17;
}

/* Core task: the lens's set now (0 - none) */
void drv_fxr_lens(u32 set)
{
    volatile fxr_t *f = fxr();

    if (f)
        f->lset = set <= DRV_LENS_SETS || set == DRV_LENS_ABSENT ? set : 0;
}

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
    snap(f, h);
    FXR_TR(f, "fx: W h %08x: steps %u: %08x %08x %08x; look %08x, lens set %u", (u32)h, n, step_fn(h, 0), step_fn(h, 1),
       step_fn(h, 2), f->look, f->lset);
    if (n != 3 || step_fn(h, 0) != STEP_D248 || step_fn(h, 1) != STEP_MASK || step_fn(h, 2) != STEP_M901)
        r->why = W_LIST;
    else if (n + 6 > STEPS)                 /* R, F, the pass to the outputs, the selector's and room to spare */
        r->why = W_ROOM;
    else
        insert(h, n, 1, (u32)drv_tramp_fxr_raw);
    w_list(r, h);
    if (r->why && ((f->look & 0xffffu) || f->lset))
        exif_flag(h, r->why);               /* an effect asked, no step R: the flag now */
    FXR_TR(f, "fx: W h %08x: why %u", (u32)h, r->why);
    done(r, h);
    return !r->why;
}

u32 drv_fxr_frame_fn(void)
{
    return (u32)drv_tramp_fxr_frame;
}

/* graindrv.c's W before the planner (a still of the look with no grain): 1 - the plain route of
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
    snap(f, h);
    n = *(const u16 *)(h + H_NSTEPS);
    if (n != 3 || step_fn(h, 0) != STEP_1045 || step_fn(h, 1) != STEP_105E || step_fn(h, 2) != STEP_10BE) {
        r->why = W_LIST;                    /* the planner's other lists (P+25, P+21 2...): the stock's, as they are */
    } else {
        insert(h, n, 1, (u32)drv_tramp_fxr_raw);
        insert(h, n + 1, n + 1, (u32)drv_tramp_fxr_frame);
    }
    w_list(r, h);
    if (r->why && ((f->look & 0xffffu) || f->lset) && jpeg_job(h))
        exif_flag(h, r->why);
    FXR_TR(f, "fx: W h %08x: the plain route, steps %u, look %08x, lens set %u: why %u", (u32)h, n, f->look, f->lset, r->why);
    done(r, h);
}

/* ---- the lease's owner rows and the one return ---- */

static volatile fxr_own_t *own_of(volatile fxr_t *f, const u8 *h)
{
    u32 i;

    for (i = 0; i < OWN; i++)
        if (f->own[i].h == (u32)h && !f->own[i].kept)   /* (a kept row's handle may be a new job's by now) */
            return &f->own[i];
    return 0;
}

/* The owner rows kept (H3 too found a request of the engine pending) */
static u32 kept(volatile fxr_t *f)
{
    u32 i, n = 0;

    for (i = 0; i < OWN; i++)
        n += f->own[i].kept;
    return n;
}

/* R (CPU 0, the job's task, before its own requests): the rows kept at H3, given back once no request is pending - the
 * service posts one request at a time, so the one the row was kept for has had its answer and the engine no longer
 * writes into the lease. The row freed as the return does (h last); H3 does not take a kept row (own_of) */
static void kept_back(volatile fxr_t *f, volatile fxr_rec_t *r, const u8 *h)
{
    volatile fxr_own_t *o;
    u32 i, w[2];

    if (!kept(f) || drv_dsp_pending())
        return;
    for (i = 0; i < OWN; i++) {
        o = &f->own[i];
        if (!o->kept)
            continue;
        drv_fx_lease_give(o->lease, K_R, r->job, h, w);
        o->lease = 0;
        o->kept = 0;
        o->h = 0;                           /* last */
        f->back++;
    }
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
        if (*(const u32 *)(h + H_RAW) == o->input)
            *(u32 *)(h + H_RAW) = o->orig;
        else
            r->detail = *(const u32 *)(h + H_RAW);  /* someone else's by now: left as it is */
        o->swapped = 0;
    }
    if (drv_dsp_pending())
        return W_PENDING;                   /* the row stays: H3 tries again, else the lease is the engine's for good */
    drv_fx_lease_give(o->lease, kind, r->job, h, w);
#ifdef OMK_DEBUG
    r->free2 = w[0];
    r->give_us = w[1];
    r->held_us = drv_ticks_since(o->t0);
#endif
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
    u32 src, base, copy;                    /* the RAW; the lease's areas' base (fx_base); the copy (base + plan's copy) */
    u32 look;                               /* the job's strengths (W's snapshot): Bloom | Halation << 8 */
    u32 mono;                               /* 1 - the job's tables black and white (W's snapshot): Halation neutral,
                                               the lens's tables black and white */
    u32 m;                                  /* the small picture the mix takes (bus): M after the last layer that ended
                                               whole; 0 - none (the mix is the plain copy) */
    fxbh_shot shot;                         /* the frame's black, white and white balance (the layers' constants) */
    fxlens_shot ls;                         /* the same for the lens */
    u32 geo;                                /* the lens's block of the heights, where written (bus; 0 - not yet) */
    u32 nolayer;                            /* 1 - M0 not the cells' (the lens's layer failed, the cells again too) */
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

/* win_map with retries: the map does not wait (WIN_NOWAIT) and its semaphore has a few users a CPU, so a busy moment
 * (another user's map) is tried again, up to 5 times 1 ms apart. Only from the job's task: never under a lock */
static u32 win_wait(u32 bus, u32 len)
{
    u32 w, i;

    for (i = 0; !(w = win_map(bus, len)) && i < 5; i++)
        drv_sleep(1);
    return w;
}

/* The copy (the stage `mix` with no layer: the program FXC on the engine) in requests of at most `lines` rows */
/* One request of program k with its parameters already in its block (the caller's): the job's cancel, the request, the
 * engine's answer checked - the magic, and `rows` in its second word (0 - not checked); then the job's cancel again. 0,
 * or 1 (why in the record; `at` - the request's first row, for the line) */
static int run_req(fxr_ctx_t *x, u32 k, u32 rows, u32 at)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    volatile drv_fxr_prog *g = &f->pg[k];
    drv_dsp_req q;
    int rc;

    mem_set(&q, 0, sizeof(q));
    q.prog = g->prog;
    q.par = g->par;
    q.par_bytes = g->par_bytes;
    q.par_local = g->par_local;
    q.cst = g->cst;
    q.cst_bytes = g->cst_bytes;
    q.cst_local = g->cst_local;
    q.res_local = g->res_local;
    q.res_words = g->res_words;
    q.wait_ms = f->wait_ms;
    FXR_TR(f, "fx: R request %u: program %u at %08x, parameters %08x (%u bytes), rows %u, at %u", r->reqs + 1, k, q.prog,
       q.par, q.par_bytes, rows, at);
    if (drv_fw_job_cancel(x->h + H_P, x->h + H_CANCEL)) {
        r->detail = 0xcc000000u | at;       /* cancelled before it: no request (up to tens of ms each) */
        return 1;
    }
    rc = drv_dsp_run(&q, (drv_dsp_res *)&f->res);
    r->reqs++;
    FXR_TR(f, "fx: R request %u: rc %d, outcome %u (rejected %u), result %08x %08x %08x, %u us", r->reqs, rc, f->res.outcome,
       f->res.rejected, f->res.res[0], f->res.res[1], f->res.res[2], f->res.waited_us);
#ifdef OMK_DEBUG
    if (!rc && f->res.done_us >= f->res.start_us && f->res.waited_us >= f->res.done_us) {
        r->q_us[0] += f->res.start_us;
        r->q_us[1] += f->res.done_us - f->res.start_us;
        r->q_us[2] += f->res.waited_us - f->res.done_us;
    }
#endif
    if (rc) {
        r->dsp_rc = (u32)rc;
        r->detail = k << 24 | at;
        return 1;
    }
    if (f->res.outcome != DRV_DSP_OK || f->res.res_n < g->res_words || f->res.res[0] != g->magic ||
        (rows && f->res.res[1] != rows)) {
        r->dsp_out = f->res.outcome | f->res.rejected << 8;
        r->dsp_res[0] = f->res.res[0];
        r->dsp_res[1] = f->res.res[1];
        r->dsp_res[2] = f->res.res[2];
        r->dsp_res[3] = f->res.res[3];
        r->detail = k << 24 | at;
        return 1;
    }
    if (drv_fw_job_cancel(x->h + H_P, x->h + H_CANCEL)) {
        r->detail = 0xcc000000u | at;
        return 1;
    }
    return 0;
}

FXR_STAGE static int st_copy(fxr_ctx_t *x)
{
    volatile drv_fxr_prog *g = &x->f->pg[FXR_P_COPY];
    volatile u32 *par = (volatile u32 *)g->par;
    u32 i, n, first, pitch = x->g.pitch;

    for (i = 0; (n = fxr_band(x->g.rows, g->lines, i, &first)); i++) {
        par[0] = x->src + first * pitch;
        par[1] = x->copy + first * pitch;
        par[2] = pitch;
        par[3] = n - 1;
        if (run_req(x, FXR_P_COPY, n, first))
            return 1;
    }
    return 0;
}

/* The frame's rows above and below the area (12 each), as they are, by the copy's program FXC */
FXR_STAGE static int st_edges(fxr_ctx_t *x)
{
    volatile drv_fxr_prog *c = &x->f->pg[FXR_P_COPY];
    volatile u32 *cp = (volatile u32 *)c->par;
    u32 i, n, pitch = x->g.pitch, y;

    for (i = 0; i < 2; i++) {
        y = i ? x->g.y + x->g.h : 0;
        n = i ? x->g.rows - y : x->g.y;
        if (!n)
            continue;
        cp[0] = x->src + y * pitch;
        cp[1] = x->copy + y * pitch;
        cp[2] = pitch;
        cp[3] = n - 1;
        if (run_req(x, FXR_P_COPY, n, y))
            return 1;
    }
    return 0;
}

/* The mix with the layers (the program FXM): copy = clamp(RAW + the bilinear enlargement of (M - M0) / 4, white) over
 * the area's rows, in requests of `lines` rows of cells; the frame's rows above and below the area (FXM writes the
 * area's rows alone) by st_edges. Its parameters (44 bytes): the RAW's and the copy's row 12 + 4 x row0, the row step,
 * M0 and M (the plane p00's row of cells 0), the planes' row pitch and stride, row0, the area's rows of cells, rows of
 * cells - 1, white; its answer: magic, rows of cells, RAW rows written, the ring's next row. After the lens's kernel
 * (in_place 1) the copy is its source as well (a row read before it is written) and the kernel wrote the edges */
FXR_STAGE static int st_mix(fxr_ctx_t *x, const fx_plan *p, u32 in_place)
{
    volatile fxr_t *f = x->f;
    volatile drv_fxr_prog *g = &f->pg[FXR_P_MIX];
    volatile u32 *par = (volatile u32 *)g->par;
    u32 i, n, first, pitch = x->g.pitch, cells = x->g.h / FX_CELL, y;

    if (!in_place && st_edges(x))
        return 1;
    for (i = 0; (n = fxr_band(cells, g->lines, i, &first)); i++) {
        y = x->g.y + first * FX_CELL;
        par[0] = (in_place ? x->copy : x->src) + y * pitch;
        par[1] = x->copy + y * pitch;
        par[2] = pitch;
        par[3] = x->base + p->m0;
        par[4] = x->m;
        par[5] = fx_plane_row(&x->g);
        par[6] = p->plane_bytes;
        par[7] = first;
        par[8] = cells;
        par[9] = n - 1;
        par[10] = f->white;
        if (run_req(x, FXR_P_MIX, n, first))
            return 1;
        if (f->res.res[2] != FX_CELL * n) {
            x->r->detail = FXR_P_MIX << 24 | first;
            return 1;
        }
    }
    return 0;
}

/* Halation II (omk_fxh2.h): the requests one by one (FXD, FXG, FXU by omk_fxbh.h's numbers, and FXP), each one's
 * parameters into its program's block; `at` numbers them in the record (detail) */
FXR_STAGE static int h2_reqs(fxr_ctx_t *x, const fxbh_reqs *q, u32 at)
{
    volatile fxr_t *f = x->f;
    volatile u32 *par;
    u32 i, k, n;

    for (i = 0; i < q->n; i++) {
        k = q->prog[i] == FXH2_FXP ? FXR_P_FXP : FXR_P_L0 + q->prog[i];
        if (q->bytes[i] != f->pg[k].par_bytes) {
            x->r->detail = 0xbc000000u | k << 8 | (at + i);
            return 1;
        }
        par = (volatile u32 *)f->pg[k].par;
        for (n = 0; n < q->bytes[i] / 4; n++)
            par[n] = q->w[i][n];
        if (run_req(x, k, 0, at + i))
            return 1;
    }
    return 0;
}

/* M0's cells past FXK's read (163 vectors of 32 pixels: the cells 1304 .. 1311 of a row) are zeros: the halo of a
 * light near the frame's right edge took those zeros in (-4 .. -21 % at the edge). Before a layer reads M0 (st_edge:
 * the lens's FXW, Bloom, Halation and Halation II's source) each plane row's cells there := its last cell read, through
 * the window: the window maps the whole bank, so one map a plane (two where the
 * plane crosses a bank; a row whose few words cross it, word by word), and a row costs one read and four writes past
 * the cache (a map a piece of 24 rows was 59 ms on the camera). 0, or 1 (M0 partly filled) */
#define M0_READ (163u * 32u / FX_CELL)
#define M0_EDGE_MS 6u                       /* its estimate for `lensl` (4 maps, 3888 rows of 5 words past the cache) */
static int m0_win(u32 a, u32 len, u32 *w)
{
    return !(*w = win_wait(a, len));
}

static int m0_edge(fxr_ctx_t *x, const fx_plan *p)
{
    u32 pitch = fx_plane_row(&x->g), cells = pitch / 2u, rows = x->g.h / FX_CELL, span, nw, k, y, n, a, w, i, j, v;
    volatile u32 *q;

    if (cells <= M0_READ)
        return 0;
    nw = (cells - M0_READ) / 2u;            /* the words to fill a row; the read one before them */
    span = 4u * (nw + 1u);
    for (k = 0; k < 4u; k++)
        for (y = 0; y < rows; y += n) {
            a = x->base + p->m0 + k * p->plane_bytes + y * pitch + 2u * (M0_READ - 2u);
            if ((a & OP_BANK_MASK) + span > OP_BANK) {      /* this row's words cross the bank */
                n = 1;
                if (m0_win(a, 4, &w))
                    return 1;
                v = *(volatile u32 *)w >> 16;
                drv_fw_win_unmap(w);
                for (i = 1; i <= nw; i++) {
                    if (m0_win(a + 4u * i, 4, &w))
                        return 1;
                    *(volatile u32 *)w = v | v << 16;
                    drv_fw_win_unmap(w);
                }
                continue;
            }
            n = (OP_BANK - (a & OP_BANK_MASK) - span) / pitch + 1u;
            if (n > rows - y)
                n = rows - y;
            if (m0_win(a, (n - 1u) * pitch + span, &w))
                return 1;
            for (q = (volatile u32 *)w, i = 0; i < n; i++, q += pitch / 4u) {
                v = q[0] >> 16;
                v |= v << 16;
                q[1] = v;
                if (nw == 4u) {
                    q[2] = v;
                    q[3] = v;
                    q[4] = v;
                } else
                    for (j = 2; j <= nw; j++)
                        q[j] = v;
            }
            drv_fw_win_unmap(w);
        }
    return 0;
}

/* M0's right edge once a step, right after the cells, when a layer reads M0 (the lens's FXW, Bloom, Halation and
 * Halation II's source - with or without the lens): m0_edge, its time traced; the record's lens word bit 25 tells the
 * model. A failure leaves the zeros there (the bit clear) */
FXR_STAGE static void st_edge(fxr_ctx_t *x, const fx_plan *p)
{
#ifdef OMK_DEBUG
    u32 t = drv_ticks();                    /* (the trace's) */
#endif
    int rc = m0_edge(x, p);

    if (!rc)
        x->r->lens |= 1u << 25;
    FXR_TR(x->f, "fx: R M0's right edge: %s, %u us", rc ? "failed" : "filled", drv_ticks_since(t));
}

#define H2_REQ 0xffffu                      /* fxr_rec_t.h2_rc: a request of the source failed (detail: which) */

/* Halation II's source, right after the cells (op_stage): from M0 as the RAW gives it - before the lens's layer writes
 * M0 in place, so the lens's own halo and blur do not feed it - into its own working memory (the plan's hsrc: R, G, B
 * of the grid D), weighed by its compactness, blurred and shaped into the layer (6 requests; 4 with no weight); the
 * stage `halation` adds it into M (st_h2add). The job's settings: black and white - neutral (fxh2_mono). Its time and
 * result into the record; a failure leaves Halation out (f->h2ok 0) */
FXR_STAGE static void st_h2src(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    fxbh_reqs *q = (fxbh_reqs *)&f->reqs;
    fxh2_set *s = (fxh2_set *)&f->h2job;
    u32 t = drv_ticks(), i;
    int rc;

    for (i = 0; i < sizeof(*s) / 2; i++)
        ((volatile u16 *)s)[i] = ((const volatile u16 *)&f->h2set)[i];
    if (x->mono)
        fxh2_mono(s);
    rc = fxh2_source(s, x->look >> 8 & 0xff, &x->shot, x->base + p->m0, x->base + p->hsrc, (fxh2_plan_t *)&f->h2plan, q);
    if (!rc && h2_reqs(x, q, 0x80))
        rc = (int)H2_REQ;
    f->h2ok = !rc;
    x->r->h2_rc = (u32)rc & 0xffffu;
    x->r->h2_us = drv_ticks_since(t);
    FXR_TR(f, "fx: R halation II source: %d (%s), %u requests, %u us, hsrc %08x", rc, rc == (int)H2_REQ ? "request" :
       fxh2_why(rc), q->n, x->r->h2_us, x->base + p->hsrc);
}

/* Halation II's addition (the stage `halation`): FXU from hsrc into M, its target M after the layers before it (M0 if
 * none ended whole) - as Bloom; no source made - out */
FXR_STAGE static int st_h2add(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    fxbh_reqs *q = (fxbh_reqs *)&f->reqs;
    u32 m = x->base + p->m, in = x->m ? x->m : x->base + p->m0;
    int rc;

    if (!f->h2ok) {
        x->r->detail = 0xbd000000u | x->r->h2_rc;
        return 1;
    }
    rc = fxh2_add((const fxh2_set *)&f->h2job, x->look >> 8 & 0xff, &x->shot, in, m, x->base + p->hsrc,
                  (fxh2_plan_t *)&f->h2plan, q);
    if (rc) {
        x->r->detail = 0xbb000000u | (u32)(rc & 0xffff);
        return 1;
    }
    if (h2_reqs(x, q, 0)) {
        if (in == m)
            x->m = 0;                       /* M written in place, not whole: no layer for the mix */
        return 1;
    }
    x->m = m;
    return 0;
}

/* A layer: Bloom (the programs FXD, FXG, FXU, their parameters by omk_fxbh.h from the settings, the job's strength and
 * the frame's white balance) or Halation (II: st_h2add). Its source from M after the layers before it (M0 if none ended
 * whole), its addition into M. Bloom writes M from M0 (M0 stays whole); a layer that writes M in place leaves it half
 * with it after a failure in its last request, so the mix then takes no layer at all (x->m 0: the plain copy, the still
 * without the effects) */
FXR_STAGE static int st_layer(fxr_ctx_t *x, const fx_plan *p, u32 s)
{
    volatile fxr_t *f = x->f;
    fxbh_reqs *q = (fxbh_reqs *)&f->reqs;
    u32 i, k, n, m = x->base + p->m, in = x->m ? x->m : x->base + p->m0;
    volatile u32 *par;
    int rc;

    if (x->nolayer)
        return 1;
    if (s == FX_HALATION)
        return st_h2add(x, p);
    /* (the settings: written at setup, read only after it) */
    rc = fxbh_bloom((const fxbh_set *)&f->bloom, x->look & 0xff, &x->shot, in, m, x->base + p->scratch, q);
    if (rc) {
        x->r->detail = 0xbb000000u | (u32)(rc & 0xffff);
        return 1;
    }
    for (i = 0; i < q->n; i++) {
        k = FXR_P_L0 + q->prog[i];
        if (q->bytes[i] != f->pg[k].par_bytes) {
            x->r->detail = 0xbc000000u | k << 8 | i;
            goto bad;
        }
        par = (volatile u32 *)f->pg[k].par;
        for (n = 0; n < q->bytes[i] / 4; n++)
            par[n] = q->w[i][n];
        if (run_req(x, k, 0, i))
            goto bad;
    }
    x->m = m;
    return 0;
bad:
    if (in == m)
        x->m = 0;                           /* M written in place, not whole: no layer for the mix */
    return 1;
}

/* The debug mark (the CPU through the window: 16 rows, 134 KB) */
/* The source (the program FXK on the engine): the sums of the area's 4 x 4 cells per colour of the mosaic into the
 * planes M0 (p00, p01, p10, p11; a plane's row fx_plane_row, the cells of the RAW row from its pixel 0), in requests of at
 * most `lines` rows of cells. Its parameters: the RAW's first row of the band, the plane p00's row, the plane's row
 * pitch, the plane stride, rows of cells - 1; its answer: magic, rows of cells, the four planes' lane sums */
FXR_STAGE static int st_cells(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    volatile drv_fxr_prog *g = &f->pg[FXR_P_CELLS];
    volatile u32 *par = (volatile u32 *)g->par;
    u32 i, n, first, row = fx_plane_row(&x->g), cells = x->g.h / FX_CELL;

    for (i = 0; (n = fxr_band(cells, g->lines, i, &first)); i++) {
        par[0] = x->src + (x->g.y + first * FX_CELL) * x->g.pitch;
        par[1] = x->base + p->m0 + first * row;
        par[2] = row;
        par[3] = p->plane_bytes;
        par[4] = n - 1;
        if (run_req(x, FXR_P_CELLS, n, first))
            return 1;
        r->dsp_res[0] = f->res.res[2];      /* the last request's lane sums (the PC's model checks them) */
        r->dsp_res[1] = f->res.res[3];
        r->dsp_res[2] = f->res.res[4];
        r->dsp_res[3] = f->res.res[5];
    }
    return 0;
}

/* ---- the lens on the mosaic (omk_fxlens.h) ---- */

#ifdef OMK_DEBUG
static u32 across(u32 a, u32 n);
#endif
static u32 planned(const fx_plan *p, u32 s);

enum { LR_NONE, LR_SET, LR_REC, LR_TABLES, LR_PLAN, LR_ROOM, LR_WIN, LR_ADDR, LR_ABSENT, LR_PROG, LR_COUNT };
static const char *const lr_text[LR_COUNT] = {"?", "no set", "its record refused", "its tables refused",
                                              "the still's plan refused", "no room in the scratch",
                                              "no window for its blocks", "a request refused",
                                              "its table not on the card", "its programs not all loaded"};

/* bytes at bus through the window, in pieces of a bank each and DUMP_PIECE at most: the lens's block of the heights
 * (geo 1: the words of fxlens_geo_word from its start), else zeros. 0, or 1 (no window) */
static int win_words(u32 bus, u32 bytes, int geo)
{
    u32 off, n, k, i, w, j;

    for (off = 0; off < bytes; off += n) {
        n = bytes - off < DUMP_PIECE ? bytes - off : DUMP_PIECE;
        k = OP_BANK - ((bus + off) & OP_BANK_MASK);
        if (n > k)
            n = k;
        w = win_wait(bus + off, n);
        if (!w)
            return 1;
        for (i = 0; i < n / 4; i++) {
            j = (off / 4 + i) * 2;
            ((volatile u32 *)w)[i] = geo ? fxlens_geo_word(j) | fxlens_geo_word(j + 1) << 16 : 0;
        }
        drv_fw_win_unmap(w);
    }
    return 0;
}

/* A block of bytes into program k's parameters (its size the program's): 0, or 1 */
static int req_put(fxr_ctx_t *x, u32 k, const volatile u32 *w, u32 bytes, u32 at)
{
    volatile drv_fxr_prog *g = &x->f->pg[k];
    volatile u32 *par = (volatile u32 *)g->par;
    u32 i;

    if (bytes != g->par_bytes) {
        x->r->detail = 0xbc000000u | k << 8 | (at & 0xff);
        return 1;
    }
    for (i = 0; i < bytes / 4; i++)
        par[i] = w[i];
    return 0;
}

/* The block of the heights at bus: written through the window, unless it is there already (this lease) */
static int geo_put(fxr_ctx_t *x, u32 bus)
{
    if (x->geo == bus)
        return 0;
    x->geo = 0;
    if (win_words(bus, FXLENS_GEO_BYTES, 1)) {
        x->r->lrc = LR_WIN << 8;
        return 1;
    }
    x->geo = bus;
    return 0;
}

/* The kernel of a record that keeps no light in it (fxlens_nocore): the area's rows by FXB - the planes' black in the
 * area's columns, the RAW outside them, as FXL writes them with keep 0 - in requests of `lines` rows, the rows above and
 * below by FXC; no FXH, no working memory */
FXR_STAGE static int st_fxb(fxr_ctx_t *x, const fxlens_lk *k)
{
    volatile drv_fxr_prog *g = &x->f->pg[FXR_P_FXB];
    u32 *blk = (u32 *)x->f->blk, i, n, first;

    x->r->lens |= 1u << 26;
    if (st_edges(x))
        return 1;
    for (i = 0; (n = fxr_band(x->g.h, g->lines, i, &first)); i++) {
        fxlens_fxb_words(k, x->src, x->copy, x->g.pitch, x->g.y + first, n, x->g.x, x->g.w, blk);
        if (req_put(x, FXR_P_FXB, blk, FXLENS_FXB_BYTES, i) || run_req(x, FXR_P_FXB, n, x->g.y + first))
            return 1;
    }
    return 0;
}

/* The lens's layer's plan (f->ll, f->reqs) and the place of its block of the heights, which its working memory follows:
 * the scratch's start, or past the bank's boundary when that memory would lie across it. 0 (*geo), else the refusal
 * (r->lrc's word: LR_ROOM, LR_PLAN with fxlens_lensl's code). The kernel asks it too (st_lensk): its FXL reads the
 * heights there, so the layer finds them written */
FXR_STAGE static u32 st_lensl_where(fxr_ctx_t *x, const fx_plan *p, u32 *geo)
{
    volatile fxr_t *f = x->f;
    fxlens_ll *ll = (fxlens_ll *)&f->ll;
    const fxlens_tab *t = (const fxlens_tab *)&f->tab;
    fxbh_reqs *q = (fxbh_reqs *)&f->reqs;
    u32 a = x->base + p->scratch, m0 = x->base + p->m0, m = x->base + p->m, need, off;
    int rc;

    *geo = a;
    rc = fxlens_lensl(t, &x->ls, m0, m, a + FXLENS_GEO_BYTES, a, ll, q);
    if (rc)
        return LR_PLAN << 8 | (u32)(rc & 0xff);
    need = FXLENS_GEO_BYTES + ll->lay.bytes;
    off = fxlens_place(a, p->scratch_bytes, OP_BANK, need);
    if (need > p->scratch_bytes)
        return LR_ROOM << 8;
    if (off)
        rc = fxlens_lensl(t, &x->ls, m0, m, a + off + FXLENS_GEO_BYTES, a + off, ll, q);
    *geo = a + off;
    return rc ? LR_PLAN << 8 | (u32)(rc & 0xff) : 0;
}

/* The lens's kernel (FXH, FXL by bands; the edges by FXC) into the copy. The bands' working memory and the block of the
 * heights lie in the longest run within one bank of the bus (the window's rule, and the engine's streams kept in one
 * bank) of the scratch, or of M when the plan has a layer: no stage before this one writes M (the cells write M0
 * alone; the layers come after the kernel), so M's 4 planes - the scratch's size - are free here. The run with the
 * fewest bands is taken (5 at least; the scratch first when even): on the camera's lease the bank's boundary lies
 * 5.4 MB into the scratch - 9 bands there, 5 in M; the kernel took 267..281 ms in 9 bands against 234 ms in 5 (the
 * probes of the lens on the camera). None fits - across, logged. With the bands in M and the lens's layer after it, the
 * heights go where the layer takes them, in the scratch (st_lensl_where; within one bank): written once a still, not
 * once for each stage (13 KB through the window, about 1 ms) */
FXR_STAGE static int st_lensk(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    fxlens_lk *k = (fxlens_lk *)&f->lk;
    const fxlens_tab *t = (const fxlens_tab *)&f->tab;
    u32 *blk = (u32 *)f->blk, a = x->base + p->scratch, off, room, nb, geo, lay, b, i0, n, kk, rows, pairs, moff, mb,
        in_m = 0, g;
    int rc;

    rc = fxlens_kernel(t, &x->ls, k);
    FXR_TR(f, "fx: R lensk: kernel %d", rc);
    if (rc) {
        r->lrc = LR_PLAN << 8 | (u32)(rc & 0xff);
        return 1;
    }
    if (f->pg[FXR_P_FXB].prog && fxlens_nocore(t))
        return st_fxb(x, k);
    room = fxlens_room(a, p->scratch_bytes, OP_BANK, &off);
    nb = room > FXLENS_GEO_BYTES ? fxlens_bands_for(room - FXLENS_GEO_BYTES) : 0;
    if (planned(p, FX_LENSL) || planned(p, FX_BLOOM) || planned(p, FX_HALATION)) {
        room = fxlens_room(x->base + p->m, 4u * p->plane_bytes, OP_BANK, &moff);
        mb = room > FXLENS_GEO_BYTES ? fxlens_bands_for(room - FXLENS_GEO_BYTES) : 0;
        if (mb && (!nb || mb < nb)) {
            a = x->base + p->m;
            off = moff;
            nb = mb;
            in_m = 1;
        }
    }
    if (!nb) {
        off = 0;
        nb = fxlens_bands_for(p->scratch_bytes - FXLENS_GEO_BYTES);
    }
    if (!nb) {
        r->lrc = LR_ROOM << 8;
        return 1;
    }
    geo = a + off;
    lay = geo + FXLENS_GEO_BYTES;
    if (in_m && planned(p, FX_LENSL) && !st_lensl_where(x, p, &g) &&
        !((g ^ (g + FXLENS_GEO_BYTES - 1u)) & ~OP_BANK_MASK))
        geo = g;                            /* the layer's place, in the scratch: the bands alone in M */
    r->lens |= nb << 16 | in_m << 24;
    FXR_TR(f, "fx: R lensk: %u bands, in M %u, the heights at %08x", nb, in_m, geo);
#ifdef OMK_DEBUG
    r->cross |= across(lay - FXLENS_GEO_BYTES, FXLENS_GEO_BYTES + fxlens_lensk_bytes(nb)) << 4;
#endif
    if (geo_put(x, geo))
        return 1;
    if (geo == lay - FXLENS_GEO_BYTES && in_m)
        x->geo = 0;                         /* the layers write M next: the block is not kept there for `lensl` */
    if (st_edges(x))
        return 1;
    for (b = 0; (n = fxlens_band(nb, b, &i0)) != 0; b++) {
        FXR_TR(f, "fx: R lensk: band %u, rows %u from %u", b, n, i0);
        pairs = n + 2u * FXLENS_LAY_PAD;
        for (kk = 0; kk < pairs; kk += rows) {
            rows = pairs - kk < FXLENS_FXH_ROWS ? pairs - kk : FXLENS_FXH_ROWS;
            fxlens_fxh_words(k, x->src, lay + kk * FXLENS_LAY_ROW, i0 - FXLENS_LAY_PAD + kk, rows, blk);
            if (req_put(x, FXR_P_FXH, blk, FXLENS_FXH_BYTES, b) || run_req(x, FXR_P_FXH, rows, i0 + kk))
                return 1;
            if (f->res.res[2] != i0 - FXLENS_LAY_PAD + kk + rows) {
                r->detail = FXR_P_FXH << 24 | (i0 + kk);
                return 1;
            }
        }
        rc = fxlens_fxl_words(k, t, lay, x->copy + 2u * i0 * x->g.pitch, i0, n, 0, FXLENS_RIBBONS, geo, blk);
        if (rc) {
            r->lrc = LR_ADDR << 8 | (u32)(rc & 0xff);
            return 1;
        }
        if (req_put(x, FXR_P_FXL, blk, FXLENS_FXL_BYTES, b) || run_req(x, FXR_P_FXL, FXLENS_RIBBONS, i0))
            return 1;
        if (f->res.res[2] != FXLENS_RIBBONS * 2u * n) {
            r->detail = FXR_P_FXL << 24 | i0;
            return 1;
        }
    }
    return 0;
}

/* The lens's layer: FXW (M0 := the light the lens keeps, in place, and the levels' sources on the grid D), then the
 * levels by Bloom's programs (FXD, FXG, FXU) into M = M0 + the halo. Its working memory (1.9 MB at most) and the block
 * of the heights where they lie within one bank; the zeros the plan needs written first. A failure from FXW on leaves
 * M0 not the cells' any more: the cells again (FXK, 35 ms) and the lens's kernel not taken (the mix from the RAW, the
 * layers after it from the cells) - the still as without the lens; the cells failing too, no layer at all */
FXR_STAGE static int st_lensl(fxr_ctx_t *x, const fx_plan *p)
{
    volatile fxr_t *f = x->f;
    volatile fxr_rec_t *r = x->r;
    fxlens_ll *ll = (fxlens_ll *)&f->ll;
    const fxlens_tab *t = (const fxlens_tab *)&f->tab;
    u32 *blk = (u32 *)f->blk, geo, i, d0, n, k, why;
    int rc;

    why = st_lensl_where(x, p, &geo);
#ifdef OMK_DEBUG
    if (!why)
        r->cross |= across(geo, FXLENS_GEO_BYTES + ll->lay.bytes) << 5;
#endif
    FXR_TR(f, "fx: R lensl: plan %x: levels %u, on M %u (em %u), through D %u, FXW %u, requests %u, zeros %u, working "
       "memory %u at %08x (heights %08x), M0 %08x, M %08x", why, t->nl, ll->lp.m_lev, ll->lp.em, ll->lp.ndl, ll->fxw,
       ll->n, ll->zeros, ll->lay.bytes, geo + FXLENS_GEO_BYTES, geo, x->base + p->m0, x->base + p->m);
    if (!why && ll->lp.m_lev != FXLENS_NONE &&
        (!f->pg[FXR_P_FXA].prog || !f->pg[t->grid[ll->lp.m_lev] == FXLENS_R ? FXR_P_FXO : FXR_P_FXGM].prog))
        why = LR_PLAN << 8 | (u32)(FXLENS_E_LEVEL & 0xff);   /* a level on M without FXGM.DSP and FXA.DSP, a ring
                                                               without FXO.DSP */
    if (why) {
        r->lrc = why;
        return 1;
    }
    if (geo_put(x, geo))
        return 1;
    for (i = 0; i < ll->zeros; i++)
        if (win_words(ll->zoff[i], ll->zbytes[i], 0)) {
            r->lrc = LR_WIN << 8;
            return 1;
        }
    if (!(r->lens >> 25 & 1u)) {           /* st_edge (after the cells) failed: FXW would take the zeros in */
        r->lrc = LR_WIN << 8;
        goto bad;
    }
    for (i = 0; i < ll->fxw; i++) {           /* (the mode M first: it reads M0 before FXW writes Mk there) */
        rc = fxlens_fxw_req(ll, t, i, blk, &d0, &n);
        FXR_TR(f, "fx: R lensl: FXW %u: %d, rows of D %u from %u", i, rc, n, d0);
        if (rc) {
            r->lrc = LR_ADDR << 8 | (u32)(rc & 0xff);
            return 1;
        }
        if (req_put(x, FXR_P_FXW, blk, FXLENS_FXW_BYTES, i) || run_req(x, FXR_P_FXW, n, d0))
            goto bad;
    }
    for (i = 0; i < ll->n; i++) {
        FXR_TR(f, "fx: R lensl: request %u of %u: program %u, words %08x %08x %08x %08x", i + 1, ll->n, ll->prog[i],
           ll->w[i][0], ll->w[i][1], ll->w[i][2], ll->w[i][3]);
        if (ll->prog[i] == FXLENS_FXO) {    /* the ring's block from its plane and column buffers */
            fxlens_fxo_words(t, ll->w[i], blk);
            if (req_put(x, FXR_P_FXO, blk, FXLENS_FXO_BYTES, i) || run_req(x, FXR_P_FXO, 0, i))
                goto bad;
            continue;
        }
        k = ll->prog[i] == FXLENS_FXGM ? FXR_P_FXGM : ll->prog[i] == FXLENS_FXA ? FXR_P_FXA : FXR_P_L0 + ll->prog[i];
        if (req_put(x, k, ll->w[i], ll->bytes[i], i) || run_req(x, k, 0, i))
            goto bad;
    }
    if (ll->m_written)
        x->m = x->base + p->m;              /* (else no level: M0 = the light kept, M not written) */
    return 0;
bad:
    x->m = 0;                               /* (the stage fails: the mix takes the RAW, fx_mix_kernel) */
    if (st_cells(x, p)) {
        x->nolayer = 1;
    } else if (r->lens >> 25 & 1u) {        /* the cells anew: M0's edge zeros again, filled anew for the layers */
        r->lens &= ~(1u << 25);
        st_edge(x, p);
    }
    return 1;
}

#ifdef OMK_DEBUG
FXR_STAGE static int st_mark(fxr_ctx_t *x)
{
    u32 y0 = fxr_mark_y(&x->g), bus, w, y;

    for (y = 0; y < FXR_MARK_ROWS; y++) {   /* a row at a time: the copy may lie across a bank of the bus */
        bus = x->copy + (y0 + y) * x->g.pitch;
        w = win_map(bus, x->g.pitch);
        if (!w)
            return 1;                       /* (a row across the bank boundary: the rows before it keep the mark) */
        fxr_mark_row((volatile u32 *)w, x->g.width, x->g.x, x->g.w, FXR_MARK_ADD);
        drv_fw_win_unmap(w);
    }
    return 0;
}
#endif

/* The mix: after the lens's kernel (taken: fx_mix_kernel) M - M0 in place over its copy, or nothing with no layer (the
 * copy is whole); else from the RAW, or the plain copy with no layer */
FXR_STAGE static int st_mix_any(fxr_ctx_t *x, const fx_plan *p, u32 done_bits)
{
    if (fx_mix_kernel(p, done_bits))
        return x->m ? st_mix(x, p, 1) : 0;
    return x->m ? st_mix(x, p, 0) : st_copy(x);
}

/* 1 - stage s is in the plan */
static u32 planned(const fx_plan *p, u32 s)
{
    u32 i;

    for (i = 0; i < p->n; i++)
        if (p->st[i] == s)
            return 1;
    return 0;
}

static int op_stage(void *ctx, const fx_plan *p, u32 s, u32 done_bits)
{
    fxr_ctx_t *x = (fxr_ctx_t *)ctx;
    u32 t = drv_ticks();
    int rc;

    FXR_CRUMB(K_R, 6, x->r->job, x->h);
    FXR_TR(x->f, "fx: R stage %s (done %x)", stage_text[s], done_bits);
    /* the lens's layer without its kernel planned and failed: out (its halo over the RAW's light would add light) */
    if (s == FX_LENSL && planned(p, FX_LENSK) && !(done_bits & FX_BIT(FX_LENSK)))
        rc = 1;
#ifdef OMK_DEBUG
    else if (x->f->fail >> s & 1)
        rc = 1;                             /* [debug] fx_fail: as an early refusal of the stage (no request sent) */
#endif
    else
        rc = s == FX_MIX_STAGE ? st_mix_any(x, p, done_bits) : s == FX_CELLS ? st_cells(x, p) :
             s == FX_BLOOM || s == FX_HALATION ? st_layer(x, p, s) : s == FX_LENSK ? st_lensk(x, p) :
             s == FX_LENSL ? st_lensl(x, p) :
#ifdef OMK_DEBUG
             s == FX_MARK ? st_mark(x) :     /* (a release build's plan never has it: fx_have.debug 0) */
#endif
             1;
    x->r->st_us[s] = drv_ticks_since(t);
    FXR_TR(x->f, "fx: R stage %s: %s, %u us; lens %08x, refusal %08x, detail %08x", stage_text[s], rc ? "failed" : "done",
       x->r->st_us[s], x->r->lens, x->r->lrc, x->r->detail);
    if (s == FX_CELLS && !rc && (planned(p, FX_LENSL) || planned(p, FX_BLOOM) || planned(p, FX_HALATION)))
        st_edge(x, p);
    if (s == FX_CELLS && !rc && planned(p, FX_HALATION))
        st_h2src(x, p);                     /* Halation II's source: from the cells, before the lens */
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
    *(u32 *)(x->h + H_RAW) = x->copy;
    o->swapped = 1;
    drv_unlock(st);
    FXR_CRUMB(K_R, 7, x->r->job, x->h);
    return 0;
}

/* One guard at `at` (FX_GUARD bytes, 64-aligned: never across a bank of the bus): written (put) or the words not as
 * written; 0x100 - not mapped (the window stayed busy through win_wait's retries: on the camera a single try missed it in
 * 2 of 633 F steps, the lease whole) */
static u32 guard_one(u32 at, u32 lease, int put)
{
    u32 w = win_wait(at, FX_GUARD), n = 0;

    if (!w)
        return 0x100;
    if (put)
        fxr_guard_put((volatile u32 *)w, lease);
    else
        n = fxr_guard_bad((const volatile u32 *)w, lease);
    drv_fw_win_unmap(w);
    return n;
}

#ifdef OMK_DEBUG
/* 1 - [a, a + n) lies across a bank of the bus (OP_BANK) */
static u32 across(u32 a, u32 n)
{
    return n && (a & ~OP_BANK_MASK) != ((a + n - 1u) & ~OP_BANK_MASK);
}
#endif

/* The guards: write (put 1: 0 written, else not) or count the words not as written (0x10000 - not read). Each guard
 * through a window of its own: a lease may lie across the bus's 128 MiB bank boundary (a window shows one bank - the
 * lease of 880 blocks at the heap's top does: 0xd7adba00..0xdb733a00, camera) */
static u32 guards(u32 lease, u32 base, u32 bytes, int put)
{
    u32 back = base + (bytes - FX_LEAD - FX_GUARD), a, b;   /* the end of the areas (bytes = FX_LEAD + areas + guard) */

    a = guard_one(base - FX_GUARD, lease, put);
    b = guard_one(back, lease, put);
    if (put)
        return a | b;
    return (a | b) & 0x100 ? 0x10000 : a | b << 8;
}

/* R: the lens's tables for the job's set and colour (W's snapshot; f->tab, made again only for another set or colour).
 * FX_BIT of the lens's stages that cannot run: no set, the record or its tables refused, a stage of the lens without
 * its programs (r->lrc). The lens goes whole or not at all: its kernel without its layer leaves a dark picture (a
 * pinhole's black), its layer without its kernel adds its halo over the RAW's light */
static u32 lens_prep(volatile fxr_t *f, volatile fxr_rec_t *r, u32 set, u32 mono)
{
    u32 key = set | mono << 8 | 1u << 16;
    const u8 *b;
    int rc;

    if (!f->lens)
        return 0;
    if (set == DRV_LENS_ABSENT) {           /* asked for, its table not on the card: refused */
        r->lrc = LR_ABSENT << 8;
        return f->lens;
    }
    if (!set || set > DRV_LENS_SETS || !f->lrec[set - 1]) {
        r->lrc = LR_SET << 8;
        return f->lens;
    }
    if ((f->ready & f->lens) != f->lens) {  /* FXW, FXH or FXL not loaded (fxphase.c says it at the start) */
        r->lrc = LR_PROG << 8;
        return f->lens;
    }
    r->lens = set | mono << 8;
    if (f->tab_key == key)
        return 0;
    f->tab_key = 0;
    b = (const u8 *)f->lrec[set - 1];
    rc = fxlens_parse(b, fxlens_rd16(b), (fxlens_rec *)&f->rec);
    FXR_TR(f, "fx: R lens set %u: record %08x (%u bytes): %d", set, (u32)b, fxlens_rd16(b), rc);
    if (rc) {
        r->lrc = LR_REC << 8 | (u32)(rc & 0xff);
        return f->lens;
    }
    rc = fxlens_tables((const fxlens_rec *)&f->rec, mono, (fxlens_tab *)&f->tab);
    FXR_TR(f, "fx: R lens set %u: tables %d (black and white %u)", set, rc, mono);
    if (rc) {
        r->lrc = LR_TABLES << 8 | (u32)(rc & 0xff);
        return f->lens;
    }
    f->tab_key = key;
    return 0;
}

/* The lens's stages' estimates by the record's plan (its tables made): `lensl` by its requests (fxlens_lensl_us),
 * `lensk` by FXB's when the record keeps no light in its kernel */
static void lens_est(volatile fxr_t *f, fx_have *hv)
{
    const fxlens_tab *t = (const fxlens_tab *)&f->tab;
    u32 up, lv;

    if (!f->tab_key)
        return;
    up = fxlens_lensl_us(t, &lv);
    hv->est[FX_LENSL] = ((up + 999u) / 1000u + M0_EDGE_MS) | ((lv + 999u) / 1000u + M0_EDGE_MS) << 16;
    if (f->pg[FXR_P_FXB].prog && fxlens_nocore(t))
        hv->est[FX_LENSK] = FXLENS_FXB_MS;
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
    u32 k, t, rc, lo, hi, w[4], addr, why, t0 = drv_ticks();

    if (!h)
        return 0;
    FXR_CRUMB(K_R, 0, 0, h);
    k = *(const u16 *)(h + H_STEP);
    FXR_TR(f, "fx: R h %08x: step %u, the wait for the step before", (u32)h, k);
    t = drv_ticks();
    rc = drv_fw_job_wait(h);                /* the pass of the step before, if it made one */
    t = drv_ticks_since(t);
    FXR_TR(f, "fx: R h %08x: waited %u us, %u", (u32)h, t, rc);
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
        kept_back(f, r, h);
        if (kept(f) == OWN) {
            r->why = W_KEPT;                /* both owner rows kept: no lease while the engine keeps them */
            goto out;
        }
        black_take(f, r, h);
#ifdef OMK_DEBUG
        if (f->hold) {                      /* the lease alone (no stage): its size, held through the developments */
            p->bytes = f->hold;
            p->blocks = (f->hold + FX_HEAP_BLOCK - 1) / FX_HEAP_BLOCK;
        } else
#endif
        {
            q.stages = f->stages;
            mem_set(q.value, 0, sizeof(q.value));
            r->look = snap_of(f, h);
            x.look = r->look & 0xffff;
            x.mono = r->look >> 17 & 1u;
            FXR_TR(f, "fx: R job %u: look %08x, black %u", r->job, r->look, r->black);
            if (q.stages & (FX_BIT(FX_BLOOM) | FX_BIT(FX_HALATION))) {     /* the effects: by the job's strengths */
                q.value[FX_BLOOM] = (u16)(x.look & 0xff);
                q.value[FX_HALATION] = (u16)(x.look >> 8);
                if (!q.value[FX_BLOOM])
                    q.stages &= ~FX_BIT(FX_BLOOM);
                if (!q.value[FX_HALATION])
                    q.stages &= ~FX_BIT(FX_HALATION);
            }
            k = lens_prep(f, r, r->look >> 20 & 0xff, x.mono);
            FXR_TR(f, "fx: R job %u: the lens's stages refused %x (refusal %08x, lens %08x)", r->job, k, r->lrc, r->lens);
            q.stages = (q.stages & ~f->lens) | (f->lens & ~k);
            if ((f->stages & FX_EFFECTS) && !(q.stages & FX_EFFECTS)) {
                /* nothing to do: no lease, the still as without the phase - unless W's snapshot of the job was
                 * pushed out of the ring before this R (more than SNAPS jobs made meanwhile): then the strengths and
                 * the lens are not known, a warning */
                r->why = r->look >> 16 & 1u ? W_OFF : W_SNAP;
                goto out;
            }
            mem_set(&hv, 0, sizeof(hv));
            if (q.stages & f->lens & ~k)
                lens_est(f, &hv);
            hv.ready = f->ready;
            hv.heap_free = drv_fx_heap_free();
            hv.block = FX_HEAP_BLOCK;
            hv.reserve = fx_reserve(r->route == FX_ROUTE_PLAIN);
            hv.debug = FXR_DEBUG;
            hv.hsrc = FXH2_HSRC;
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
            r->est = p->fast_ms | p->live_ms << 16;
            FXR_TR(f, "fx: R job %u: planned %x, %u bytes (scratch %u at %u, M0 %u, M %u, copy %u at %u)", r->job, r->planned,
               p->bytes, p->scratch_bytes, p->scratch, p->m0, p->m, p->copy_bytes, p->copy);
        }
        r->blocks = p->blocks;
        r->bytes = p->bytes;
        FXR_CRUMB(K_R, 2, r->job, h);
        why = drv_fx_lease_take(p->bytes, r->route == FX_ROUTE_PLAIN, K_R, r->job, h, &addr, w);
#ifdef OMK_DEBUG
        r->free0 = w[0];
        r->free1 = w[1];
        r->take_us = w[2];
        r->alloc = w[3];
#endif
        FXR_TR(f, "fx: R job %u: lease %08x, %u", r->job, addr, why);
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
#ifdef OMK_DEBUG
            r->free2 = w[0];
#endif
            r->why = W_OWN;
            goto out;
        }
        o->lease = addr;
        o->base = r->base;
        o->input = r->input = r->base + p->copy;
#ifdef OMK_DEBUG
        /* which areas the engine uses lie across the bus's 128 MiB bank boundary (the engine's stream is not known to
         * care - the firmware's own picture buffer lies across 0xd0000000 - the CPU's window does; logged for the probes) */
        for (k = 0, why = 0; k < p->n; k++)
            why |= FX_BIT(p->st[k]);       /* (the plan's stages) */
        r->cross = (p->scratch_bytes && across(r->base + p->scratch, why & FX_LAYERS ? fxbh_scratch_bytes() :
                    p->scratch_bytes) ? 1u : 0u) |
                   (why & FX_BIT(FX_CELLS) ? across(r->base + p->m0, 4u * p->plane_bytes) << 1 : 0u) |
                   (why & FX_LAYERS ? across(r->base + p->m, 4u * p->plane_bytes) << 2 : 0u) |
                   (p->copy_bytes ? across(r->base + p->copy, p->copy_bytes) << 3 : 0u) |
                   (p->hsrc_bytes ? across(r->base + p->hsrc, p->hsrc_bytes) << 6 : 0u);
#endif
        o->orig = r->orig;
        o->swapped = 0;
        o->blocks = p->blocks;
        o->bytes = p->bytes;
        o->job = r->job;
        o->t0 = drv_ticks();
        o->kept = 0;
#ifdef OMK_DEBUG
        o->planned = o->done = o->dwhat = o->look = o->wb = o->lens = o->lcrc = o->lbytes = o->edge = 0;
#endif
        if (guards(addr, r->base, p->bytes, 1)) {
            r->why = W_BANK;
            fxr_give(r, o, h, K_R);
            goto out;
        }
#ifdef OMK_DEBUG
        if (!f->hold)
#endif
        {
            x.f = f;
            x.r = r;
            x.h = h;
            x.src = r->orig;
            x.base = r->base;
            x.copy = r->base + p->copy;
            x.m = 0;
            x.geo = x.nolayer = 0;
            f->h2ok = 0;
            for (k = 0; k < 4; k++)
                x.shot.black_q[k] = x.ls.black_q[k] = r->bq[k];
            x.shot.white = x.ls.white = f->white;
            x.shot.wb_r = x.ls.wb_r = *(const u16 *)(h + H_RAW + D_WB_R);
            x.shot.wb_b = x.ls.wb_b = *(const u16 *)(h + H_RAW + D_WB_B);
            r->wb = x.shot.wb_r | x.shot.wb_b << 16;
            ops.ctx = &x;
            ops.stage = op_stage;
            ops.swap = op_swap;
            FXR_TR(f, "fx: R job %u: base %08x, across a bank %x, heap free %u, the stages", r->job, r->base, r->cross, r->free1);
            fx_run((const fx_plan *)p, &ops, &out);
            FXR_TR(f, "fx: R job %u: done %x, failed %x, skipped %x, swapped %u", r->job, out.done, out.failed, out.skipped,
               out.swapped);
            r->done = out.done;
            r->failed = out.failed;
            r->skipped = out.skipped;
            r->swapped = out.swapped;
#ifdef OMK_DEBUG
            o->planned = r->planned;
            o->done = out.done;
            /* what a dump may take: the copy if its writer made it, M0 if the cells were summed, M if a layer added */
            o->dwhat = (p->writer < FX_STAGES && (out.done & FX_BIT(p->writer)) ? 1u : 0u) |
                       (out.done & FX_BIT(FX_CELLS) ? 2u : 0u) | (out.done & FX_LAYERS ? 4u : 0u);
            o->dcopy = p->copy;
            o->dm0 = p->m0;
            o->dm = p->m;
            o->dplane = p->plane_bytes;
            o->look = x.look | x.mono << 17;
            o->wb = r->wb;
            o->black = r->black;
            o->ob[0] = r->ob[0];
            o->ob[1] = r->ob[1];
            o->bsrc = r->bsrc;
            o->lens = r->planned & (FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL)) ? r->lens : 0;
            o->lcrc = o->lens ? f->lcrc[(o->lens & 0xff) - 1] : 0;
            o->lbytes = o->lens ? fxlens_rd16((const u8 *)f->lrec[(o->lens & 0xff) - 1]) : 0;
            o->edge = r->lens >> 25 & 1u;
#endif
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
        lo = r->lrc && r->lrc >> 8 != LR_SET;   /* the lens asked for and refused */
        /* (only on CPU 0, as F: another CPU's cached write might not reach the JPEG's header - W_CPU goes without) */
        if (!r->cpu && r->why != W_OFF)     /* an effect asked: what it got, into the JPEG's EXIF */
            exif_flag(h, fxr_exif_code(r->why, r->failed, r->left, lo));
        else if (!r->cpu && lo)             /* the lens alone asked for, refused: nothing ran */
            exif_flag(h, FXR_EXIF_LENS);
        r->total_us = drv_ticks_since(t0);
        FXR_TR(f, "fx: R job %u: why %u, detail %08x, %u us", r->job, r->why, r->detail, r->total_us);
        done(r, h);
    }
    k = *(const u16 *)(h + H_STEP);
    if (k < STEPS)
        *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;   /* as the stock step: no pass of its own to wait for */
    return 0;
}

/* ---- F and H3 ---- */

#ifdef OMK_DEBUG
/* F's dump (the job's task, CPU 0): the bands of the lease (fxraw.h) copied through the window into the arena block -
 * a few hundred KB, tens of ms - and handed over to the core task, which writes them to the card later, when the camera
 * does not use it. The lease is not held for the card. r->dump: 1 handed over, 2 skipped (the block still not written),
 * 3 failed (the window, or more than the block) */
static void dump(volatile fxr_t *f, volatile fxr_rec_t *r, volatile fxr_own_t *o, const u8 *h)
{
    u32 t, hd[FXR_H_WORDS], i, k, k2, n, off, src, w, got = 0, bytes;
    volatile u32 *to = (volatile u32 *)f->d_buf;
    fx_geom g;

    if (!f->dump_left || !f->d_buf || !o->dwhat)
        return;
    if (f->d_state) {
        r->dump = 2;
        return;
    }
    t = drv_ticks();
    g.pitch = FXR_PITCH_PX / FXR_PACK * 16u;    /* the one shape R takes (fxraw.h) */
    g.width = FXR_PITCH_PX;
    g.rows = FXR_H;
    g.w = FXR_AW;
    g.h = FXR_AH;
    g.x = (FXR_W - FXR_AW) / 2u;
    g.y = (FXR_H - FXR_AH) / 2u;
    fxr_dump_head(hd, &g, h + H_RAW, o->job, o->planned, o->done, o->swapped, o->lease, o->base);
    hd[FXR_H_DESC] = o->orig;               /* the RAW's address, not the copy's */
    hd[FXR_H_LOOK] = o->look;
    hd[FXR_H_SHOT] = o->black;
    hd[FXR_H_OB] = o->ob[0];
    hd[FXR_H_OB + 1] = o->ob[1];
    hd[FXR_H_BSRC] = o->bsrc;
    hd[FXR_H_LENS] = o->lens;
    hd[FXR_H_LCRC] = o->lcrc;
    hd[FXR_H_LBYTES] = o->lbytes;
    hd[FXR_H_SHOT + 1] = f->white;
    hd[FXR_H_SHOT + 2] = o->wb & 0xffff;
    hd[FXR_H_SHOT + 3] = o->wb >> 16;
    for (i = 0; i < sizeof(fxbh_set) / 2; i++)     /* 23 half-words, low first (hd is zeroed past them: the second
                                                       set, the first Halation's, stays 0) */
        hd[FXR_H_SETS + i / 2] |= (u32)((const volatile u16 *)&f->bloom)[i] << (16 * (i & 1));
    if (fxr_dump_segs(hd, &g, f->d_rows, o->dwhat & 1, o->dwhat >> 1 & 1, o->dwhat >> 2 & 1) + FXR_DUMP_HEAD > f->d_cap) {
        r->dump = 3;
        return;
    }
    FXR_CRUMB(K_F, 8, r->job, h);
    for (i = 0; i < FXR_H_WORDS; i++)
        to[i] = hd[i];
    to += FXR_H_WORDS;
    for (i = 0; i < FXR_H2_WORDS; i++)     /* the header's second part (fxraw.h): Halation II */
        to[i] = 0;
    to[FXR_H_H2] = 1;                       /* Halation is II (the PC's model reads it so) */
    to[FXR_H_EDGE] = o->edge;
    for (i = 0; i < sizeof(fxh2_set) / 2; i++)
        to[FXR_H_H2SET + i / 2] |= (u32)((const volatile u16 *)&f->h2set)[i] << (16 * (i & 1));
    to += FXR_H2_WORDS;
    for (k = 0; k < hd[FXR_H_NSEG]; k++) {
        src = o->base + fxr_seg_src(hd, k, o->dcopy, o->dm0, o->dm, o->dplane, &bytes);
        for (off = 0; off < bytes; off += n) {
            n = bytes - off < DUMP_PIECE ? bytes - off : DUMP_PIECE;
            k2 = OP_BANK - ((src + off) & OP_BANK_MASK);   /* not across a bank: a window shows one */
            if (n > k2)
                n = k2;
            w = win_wait(src + off, n);
            if (!w) {
                r->dump = 3;
                return;
            }
            for (i = 0; i < n / 4; i++)
                *to++ = ((const volatile u32 *)w)[i];
            drv_fw_win_unmap(w);
            got += n;
        }
    }
    for (i = 0; i < FXR_H_WORDS; i++)
        f->d_head[i] = hd[i];
    f->dump_left--;
    f->d_state = 1;                         /* the core task's from here */
    r->dump = 1;
    r->dump_bytes = got;
    r->dump_us = drv_ticks_since(t);
}
#endif

/* F (thunks.s: drv_tramp_fxr_frame; the job's task, after the last development) */
u32 drv_fxr_frame(u8 *h)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    volatile fxr_own_t *o;
    u32 k, t, rc, why, t0 = drv_ticks();

    if (!h)
        return 0;
    FXR_CRUMB(K_F, 0, 0, h);
    FXR_TR(f, "fx: F h %08x: the wait for the development", (u32)h);
    t = drv_ticks();
    rc = drv_fw_job_wait(h);                /* the development's pass (0x901, or 0x10be): no pass reads the copy after */
    t = drv_ticks_since(t);
    FXR_TR(f, "fx: F h %08x: waited %u us, %u", (u32)h, t, rc);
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
            r->input = o->input;
            r->orig = o->orig;
            r->swapped = o->swapped;
            r->blocks = o->blocks;
            if (rc) {
                r->why = W_PASS;            /* the pass may not be over: H3 gives it back */
            } else {
#ifdef OMK_DEBUG
                dump(f, r, o, h);
#endif
                r->guards = guards(o->lease, o->base, o->bytes, 0);
                FXR_TR(f, "fx: F job %u: dump %u, guards %x", r->job, r->dump, r->guards);
                if (o->swapped && *(const u32 *)(h + H_RAW) != o->input)
                    r->why = W_INPUT;
                why = fxr_give(r, o, h, K_F);
                if (why)
                    r->why = why;
                else if (r->guards && !r->why)
                    r->why = W_GUARD;
            }
        }
        if (r->why && r->why != W_NOTHING && !r->cpu)
            exif_flag(h, r->why);           /* after R's "ok": the development or the lease's return went wrong */
        r->total_us = drv_ticks_since(t0);
        FXR_TR(f, "fx: F job %u: why %u, %u us", r->job, r->why, r->total_us);
        done(r, h);
    }
    k = *(const u16 *)(h + H_STEP);
    if (k < STEPS)
        *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;
    return 0;
}

/* H3 (graindrv.c, the job's cleanup gate, any CPU): a lease the job still holds given back. A row it cannot free (a
 * request pending) is kept: R gives it back once the request is answered (kept_back) */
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
    if (why == W_PENDING)
        o->kept = 1;                        /* the last place to give it back: the row is the engine's for good */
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
/* n bytes (even) of settings into the shared block, a half-word at a time (a struct's copy would call memcpy, which
 * the image does not have) */
static void words(volatile void *to, const void *from, u32 n)
{
    u32 i;

    for (i = 0; i < n / 2; i++)
        ((volatile u16 *)to)[i] = ((const u16 *)from)[i];
}

/* Every program the settings say is ready is loaded, with its blocks, rows a request and result */
static int prog_ok(const drv_fxr_cfg *c)
{
    u32 i;

    for (i = 0; i < FXR_PROGS; i++)
        if (c->pg[i].prog && (!c->pg[i].par || !c->pg[i].lines || c->pg[i].res_words < 2 || c->pg[i].res_words > 8 ||
                              c->pg[i].par_bytes > (i >= FXR_P_FXW ? FXLENS_FXL_BYTES : 256u)))
            return 0;
    /* the lens's stages: their programs (the kernel: the copy's for the edges; the layer: Bloom's for its levels) */
    if ((c->ready & FX_BIT(FX_LENSK)) && (!c->pg[FXR_P_FXH].prog || !c->pg[FXR_P_FXL].prog || !c->pg[FXR_P_COPY].prog ||
                                          c->pg[FXR_P_FXH].par_bytes != FXLENS_FXH_BYTES ||
                                          c->pg[FXR_P_FXL].par_bytes != FXLENS_FXL_BYTES))
        return 0;
    if ((c->ready & FX_BIT(FX_LENSL)) && (!c->pg[FXR_P_FXW].prog || !c->pg[FXR_P_L0].prog || !c->pg[FXR_P_L1].prog ||
                                          !c->pg[FXR_P_L2].prog || c->pg[FXR_P_FXW].par_bytes != FXLENS_FXW_BYTES))
        return 0;
    /* Halation II: FXP next to Bloom's programs */
    if ((c->ready & FX_BIT(FX_HALATION)) && (!c->pg[FXR_P_FXP].prog ||
                                              c->pg[FXR_P_FXP].par_bytes != 4u * FXH2_FXP_WORDS))
        return 0;
    /* the mix: the copy's program always (alone, or for the rows outside the area next to FXM) */
    return !(c->ready & FX_BIT(FX_MIX_STAGE)) || c->pg[FXR_P_COPY].prog;
}

int drv_fxr_setup(const drv_fxr_cfg *c, void *mem, u32 bytes)
{
    volatile fxr_t *f = (volatile fxr_t *)mem;
    u32 i;
#ifdef OMK_DEBUG
    volatile u32 *cr = drv_probe_crumb();

    if (cr[0] == CRUMB_MAGIC)
        log_printf(OMK_LOG_INFO, "fx: crumbs before: kind %u job %u phase %u at %u us h %08x", cr[1] >> 28,
                   cr[1] & 0xffffff, cr[1] >> 24 & 15, cr[2], cr[3]);
    if ((c->hold && (c->hold < FX_LEAD + 2 * FX_GUARD || c->hold > 256u << 20)) ||
        (c->dump && (!c->dump_buf || c->dump_rows < 2 || c->dump_rows > DUMP_ROWS_MAX || c->dump_cap > DUMP_MAX_BYTES ||
                     c->dump_cap < FXR_DUMP_HEAD + 4096)))
        return -2;
    if (!mem || bytes < sizeof(fxr_t) || (!c->hold && (!c->stages || !prog_ok(c))))
        return -2;
#else
    if (!mem || bytes < sizeof(fxr_t) || !c->stages || !prog_ok(c))
        return -2;
#endif
    for (i = 0; i < sizeof(fxr_t) / 4; i++)
        ((volatile u32 *)f)[i] = 0;
    f->stages = c->stages;
    f->swap = c->swap;
    f->plain = c->plain;
#ifdef OMK_DEBUG
    f->hold = c->hold;
    f->trace = c->trace;
    f->fail = c->fail;
    f->dump_left = c->dump;
    f->d_buf = c->dump_buf;
    f->d_cap = c->dump_cap;
    f->d_rows = c->dump_rows;
    for (i = 0; i < DRV_LENS_SETS; i++)
        f->lcrc[i] = c->lens_crc[i];
#endif
    f->ready = c->ready;
    f->wait_ms = c->wait_ms;
    f->white = c->white ? c->white : FXR_MAX;
    f->black = c->black;
    words(&f->bloom, &c->bloom, sizeof(c->bloom));
    words(&f->h2set, &c->h2set, sizeof(c->h2set));
    words(&f->pg, c->pg, sizeof(c->pg));
    f->lens = c->lens & (FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL));
    for (i = 0; i < DRV_LENS_SETS; i++)
        f->lrec[i] = c->lens_rec[i];
#ifdef OMK_DEBUG
    cr[1] = cr[2] = cr[3] = 0;
    cr[0] = CRUMB_MAGIC;
#endif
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

#ifdef OMK_DEBUG
/* "name us" of each stage done, in the plan's order ('-' none) */
static void stage_times(char *s, u32 n, volatile fxr_rec_t *r)
{
    u32 i, j, k = 0, v;
    char d[10];
    const char *t;

    for (i = 0; i < FX_STAGES && k + 24 < n; i++) {
        if (!(r->done >> i & 1))
            continue;
        if (k) {
            s[k++] = ',';
            s[k++] = ' ';
        }
        for (t = stage_text[i]; *t && k + 13 < n; t++)
            s[k++] = *t;
        s[k++] = ' ';
        for (v = r->st_us[i], j = 0; !j || v; v /= 10)
            d[j++] = (char)('0' + v % 10);
        while (j && k + 1 < n)
            s[k++] = d[--j];
    }
    if (!k) {
        s[0] = '-';
        k = 1;
    }
    s[k] = 0;
}

static void report(volatile fxr_t *f, volatile fxr_rec_t *r)
{
    char a[48], b[120], c[48];
    u32 j = r->job, lv = r->why && r->why != W_OFF ? OMK_LOG_WARN : OMK_LOG_INFO, s;
    const char *why = r->why < W_COUNT ? why_text[r->why] : "?";

    (void)f;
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
        if (r->ob[0])                       /* the frame's black: the probe against the ORF's BlackLevel2 */
            log_printf(r->bsrc >> 8 != FXR_BLACK_OK ? OMK_LOG_WARN : OMK_LOG_INFO,
                       "fx: raw R job %u black %u %u %u %u (R Gr Gb B) from %s, used %u; x4 %u %u %u %u, copy %u %u %u %u%s",
                       j, (r->ob[0] & 0xffff) >> 2, r->ob[0] >> 18, (r->ob[1] & 0xffff) >> 2, r->ob[1] >> 18,
                       (r->bsrc & 0xff) == FXR_BS_FRAME ? "the frame" : (r->bsrc & 0xff) == FXR_BS_FALLBACK ?
                       "the setting (not plausible)" : "the setting", r->black, r->ob[0] & 0xffff,
                       r->ob[0] >> 16, r->ob[1] & 0xffff, r->ob[1] >> 16, r->obc[0] & 0xffff, r->obc[0] >> 16,
                       r->obc[1] & 0xffff, r->obc[1] >> 16, r->bsrc >> 8 == FXR_BLACK_RANGE ? ": out of range" :
                       r->bsrc >> 8 == FXR_BLACK_APART ? ": channels too far apart" : "");
        if (r->why == W_LEASE)
            log_printf(OMK_LOG_WARN, "fx: raw R job %u allocator: mode %u, the last allocation's %u, flags %x; free %u", j,
                       r->alloc & 0xff, r->alloc >> 8 & 0xff, r->alloc >> 16 & 0xff, r->free0);
        for (s = 0; s < FX_STAGES; s++)
            if (r->left >> s & 1)
                log_printf(OMK_LOG_WARN, "fx: raw R job %u: %s left out (why %u)", j, stage_text[s], r->why_s[s]);
        if (r->lease) {
            /* two lines: the log cuts a line at 192 bytes ('~' at the end) */
            log_printf(OMK_LOG_INFO, "fx: raw R job %u lease %u bytes (%u blocks) at %08x, base %08x, free %u -> %u, "
                       "take %u us; %s %08x -> %08x; %u us", j, r->bytes, r->blocks, r->lease, r->base, r->free0, r->free1,
                       r->take_us, r->swapped ? "swapped" : "not swapped", r->orig, r->swapped ? r->input : r->orig,
                       r->total_us);
            stage_list(c, sizeof(c), r->failed | r->skipped);
            stage_times(b, sizeof(b), r);
            log_printf(OMK_LOG_INFO, "fx: raw R job %u stages (us): %s in %u requests, plan %u/%u ms; failed %s", j, b,
                       r->reqs, r->est & 0xffff, r->est >> 16, c);
            if (r->reqs)
                log_printf(OMK_LOG_INFO, "fx: raw R job %u requests (us, sums): to the setter %u, the engine %u, to the "
                           "wake %u", j, r->q_us[0], r->q_us[1], r->q_us[2]);
            if (r->look >> 17 & 1u && r->planned & FX_BIT(FX_HALATION))
                log_printf(OMK_LOG_INFO, "fx: raw R job %u black-and-white tables: Halation's colour neutral", j);
        }
        if (r->done & FX_BIT(FX_CELLS))
            log_printf(OMK_LOG_INFO, "fx: raw R job %u cells: the last request's lane sums %08x %08x %08x %08x", j,
                       r->dsp_res[0], r->dsp_res[1], r->dsp_res[2], r->dsp_res[3]);
        if (r->dsp_rc || r->dsp_out)
            log_printf(OMK_LOG_WARN, "fx: raw R job %u engine: rc %d, outcome %x, result %08x %08x %08x %08x at row %u", j,
                       (int)r->dsp_rc, r->dsp_out, r->dsp_res[0], r->dsp_res[1], r->dsp_res[2], r->dsp_res[3],
                       r->detail);
        if (r->cross)
            log_printf(OMK_LOG_INFO, "fx: raw R job %u areas across the bus's 128 MiB bank boundary:%s%s%s%s%s%s%s", j,
                       r->cross & 1 ? " scratch" : "", r->cross & 2 ? " M0" : "", r->cross & 4 ? " M" : "",
                       r->cross & 8 ? " copy" : "", r->cross & 16 ? " lensk" : "", r->cross & 32 ? " lensl" : "",
                       r->cross & 64 ? " hsrc" : "");
        if (r->lens & ~(1u << 25) || (r->lrc && r->lrc >> 8 != LR_SET))
            log_printf(r->lrc ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: raw R job %u lens: set %u%s, kernel %u bands%s%s%s%s%s%s%s",
                       j, r->lens & 0xff, r->lens >> 8 & 1 ? " (black and white)" : "", r->lens >> 16 & 0xff,
                       r->lens >> 24 & 1 ? " in M" : "", r->lens >> 26 & 1 ? " (FXB: no kernel)" : "",
                       r->lens >> 25 & 1 ? ", M0's edge filled" : "",
                       r->lrc ? "; " : "", r->lrc ? lr_text[r->lrc >> 8 < LR_COUNT ? r->lrc >> 8 : 0] : "",
                       r->lrc & 0xff ? ": " : "", r->lrc & 0xff ? fxlens_why((int)(r->lrc & 0xff) - 256) : "");
        if (r->h2_us || r->h2_rc)
            log_printf(r->h2_rc ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: raw R job %u halation II source: %u us%s%s", j,
                       r->h2_us, r->h2_rc ? ", failed: " : "", !r->h2_rc ? "" : r->h2_rc == H2_REQ ? "a request" :
                       fxh2_why((int)(s16)r->h2_rc));
        if (r->detail >> 24 == 0xbb)
            log_printf(OMK_LOG_WARN, "fx: raw R job %u a layer's parameters refused: %s (strengths %u/%u, white balance "
                       "%u/%u)", j, fxh2_why((int)(s16)(r->detail & 0xffff)),
                       r->look & 0xff, r->look >> 8 & 0xff, r->wb & 0xffff, r->wb >> 16);
        else if (r->detail >> 24 == 0xbc)
            log_printf(OMK_LOG_WARN, "fx: raw R job %u a layer's request %u: its parameters not the program's (slot %u)", j,
                       r->detail & 0xff, r->detail >> 8 & 0xff);
        if (r->free2)
            log_printf(OMK_LOG_INFO, "fx: raw R job %u lease back at R: free %u, return %u us", j, r->free2, r->give_us);
        return;
    }
    log_printf(lv, "fx: raw %s job %u h %08x cpu %u, wait %u us rc %x: lease %08x (%u blocks) %s, RAW %08x; guards %s; "
               "free %u after, return %u us, held %u ms; %u us%s%s", r->kind == K_F ? "F" : "H3", j, r->h, r->cpu,
               r->wait_us, r->wait_rc, r->lease, r->blocks, r->swapped ? "swapped" : "not swapped", r->orig,
               r->guards == 0x10000 ? "not read" : r->guards ? "OVERWRITTEN" : "whole", r->free2, r->give_us,
               r->held_us / 1000, r->total_us, r->why ? ": " : "", why);
    if (r->dump == 1)
        log_printf(OMK_LOG_INFO, "fx: raw F job %u dump: %u bytes of bands copied in %u us, to the card when it is free", j,
                   r->dump_bytes, r->dump_us);
    else if (r->dump)
        log_printf(OMK_LOG_WARN, "fx: raw F job %u dump: %s", j, r->dump == 2 ? "skipped (the last one not written yet)" :
                   "failed (the window, or more than the block)");
}

#else
/* FX_WHY_* (omk_fx.h): why the plan left a stage out */
static const char *const plan_why[] = {"", "its program not loaded", "no source (the cells)", "nothing to write the copy",
    "the image heap would keep too little", "a debug build's", "the frame's shape"};

/* A release build's report: one line a still the effects ran on (its strengths, its lens, R's time), and its warnings in
 * words; a still without an effect asked says nothing */
static void report(volatile fxr_t *f, volatile fxr_rec_t *r)
{
    char name[48];
    const char *why = r->why < W_COUNT ? why_text[r->why] : "?";
    u32 s, set;

    (void)f;
    if (r->kind == K_W || r->kind == K_F || r->kind == K_H3) {
        if (r->why && r->why != W_NOTHING && !(r->kind == K_H3 && r->why == W_PENDING))
            log_printf(OMK_LOG_WARN, "fx: %s: %s", r->kind == K_W ? "a still without effects" : r->kind == K_F ?
                       "after the development" : "at the job's end", why);
        else if (r->kind == K_F && r->guards == 0x10000)
            log_printf(OMK_LOG_WARN, "fx: after the development: the lease's guards not read (the window busy)");
        return;
    }
    if ((r->why == W_OFF && !r->lrc) || r->why == W_KEPT)
        return;                             /* no effect asked; the phase off (said once, drv_fxr_service) */
    for (s = 0; s < FX_STAGES; s++)
        if (r->left >> s & 1)
            log_printf(OMK_LOG_WARN, "fx: %s left out: %s", stage_text[s],
                       r->why_s[s] < sizeof(plan_why) / sizeof(plan_why[0]) ? plan_why[r->why_s[s]] : "?");
    if (r->lrc && r->lrc >> 8 != LR_SET)
        log_printf(OMK_LOG_WARN, "fx: lens: %s%s%s", lr_text[r->lrc >> 8 < LR_COUNT ? r->lrc >> 8 : 0],
                   r->lrc & 0xff ? ": " : "", r->lrc & 0xff ? fxlens_why((int)(r->lrc & 0xff) - 256) : "");
    if (r->why == W_OFF)
        return;                             /* the lens alone asked for, refused: said */
    if (r->h2_rc)
        log_printf(OMK_LOG_WARN, "fx: Halation II's source not made: %s", r->h2_rc == H2_REQ ? "a request of the engine "
                   "failed" : fxh2_why((int)(s16)r->h2_rc));
    if (r->failed) {
        stage_list(name, sizeof(name), r->failed);
        log_printf(OMK_LOG_WARN, "fx: a stage failed (%s): %s", name, r->dsp_rc == (u32)-7 ?
                   "the engine's service held too long (a sleep or the power-off)" : r->dsp_rc ?
                   "the engine's service refused the request" : r->dsp_out ? (r->dsp_out & 0xff) == DRV_DSP_OK ?
                   "the engine's answer not the program's" : "the engine did not run the program" :
                   r->detail >> 24 == 0xcc ? "the job cancelled" : r->detail >> 24 == 0xbb ? "a layer's parameters "
                   "refused" : r->detail >> 24 == 0xbc ? "a request's parameters not the program's" : "a check of its result");
    }
    if ((r->done & FX_BIT(FX_CELLS)) && (r->done & FX_LAYERS) && !(r->lens >> 25 & 1u))
        log_printf(OMK_LOG_WARN, "fx: the cells' right edge not filled (no window): the layers weaker at the frame's "
                   "right edge");          /* (st_edge; the flag stays: the still has its effects) */
    if (r->why) {
        log_printf(OMK_LOG_WARN, "fx: a still without effects: %s%s%s", why, r->why == W_LEASE ? ": " : "",
                   r->why == W_LEASE ? drv_fx_lease_why(r->detail) : "");
        return;
    }
    set = r->planned & (FX_BIT(FX_LENSK) | FX_BIT(FX_LENSL)) ? r->lens & 0xff : 0;
    lens_set_name(set, name, sizeof(name));
    log_printf(OMK_LOG_INFO, "fx: still: Bloom %u, Halation %u, lens %s%s; %u ms", r->done & FX_BIT(FX_BLOOM) ?
               r->look & 0xff : 0, r->done & FX_BIT(FX_HALATION) ? r->look >> 8 & 0xff : 0, set ? name : "none",
               r->look >> 17 & 1u ? " (black and white)" : "", (r->total_us + 500) / 1000);
}
#endif

#ifdef OMK_DEBUG
/* The dump (core task, while the camera does not use the card): the block F filled, to OMKIT\FX\FX<job>.BIN, then the
 * block is free again */
static void dump_write(volatile fxr_t *f)
{
    char path[OMK_PATH_MAX], name[16] = "FX000000.BIN";
    u32 t0 = drv_ticks(), n = FXR_DUMP_HEAD + f->d_head[FXR_H_BYTES], i, crc, job = f->d_head[FXR_H_JOB], err = 0, ms;
    const u8 *buf = (const u8 *)f->d_buf;
    void *fp;

    f->d_state = 4;
    for (i = 7; i >= 2; i--, job /= 10)
        name[i] = (char)('0' + job % 10);
    crc = crc32_update(0, buf, n);
    if (omk_dir("FX") || omk_path(path, "FX", name)) {
        err = 1;
    } else if ((void)drv_remove(path), !(fp = drv_fopen(path, "wb"))) {   /* "wb" does not truncate here */
        err = 2;
    } else {
        if (drv_fwrite(buf, 1, n, fp) != n)
            err = 3;
        if (drv_fclose(fp) && !err)
            err = 4;
    }
    ms = drv_ticks_since(t0) / 1000;
    log_printf(err ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: raw dump %s: %u bytes (%u segments) in %u ms, crc %08x%s", name, n,
               f->d_head[FXR_H_NSEG], ms, crc, err ? " - failed" : "");
    f->d_state = 0;
}
#endif

/* Core task: the dump F asks for, then the records to the log */
void drv_fxr_service(u32 now, int busy)
{
    volatile fxr_t *f = fxr();
    volatile fxr_rec_t *r;
    u32 seq;

    (void)now;
    (void)busy;
    if (!f || !f->on)
        return;
#ifdef OMK_DEBUG
    if (f->d_state == 1 && !busy)
        dump_write(f);
#endif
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
        report(f, r);
        if (r->kind == K_H3 && r->why == W_PENDING)
            log_printf(OMK_LOG_WARN, "fx: at the job's end a request of the engine still pending: its lease kept until "
                       "the engine answers (%u of %u)", kept(f), OWN);
        f->logged = seq + 1;
    }
    if (f->back != f->back_told) {
        log_printf(OMK_LOG_INFO, "fx: %u kept leases given back: the engine answered", f->back - f->back_told);
        f->back_told = f->back;
        f->off_told = 0;
    }
    if (!f->off_told && kept(f) == OWN) {
        f->off_told = 1;
        log_printf(OMK_LOG_WARN, "fx: effects in RAW off while the engine keeps %u leases of the image heap (its "
                   "requests unanswered)", OWN);
    }
}
