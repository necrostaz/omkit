/* The read-only probes for the effects' pipeline (a debug build alone; core/optics.c, [debug] fx_probe): what a still
 * job's image work heap and RAW look like at the places where the pipeline's phases would run - before the mask's
 * development 0x60390190 (the RAW phase) and after the development 0x603902a0 (the picture's phase) - and the heap when
 * no still is being made. Nothing is written into the firmware's memory but the job's list (the step below) and the
 * step's own "pass not ended" word, as every step of ours does.
 *
 * What is read (firmware code; fxprobe.h has the heap's layout):
 *   - the allocator's state: u16 0xa263fbd4 its mode (1 - the ART kind, 2 - plain; 0x604131dc), 0xa263fbd6 its copy,
 *     u16 0xa263fbd8 its flags (bit 0 the PRIM reserve taken, bit 1 allocations refused; 0x60413448, 0x604133e6);
 *   - the image work heaps of modes 1 and 2 (0x6057d4a8: 0xa263fbdc, 0xa263fc30), their objects' words, and the list
 *     of nodes of the one of the mode in force (fx_walk, at most [debug] fx_nodes nodes);
 *   - the job (handle h, job creator 0x6038958c): the request C (h+8: u16 +194 the mode, u8 +293 RAW+JPEG, u8 +298 the
 *     file type: 1 the JPEG's job, 3 the ORF's), u8 P+22 (h+26; not 0 - a multi-frame job), u8 h+11340 (the first step
 *     0x6038d248 runs a pass over the RAW only when it is not 0), and the developments' input descriptor h+36..99 (the
 *     node 0x6039f787 copies it into B+20 before each development's pass; REC fills it before the steps run), and
 *     D+4464..4503 behind it (the frame's white balance and black levels as REC copies them: 0x60424435).
 *
 * Where (all on CPU 0: W in the job creator's task, the steps in the job's task, the report in the core task):
 *   W   - graindrv.c's W after the planner (drv_fx_w): the job's list as the planner left it; with [debug] fx_before on
 *         and the list beginning 0x6038d248, 0x60390190, the probe's step goes in at entry 1 (graindrv.c shifts the rest);
 *   B   - that step (drv_fx_step, thunks.s drv_tramp_fx_step): the wait for the pass of the step before (0x6038a70c, as
 *         the stock seed step after 0x6038d248 does), the record, its "pass not ended" word 0, d0 0 - the next step;
 *   A   - the optics step after its wait for the development 0x901 (drv_fx_after; the step is listed with [optics]
 *         layer off at substage A, core/optics.c);
 *   I   - the core loop (drv_fx_service): the allocator's mode and flags and both heaps' free blocks every [debug]
 *         fx_idle_ms, a line when they change and once a minute.
 * The lease probe B1 ([debug] fx_lease = N bytes, at B; the one write of the probes into the firmware's state): in the
 * JPEG's job of a plain still (C ../../1, P+22 0) a block of the heap of mode 1 taken by the heap's own entry
 * (0x604132e0, flags 3: the top end, no wait) and given back at once (0x604132fa). Only when the allocator is in mode 1
 * with its reserve and no refusal, the heap object is the one known, the heap keeps the effects' reserve after it
 * (omk_fx.h fx_heap_ok: its own buffers and the playback's take theirs with a wait, holding the heap's lock 513, which the
 * return needs too) and neither the lock 513 nor the heap's lock is held (read up to 3 times, 1 ms apart): a holder that
 * waits for memory would hold the lease's call for good. The record: the address, the free blocks before, with the lease
 * and after it, both calls' times, why not.
 * The records go into a ring in the arena (its uncached address, from the core task's setup); the core task logs them.
 * The walk reads memory the firmware may change meanwhile (no lock is taken): a link it does not trust ends it, and it
 * reads at most fx_nodes nodes. Crumbs: the memory probe's 4 words (drv_probe_crumb; [debug] mem_probe must be off) -
 * the magic, the place (kind, phase, job), the time, the handle: after a hang the next start logs where it was. */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_fx.h"
#include "fxprobe.h"

#ifdef OMK_DEBUG

#define ALLOC_MODE 0xa263fbd4u              /* u16 the mode, u16 its copy */
#define ALLOC_FLAGS 0xa263fbd8u             /* u16 the flags */
#define HEAP_ART 0xa263fbdcu                /* the heap of mode 1 */
#define HEAP_ISO 0xa263fc30u                /* the heap of mode 2 */
#define H_REQ 8                             /* P+4: the request C */
#define H_TYPE 20                           /* u16 P+16, the job type */
#define H_P22 26                            /* u8 P+22 */
#define H_RAW 36                            /* the developments' input descriptor, 64 bytes */
#define H_WB (H_RAW + 4464)                 /* D+4464..4503: the frame's white balance (u16 D+4466..4472) and black levels
                                               (D+4482.., D+4490..) as REC copies them for the developments */
#define H_STEPS 10984                       /* 16 x {fn, the pass's callback, the pass not ended} */
#define H_STEP 11312                        /* u16 the step being run */
#define H_D248 11340                        /* u8: 0x6038d248 runs its pass when not 0 */
#define C_MODE 194
#define C_RAWJPEG 293
#define C_FILETYPE 298
#define STEP_D248 0x6038d248u               /* the list's first step */
#define STEP_MASK 0x60390190u               /* the mask's development, stage 0x900 */
#define STEPS 16
#define RING 8
#define QUIET_MS 60000
#define CRUMB_MAGIC 0x42505846u             /* "FXPB" */
#define LOCK_513 0xa264050eu                /* u8, bit 0: the allocator's lock 513 (0x60413e0d, not recursive) */
#define LOCK_HEAP 0xa264050fu               /* u8, bit 7: the lock of the heap of mode 1 (0x380) */
#define HEAP_BASE 0xc9dd6200u               /* the heap of mode 1 as FX1 saw it: base, block, blocks */
#define FILE_JPEG 1                         /* C+298 */
enum { L_OK, L_JOB, L_ALLOC, L_HEAP, L_RESERVE, L_LOCK, L_REFUSED, L_ADDRESS, L_COUNT };
static const char *const lease_why[] = {"", "not the JPEG's job of a plain still", "the allocator not in mode 1 with its "
    "reserve", "not the heap known", "the heap would keep less than the effects' reserve", "the heap's lock held",
    "refused (no room)", "an address out of the heap", "the free blocks not back as before"};

enum { FX_W, FX_B, FX_A };

typedef struct {
    u32 seq;                                /* 0 while written; the record's number + 1 when done */
    u32 kind, job, h, ticks, cpu;
    u32 rc, wait_us;                        /* B, A: the wait's result and time; W: 1 - the step put in */
    u32 mode, type, p22, d248;              /* C's mode | RAW+JPEG << 16 | file type << 24; P+16; P+22; h+11340 */
    u32 n, e[4];                            /* W: the list's steps and its first entries */
    u32 desc[16];
    u32 wb[10];
    u32 alloc[2];
    u32 heap[2][FX_HEAP_WORDS];
    u32 nodes_n, nodes_end, nodes_heap;
    u32 nodes[FX_NODES * FX_NODE_REC];
    u32 lease[8];                           /* B1: bytes, address, free before / with it / after, take us, return us, why */
} fx_rec_t;

typedef struct {
    u32 on, before, max, idle_ms, lease;
    u32 jobs;                               /* records taken: the next one's number */
    u32 logged, lost;                       /* the core task's */
    u32 idle_next, idle_quiet, idle[4];
    fx_rec_t ring[RING];
} fx_t;

static u32 fx_slot[16] __attribute__((aligned(64), section(".data.cpu_shared")));

static volatile fx_t *fx(void)
{
    return (volatile fx_t *)((volatile u32 *)((u32)fx_slot + DRV_UNCACHED))[0];
}

u32 drv_fw_job_wait(u8 *h);                 /* thunks.s: 0x6038a70c */
u32 drv_fw_iw_alloc(u32 len, u32 flags, const char *name, u32 tag);   /* thunks.s: 0x604132e0 */
void drv_fw_iw_free(u32 addr);              /* thunks.s: 0x604132fa */

static u32 rd(u32 a)
{
    return *(const volatile u32 *)a;
}

static void crumb(u32 kind, u32 phase, u32 job, const u8 *h)
{
    volatile u32 *c = drv_probe_crumb();

    c[1] = kind << 28 | phase << 24 | (job & 0xffffff);
    c[2] = drv_ticks();
    c[3] = (u32)h;
}

static volatile fx_rec_t *take(volatile fx_t *f, u32 kind, const u8 *h)
{
    u32 st = drv_lock(), seq = f->jobs++, i, c = *(const u32 *)(h + H_REQ);
    volatile fx_rec_t *r;

    drv_unlock(st);
    r = &f->ring[seq % RING];
    r->seq = 0;
    for (i = 1; i < sizeof(fx_rec_t) / 4; i++)
        ((volatile u32 *)r)[i] = 0;
    r->kind = kind;
    r->job = seq + 1;
    r->h = (u32)h;
    r->ticks = drv_ticks();
    r->cpu = drv_cpu();
    r->type = *(const u16 *)(h + H_TYPE);
    r->p22 = h[H_P22];
    r->d248 = h[H_D248];
    if (fx_dram(c, C_FILETYPE + 1))
        r->mode = *(const u16 *)(c + C_MODE) | (u32)*(const u8 *)(c + C_RAWJPEG) << 16 |
                  (u32)*(const u8 *)(c + C_FILETYPE) << 24;
    for (i = 0; i < 16; i++)
        r->desc[i] = *(const u32 *)(h + H_RAW + 4 * i);
    r->alloc[0] = rd(ALLOC_MODE);
    r->alloc[1] = rd(ALLOC_FLAGS);
    crumb(kind, 1, r->job, h);
    return r;
}

static void heaps(volatile fx_t *f, volatile fx_rec_t *r)
{
    u32 i, n;

    for (i = 0; i < FX_HEAP_WORDS; i++) {
        r->heap[0][i] = rd(HEAP_ART + 4 * i);
        r->heap[1][i] = rd(HEAP_ISO + 4 * i);
    }
    r->nodes_heap = (r->alloc[0] & 0xffff) == 1 ? 0 : 1;
    r->nodes_end = fx_walk(rd, r->nodes_heap ? HEAP_ISO : HEAP_ART, f->max, (u32 *)r->nodes, &n);
    r->nodes_n = n;
    for (i = 0; i < 10; i++)
        r->wb[i] = *(const u32 *)(r->h + H_WB + 4 * i);
}

static u32 free_blocks(void)
{
    return rd(HEAP_ART + 4 * FX_HEAP_FREE) & 0xffff;
}

/* The lease of `bytes` of the heap of mode 1 (the job's task, CPU 0; B1 here, the phase `raw` in fxraw.c): the checks
 * before the call, the call (flags FX_LEASE_FLAGS: the top end, no wait), the address checked against the heap. l: [1]
 * the address, [2] the free blocks before, [3] with the lease, [5] the call's us, [7] the allocator's mode, the last
 * allocation's mode and its flags (a byte each, low first); the result L_OK (l[1] the lease, to give
 * back) or why not (l[1] 0 - nothing to give back, but L_ADDRESS: the heap's answer, given back by the caller all the
 * same). route: the effects' reserve of the still's route (omk_fx.h fx_reserve) */
static u32 lease_take(volatile u32 *l, u32 bytes, u32 route, u32 kind, u32 job, const u8 *h)
{
    static const char name[16] = "OMKIT_FX_LEASE_";
    u32 hp[FX_HEAP_WORDS], i, n, t, addr, mode, flags;

    for (i = 0; i < FX_HEAP_WORDS; i++)
        hp[i] = rd(HEAP_ART + 4 * i);
    n = fx_lease_blocks(bytes, hp[2]);
    l[1] = 0;
    l[2] = free_blocks();
    mode = rd(ALLOC_MODE);
    flags = rd(ALLOC_FLAGS) & 0xffff;
    l[7] = (mode & 0xff) | (mode >> 16 & 0xff) << 8 | (flags & 0xff) << 16;
    /* Mode 1, no bar (flags bit 1: a mode change while the heap was in use). The reserve (flags bit 0: the 9 blocks of
     * the PRIM pool the heap of mode 1 lies on) is taken by the heap's first allocation and given back when the heap
     * empties (0x60413441, 0x60412f91): with it the last allocation's mode (the high half) is 1; without it the heap
     * is empty - the plain route at its first step, no texture and no mask taken yet - and our call takes the reserve
     * itself as any first allocation does (0x60412f66: a bitmap search of the pool, no wait loop; with our flag 2 a
     * pool without the blocks is a refusal, not a wait) */
    if ((mode & 0xffff) != 1 || (flags & 2) || ((flags & 1) ? (mode >> 16) != 1 : l[2] != 4096))
        return L_ALLOC;
    if (hp[0] != HEAP_BASE || hp[2] != FX_HEAP_BLOCK || (hp[FX_HEAP_BLOCKS] & 0xffff) != 4096)
        return L_HEAP;
    if (!fx_heap_ok(l[2], n, route))
        return L_RESERVE;
    for (i = 0; (*(const volatile u8 *)LOCK_513 & 1) || (*(const volatile u8 *)LOCK_HEAP & 0x80); i++) {
        if (i == 3)
            return L_LOCK;
        drv_sleep(1);
    }
    crumb(kind, 3, job, h);
    t = drv_ticks();
    addr = drv_fw_iw_alloc(bytes, FX_LEASE_FLAGS, name, FX_LEASE_TAG);
    l[5] = drv_ticks_since(t);
    l[1] = addr;
    l[3] = free_blocks();
    if (!addr)
        return L_REFUSED;
    crumb(kind, 4, job, h);
    return fx_lease_ok(hp, addr, bytes) ? L_OK : L_ADDRESS;
}

/* ... and its return: l[4] the free blocks after it, l[6] the call's us */
static void lease_give(volatile u32 *l, u32 addr, u32 kind, u32 job, const u8 *h)
{
    u32 t = drv_ticks();

    drv_fw_iw_free(addr);
    l[6] = drv_ticks_since(t);
    l[4] = free_blocks();
    crumb(kind, 5, job, h);
}

/* B1 at the step B (the job's task, CPU 0): take a block of r->lease[0] bytes and give it back. The owner's name: 15
 * bytes are copied into the heap's node */
static void lease(volatile fx_rec_t *r, const u8 *h)
{
    volatile u32 *l = r->lease;
    u32 n, c = *(const u32 *)(h + H_REQ);

    n = fx_lease_blocks(l[0], FX_HEAP_BLOCK);
    l[2] = free_blocks();
    if (!fx_dram(c, C_FILETYPE + 1) || *(const u8 *)(c + C_FILETYPE) != FILE_JPEG || h[H_P22]) {
        l[7] = L_JOB;
        return;
    }
    l[7] = lease_take(l, l[0], FX_ROUTE_MASK, FX_B, r->job, h);
    if (!l[1])
        return;
    lease_give(l, l[1], FX_B, r->job, h);   /* (L_ADDRESS: given back all the same - it is the heap's answer to our call) */
    if (!l[7] && (l[4] != l[2] || l[2] - l[3] != n))
        l[7] = L_COUNT;
}

/* The phase `raw` (fxraw.c, the job's task, CPU 0): the same lease and its return. 0 - leased (*addr), else why not
 * (the text by drv_fx_lease_why); kind: the crumbs' (phases 3 to 5 as B1's); w: [0] free before, [1] with it, [2] the
 * call's us */
u32 drv_fx_lease_take(u32 bytes, u32 route, u32 kind, u32 job, const u8 *h, u32 *addr, u32 *w)
{
    u32 l[8], why;

    l[1] = l[2] = l[3] = l[5] = l[7] = 0;   /* (set one by one: an initializer would be a call of memset) */
    why = lease_take(l, bytes, route, kind, job, h);

    w[0] = l[2];
    w[1] = l[3];
    w[2] = l[5];
    w[3] = l[7];
    if (why == L_ADDRESS && l[1]) {         /* not where the heap's blocks are: back at once */
        lease_give(l, l[1], kind, job, h);
        l[1] = 0;
    }
    *addr = why ? 0 : l[1];
    return why;
}

/* w: [0] free after, [1] the call's us */
void drv_fx_lease_give(u32 addr, u32 kind, u32 job, const u8 *h, u32 *w)
{
    u32 l[8];

    lease_give(l, addr, kind, job, h);
    w[0] = l[4];
    w[1] = l[6];
}

const char *drv_fx_lease_why(u32 why)
{
    return why < L_COUNT + 1 ? lease_why[why] : "?";
}

u32 drv_fx_heap_free(void)
{
    return free_blocks();
}

/* The heap of mode 1 as known (its object's base, its blocks of FX_HEAP_BLOCK): [lo, hi) */
void drv_fx_heap_span(u32 *lo, u32 *hi)
{
    *lo = HEAP_BASE;
    *hi = HEAP_BASE + 4096u * FX_HEAP_BLOCK;
}

/* graindrv.c's W after the planner, the mask route (the creator's task, CPU 0): the list's record; 1 - put the
 * probe's step at entry 1 (the list is n steps: room for it, the optics steps, the pass to the outputs, the selector's) */
u32 drv_fx_w(u8 *h, u32 n)
{
    volatile fx_t *f = fx();
    volatile fx_rec_t *r;
    u32 i, put;

    if (!f || !f->on || !h)
        return 0;
    r = take(f, FX_W, h);
    r->n = n;
    for (i = 0; i < 4 && i < n; i++)
        r->e[i] = *(const u32 *)(h + H_STEPS + 12 * i);
    put = f->before && n >= 2 && n + 4 <= STEPS && r->e[0] == STEP_D248 && r->e[1] == STEP_MASK;
    r->rc = put;
    r->seq = r->job;
    crumb(FX_W, 2, r->job, h);
    return put;
}

/* The probe's step before the mask's development (thunks.s: drv_tramp_fx_step, by the executor's calls; the job's task) */
u32 drv_fx_step(u8 *h)
{
    volatile fx_t *f = fx();
    volatile fx_rec_t *r;
    u32 k, t, rc;

    if (!h)
        return 0;
    crumb(FX_B, 0, 0, h);
    k = *(const u16 *)(h + H_STEP);
    t = drv_ticks();
    rc = drv_fw_job_wait(h);                /* the pass of 0x6038d248, if it made one */
    t = drv_ticks_since(t);
    if (f && f->on) {
        r = take(f, FX_B, h);
        r->rc = rc;
        r->wait_us = t;
        heaps(f, r);
        if (f->lease && !rc) {
            r->lease[0] = f->lease;
            lease(r, h);
        }
        r->seq = r->job;
        crumb(FX_B, 2, r->job, h);
    }
    if (k < STEPS)
        *(u32 *)(h + H_STEPS + 12 * k + 8) = 0;   /* as the stock step: no pass of its own to wait for */
    return 0;
}

/* The optics step, after its wait for the development 0x901 (the job's task) */
void drv_fx_after(u8 *h, u32 rc, u32 wait_us)
{
    volatile fx_t *f = fx();
    volatile fx_rec_t *r;

    if (!f || !f->on || !h)
        return;
    r = take(f, FX_A, h);
    r->rc = rc;
    r->wait_us = wait_us;
    heaps(f, r);
    r->seq = r->job;
    crumb(FX_A, 2, r->job, h);
}

u32 drv_fx_size(void)
{
    return sizeof(fx_t);
}

/* Core task, after drv_fx_setup: B1's bytes (0 - none). 0, or -2 */
int drv_fx_lease(u32 bytes)
{
    volatile fx_t *f = fx();

    if (!f || !f->before || bytes > FX_LEASE_MAX)
        return -2;
    f->lease = bytes;
    return 0;
}

/* Core task, at start: the crumbs of the run before, the settings, the ring (mem: an arena block of drv_fx_size bytes,
 * uncached). 0, or -2 a bad setting */
int drv_fx_setup(u32 before, u32 max, u32 idle_ms, void *mem, u32 bytes)
{
    volatile u32 *c = drv_probe_crumb();
    volatile fx_t *f = (volatile fx_t *)mem;
    u32 i;

    if (c[0] == CRUMB_MAGIC)
        log_printf(OMK_LOG_INFO, "fx: crumbs before: kind %u job %u phase %u at %u us h %08x", c[1] >> 28,
                   c[1] & 0xffffff, c[1] >> 24 & 15, c[2], c[3]);
    if (!mem || bytes < sizeof(fx_t) || !max || max > FX_NODES)
        return -2;
    for (i = 0; i < sizeof(fx_t) / 4; i++)
        ((volatile u32 *)f)[i] = 0;
    f->before = before;
    f->max = max;
    f->idle_ms = idle_ms;
    c[1] = c[2] = c[3] = 0;
    c[0] = CRUMB_MAGIC;
    f->on = 1;
    ((volatile u32 *)((u32)fx_slot + DRV_UNCACHED))[0] = (u32)mem;
    return 0;
}

static void words(u32 job, const char *what, const volatile u32 *w, u32 n)
{
    log_printf(OMK_LOG_INFO, "fx: job %u %s: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x", job, what, w[0],
               n > 1 ? w[1] : 0, n > 2 ? w[2] : 0, n > 3 ? w[3] : 0, n > 4 ? w[4] : 0, n > 5 ? w[5] : 0,
               n > 6 ? w[6] : 0, n > 7 ? w[7] : 0, n > 8 ? w[8] : 0, n > 9 ? w[9] : 0, n > 10 ? w[10] : 0);
}

/* The record's lines (the kinds W, B, A; a walk's end FX_END_*) */
static void report(volatile fx_rec_t *r)
{
    const volatile u32 *hp;
    u32 k, cnt, blocks, most, j = r->job;

    log_printf(OMK_LOG_INFO, "fx: %c job %u at %u us h %08x cpu %u type %04x: C %04x/%u/%u, P+22 %u, h+11340 %u, alloc "
               "%08x %x", "WBA"[r->kind], j, r->ticks, r->h, r->cpu, r->type, r->mode & 0xffff, r->mode >> 16 & 0xff,
               r->mode >> 24, r->p22, r->d248, r->alloc[0], r->alloc[1] & 0xffff);
    words(j, "desc", r->desc, 8);
    if (r->kind == FX_W) {
        log_printf(OMK_LOG_INFO, "fx: job %u list %u: %08x %08x %08x %08x, step %u", j, r->n, r->e[0], r->e[1], r->e[2],
                   r->e[3], r->rc);
        return;
    }
    log_printf(r->rc ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: job %u wait %u us rc %x", j, r->wait_us, r->rc);
    if (r->lease[0] && r->lease[7] == L_JOB)
        log_printf(OMK_LOG_INFO, "fx: job %u lease: none (%s)", j, lease_why[L_JOB]);
    else if (r->lease[0])
        log_printf(r->lease[7] ? OMK_LOG_WARN : OMK_LOG_INFO, "fx: job %u lease %u bytes: %08x, free %u -> %u -> %u, "
                   "take %u us, return %u us%s%s", j, r->lease[0], r->lease[1], r->lease[2], r->lease[3], r->lease[4],
                   r->lease[5], r->lease[6], r->lease[7] ? ": " : ", ok", lease_why[r->lease[7] < L_COUNT + 1 ? r->lease[7] : 0]);
    words(j, "desc+32", r->desc + 8, 8);
    words(j, "wb+4464", r->wb, 10);
    for (k = 0; k < 2; k++) {
        hp = r->heap[k];
        log_printf(OMK_LOG_INFO, "fx: job %u heap %u: base %08x last %08x block %u blocks %u free %u", j, k + 1, hp[0],
                   hp[1], hp[2], hp[FX_HEAP_BLOCKS] & 0xffff, hp[FX_HEAP_FREE] & 0xffff);
    }
    hp = r->heap[r->nodes_heap];
    words(j, "heap", hp, 11);
    words(j, "heap+44", hp + 11, FX_HEAP_WORDS - 11);
    fx_free((const u32 *)r->nodes, r->nodes_n, &cnt, &blocks, &most);
    log_printf(OMK_LOG_INFO, "fx: job %u walk heap %u: %u nodes, end %u; free %u nodes %u blocks, most %u", j,
               r->nodes_heap + 1, r->nodes_n, r->nodes_end, cnt, blocks, most);
    for (k = 0; k < r->nodes_n; k++)
        words(j, "node", r->nodes + k * FX_NODE_REC, FX_NODE_REC);
}

static void idle(volatile fx_t *f, u32 now)
{
    u32 v[4], ch;

    if (!f->idle_ms || (int)(now - f->idle_next) < 0)
        return;
    f->idle_next = now + f->idle_ms;
    v[0] = rd(ALLOC_MODE);
    v[1] = rd(ALLOC_FLAGS) & 0xffff;
    v[2] = (rd(HEAP_ART + 4 * FX_HEAP_FREE) & 0xffff) | rd(HEAP_ART + 4 * FX_HEAP_BLOCKS) << 16;
    v[3] = (rd(HEAP_ISO + 4 * FX_HEAP_FREE) & 0xffff) | rd(HEAP_ISO + 4 * FX_HEAP_BLOCKS) << 16;
    ch = v[0] != f->idle[0] || v[1] != f->idle[1] || v[2] != f->idle[2] || v[3] != f->idle[3];
    if (!ch && now - f->idle_quiet < QUIET_MS)
        return;
    f->idle_quiet = now;
    f->idle[0] = v[0];
    f->idle[1] = v[1];
    f->idle[2] = v[2];
    f->idle[3] = v[3];
    log_printf(OMK_LOG_INFO, "fx: idle %u ms: alloc %08x %x; heap 1 free %u of %u, heap 2 free %u of %u%s", now, v[0],
               v[1], v[2] & 0xffff, v[2] >> 16, v[3] & 0xffff, v[3] >> 16, ch ? "" : " (same)");
}

/* Core task: the records to the log, then the idle look */
void drv_fx_service(u32 now)
{
    volatile fx_t *f = fx();
    volatile fx_rec_t *r;
    u32 seq;

    if (!f || !f->on)
        return;
    while (f->logged != f->jobs) {
        seq = f->logged;
        if (f->jobs - seq > RING) {         /* overwritten before the log took them */
            f->lost += f->jobs - seq - RING;
            log_printf(OMK_LOG_WARN, "fx: %u records lost", f->jobs - seq - RING);
            f->logged = f->jobs - RING;
            continue;
        }
        r = &f->ring[seq % RING];
        if (r->seq != seq + 1)
            break;                          /* still being written */
        report(r);
        f->logged = seq + 1;
    }
    idle(f, now);
}

#endif
