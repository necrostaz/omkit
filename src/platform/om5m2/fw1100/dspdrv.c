/* The DSP service: our own programs on the image engine, as job 13 of the firmware's engine harness. Both builds: the
 * lens effects of the optics layer post their programs through it. A debug build alone has the slot's reset before a
 * program (DSP_F_RESET, the bench) and the copy of the window's words in the end callback (the bench's result).
 *
 * The harness (firmware 1.100, read from its code): submit 0x6032cd5c(job, 0, record of 19 words, slot) passes a packet
 * to the engine task of the slot (DSP0/DSP1, CPU 1); the task calls the job's setter from the table 0x61e3aeac (job 13:
 * 0x61e3aee0, a stub 0x6032d7b2 that nobody posts) with the record from its word 2, then starts the engine at the
 * program's address in the window's word +0x200010. The engine's end interrupt calls the record's word 0 with word 1
 * and the result (0) on the CPU that posted; the job's deadline (100 ms for job 13) ends in the firmware's recovery and
 * the result 0xa111. Job 13's number is free: one data word, the setter, is all that changes in the firmware.
 *
 * The parts:
 * - drv_dsp_init, drv_dsp_install, drv_dsp_restore, drv_dsp_run - a task of CPU 0;
 * - the setter (drv_dsp_setter) - the engine task on CPU 1, inside the firmware's start of the job;
 * - the end callback (drv_dsp_done) - an interrupt handler on CPU 0;
 * - the table word's change (drv_dsp_cpu1) - the task CPUCALL_CPU1 on CPU 1, through 0x60056757.
 * The three on CPU 1 or in an interrupt read no cached variable of core, call no service of core and write no log: they
 * take everything from the mailbox at a fixed address, uncached (drv.c's ARENA_TAIL keeps it out of the arena).
 *
 * The table word is read by CPU 1 through its data cache, so a write past the cache alone may not be seen there: the
 * change runs on CPU 1, writes the word past the cache, writes the line back and drops it from CPU 1's cache (0x60844232;
 * the line is never dirty, nobody writes these tables, so the write-back writes nothing) and reads the word back through
 * the cache. A setter CPU 1 did not see would be the stub: it writes no program's address, and the engine would start
 * the slot's last program with our parameters. Not the bare drop 0x608442e6: for a cached address it also discards the
 * whole bus buffer of the CPU (bit 0 of 0x98100000 + 0x400 * CPU, whatever the range), which no code of the firmware's
 * own tasks does (only a command of the ARM helper reaches it); a write of CPU 1 still in that buffer, such as a dirty
 * line just evicted by the call's own stack, would be lost. 0x60844232 drains the buffer instead (bit 4), as every
 * CPU's start and the firmware's whole-cache routine do.
 *
 * One request at a time, waited for by an event with a deadline of our own; a request given up stays pending until its
 * answer (dspwork.h). A request may ask the setter to reset the slot first (DSP_F_RESET, the debug bench: the engine's
 * state the stock jobs leave behind): the firmware's own reset of a slot, bounded (dsp_slot_reset); the slot's control
 * registers are device addresses 0x9d.../0x9e..., not the firmware's memory. A record the setter does not trust starts the safe program: job 13's own program from the flash
 * (it only stops), read into the mailbox at start and checked by its CRC. */
#include "omk_types.h"
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "dspwork.h"

#ifdef OMK_DEBUG
#define MBOX 0xa375f700u                    /* drv.c: ARENA_TAIL, 0xa375f700..0xa375ff00 */
#else
#define MBOX 0xa377f800u                    /* drv.c: ARENA_TAIL, the region's last 2 KB (no debug memory after it) */
#endif
#define MB ((dsp_shared_t *)MBOX)
#define IB_AT (MBOX + 0x1c0)                /* the table word's change */
#define SAFE (MBOX + 0x200)                 /* the safe program, 64-aligned */
#define ARENA_LO 0xa3470000u                /* drv.c: the arena never starts below; it ends at the mailbox */
#define W1_LO 0xa16a5000u                   /* drv.c: W1, the spare region core takes: the setter takes blocks there */
#define W1_HI 0xa19e0000u                   /* only while the mailbox's word w1 says core uses it (drv_mem_use) */

#define TABLE13 0x61e3aee0u                 /* the setter of job 13 in the firmware's table 0x61e3aeac (.data, out of
                                               the range DbgSup guards) */
#define STUB13 0x6032d7b2u                  /* its stock value: retf */
#define WINDOW 0x9d000000u                  /* the engine's window of slot 0; slot 1 at +0x1000000 */
#define WIN_PROG 0x200010u                  /* the window's word with the program's address */

#define SAFE_FLASH 0x44464400u              /* job 13's program: element 13 of the resource group 0x8007, area 6 */
#define SAFE_LEN 0x600u
#define SAFE_CRC 0x6276987cu                /* CRC-32 of those 0x600 bytes of firmware 1.100 */

#define CPU1_WAIT_MS 50                     /* the table word's change on CPU 1: the firmware's call does not wait */

enum { ST_OFF, ST_READY, ST_SET, ST_BROKEN };
enum { IB_NONE, IB_OK, IB_OTHER, IB_UNSEEN };
#define IB_HOW_OLD 0x21444c4fu              /* "OLD!": the debug A/B's old drop (0x608442e6); any other word - 0x60844232 */

typedef struct {
    volatile u32 attempt;                   /* CPU 0: the change asked, written last */
    volatile u32 cancel;                    /* CPU 0: the attempt given up - CPU 1 must not start it any more */
    volatile u32 want, expect;              /* the new word, the word it replaces */
    volatile u32 seen;                      /* CPU 1: the word read back through its cache (or the other value found) */
    volatile u32 state;                     /* CPU 1: IB_* */
    volatile u32 cpu;                       /* CPU 1: the CPU it ran on */
    volatile u32 done;                      /* CPU 1: the attempt done, written last */
    volatile u32 how;                       /* CPU 0: IB_HOW_OLD - a debug build's old drop of the line (A/B) */
} dsp_inst_t;

#define IB ((dsp_inst_t *)IB_AT)

typedef char dsp_shared_fits[sizeof(dsp_shared_t) <= IB_AT - MBOX ? 1 : -1];
typedef char dsp_inst_fits[sizeof(dsp_inst_t) <= SAFE - IB_AT ? 1 : -1];

#ifdef OMK_DEBUG
/* A debug build's trail of the service's steps on CPU 0, next to the change's block. The mailbox is out of the arena and
 * nothing at start writes it before drv_dsp_init, so a reset that keeps the RAM (the debug service's RAM log next to it
 * outlives one) keeps the trail and the last request's marks: drv_dsp_init logs them before it clears the mailbox */
enum { TR_CHANGE = 1, TR_CHANGED, TR_POST, TR_SUBMITTED, TR_ANSWERED };

typedef struct {
    volatile u32 magic;                     /* TRAIL_MAGIC: the words below are the service's, not a power-off's noise */
    volatile u32 step;                      /* TR_* */
    volatile u32 seq;                       /* the request (TR_POST on), or the change's attempt */
    volatile u32 at;                        /* drv_ticks at the step */
    volatile u32 code;                      /* the submit's code (TR_SUBMITTED on) */
    volatile u32 fresh;                     /* 1 from a change of the table word up to the next request's answer */
} dsp_trail_t;

#define TRAIL_AT (IB_AT + 0x28)
#define TRAIL ((dsp_trail_t *)TRAIL_AT)
#define TRAIL_MAGIC 0x4c525444u             /* "DTRL" */

typedef char dsp_trail_after_inst[sizeof(dsp_inst_t) <= TRAIL_AT - IB_AT && TRAIL_AT + sizeof(dsp_trail_t) <= SAFE ?
    1 : -1];

static void trail(u32 step, u32 seq)
{
    dsp_trail_t *t = TRAIL;

    t->seq = seq;
    t->at = drv_ticks();
    t->magic = TRAIL_MAGIC;
    t->step = step;                         /* last */
}
#else
#define trail(step, seq) ((void)0)
#endif
typedef char dsp_outcomes_are_the_api[(int)DSP_OK == (int)DRV_DSP_OK && (int)DSP_REJECTED == (int)DRV_DSP_REJECTED &&
    (int)DSP_ENGINE_LATE == (int)DRV_DSP_ENGINE_LATE && (int)DSP_FW_REFUSED == (int)DRV_DSP_FW_REFUSED &&
    (int)DSP_GIVEN_UP == (int)DRV_DSP_GIVEN_UP && DSP_RESET_FAILED == DRV_DSP_RESET_FAILED ? 1 : -1];

/* thunks.s */
void drv_tramp_dsp_setter(void);
void drv_tramp_dsp_done(void);
void drv_tramp_dsp_cpu1(void);
u32 drv_fw_dsp_submit(u32 slot, volatile u32 *rec);
int drv_fw_cpu_call(u32 cpu, void (*fn)(void));
u32 drv_fw_flash_read(u32 len, u32 flash, u32 dst);
int drv_ev_iset(int id);
int drv_dcache_wbinv_fw(u32 addr, u32 len);
#ifdef OMK_DEBUG
int drv_dcache_inv_fw(u32 addr, u32 len);
#endif
/* drv.c */
int drv_ev_create(const char *name);
int drv_ev_wait(int id, u32 ms);
int drv_ev_clear(int id);

static u32 state;                           /* CPU 0 only */
static u32 w1_word;                         /* DSP_W1_ON while core uses W1 (dsp_w1_use), CPU 0 only */
static u32 attempts;
static u32 how;                             /* IB_HOW_OLD by drv_dsp_cpu1_old (a debug build's A/B), else 0; CPU 0 only */
static volatile u32 claimed;                /* a caller inside install, restore or run (dsp_claim, under drv_lock): the
                                               callers are tasks of CPU 0 - core's bench over USB and the optics worker */

/* The service taken for one caller: 1, or 0 - another task of CPU 0 is inside it */
static int claim(void)
{
    u32 st = drv_lock();
    int ok = dsp_claim(&claimed);

    drv_unlock(st);
    return ok;
}

/* ---- CPU 1 and the interrupt: constants and the mailbox only ---- */

/* The areas a record's blocks may be in (dspwork.h): the arena up to the mailbox; W1 too while core uses it (its word in
 * the mailbox, written by the core task past the cache: a setter that reads the old value refuses a W1 block, which
 * ends in the safe program - the job fails, nothing runs out of place). The bounds are constants either way */
static u32 areas(const dsp_shared_t *s, u32 *a)
{
    a[0] = ARENA_LO;
    a[1] = MBOX;
    a[2] = W1_LO;
    a[3] = W1_HI;
    return s->w1 == DSP_W1_ON ? 2 : 1;
}

static void win_copy(volatile u32 *w, u32 off, u32 src, u32 n)
{
    const volatile u32 *p = (const volatile u32 *)(uptr)src;
    u32 i;

    w += off >> 2;
    for (i = 0; i < n >> 2; i++)            /* n <= DSP_WIN_MAX: at most 0x5c0 words */
        w[i] = p[i];
}

/* The setter: r - the record from word 2 (the packet, uncached); its byte 71 holds the post's flags, the slot in the low
 * four bits (firmware: rec+68..+71 - job, CPU, batch, flags) */
void drv_dsp_setter(const volatile u32 *r)
{
    dsp_shared_t *s = MB;
    u32 slot = ((const volatile u8 *)r)[71] & 15;
    volatile u32 *w = (volatile u32 *)(uptr)(WINDOW + (slot << 24));
    u32 a[2 * DSP_AREAS], na = areas(s, a);
    u32 why = dsp_rec_check(r, s->posted, a, na);
    u32 prog = SAFE;
#ifdef OMK_DEBUG
    u32 t, n;

    /* the reset first: whatever it clears, the window is written after it. Our posts go to slots 0 and 1 alone */
    if (why == DSP_REJ_NONE && (r[DSP_R_FLAGS - DSP_R_MAGIC] & DSP_F_RESET) && slot <= 1) {
        t = drv_ticks();
        n = dsp_slot_reset((volatile u32 *)(uptr)(WINDOW + (slot << 24) + DSP_E_CTL),
                           (volatile u32 *)(uptr)(WINDOW + (slot << 24) + DSP_E_603404), DSP_RESET_READS);
        s->reset_us = (drv_ticks() - t) & DRV_TICKS_MASK;
        s->reset = n ? n : DSP_RESET_READS | DSP_RESET_FAILED;
        if (!n)
            why = DSP_REJ_RESET;            /* the safe program: the slot's state is not known */
    }
#else
    if (why == DSP_REJ_NONE && (r[DSP_R_FLAGS - DSP_R_MAGIC] & DSP_F_RESET))
        why = DSP_REJ_FLAGS;                /* a release build has no reset: a record asking for it is not ours */
#endif
    if (why == DSP_REJ_NONE) {
        win_copy(w, r[DSP_R_CONST_LOCAL - DSP_R_MAGIC], r[DSP_R_CONST - DSP_R_MAGIC], r[DSP_R_CONST_BYTES - DSP_R_MAGIC]);
        win_copy(w, r[DSP_R_PAR_LOCAL - DSP_R_MAGIC], r[DSP_R_PAR - DSP_R_MAGIC], r[DSP_R_PAR_BYTES - DSP_R_MAGIC]);
        prog = r[DSP_R_PROG - DSP_R_MAGIC];
    }
    w[WIN_PROG >> 2] = prog;
    s->t_start = drv_ticks();
    s->rejected = why;
    s->started = r[DSP_R_SEQ - DSP_R_MAGIC];    /* last */
}

/* The end callback: result - 0 at the engine's end, 0xa102/0xa103/0xa111 from the harness (a u16) */
void drv_dsp_done(u32 result)
{
    dsp_shared_t *s = MB;
#ifdef OMK_DEBUG                            /* the bench's result: the window's words (a release build copies none) */
    u32 n = s->win_n, i;

    if (n > DSP_WIN_COPY)
        n = DSP_WIN_COPY;
    if (n) {
        const volatile u32 *w = (const volatile u32 *)(uptr)(WINDOW + ((s->rec[DSP_R_SLOT] & 1) << 24) + s->win_at);

        for (i = 0; i < n; i++)
            s->win[i] = w[i];
    }
#endif
    dsp_answer(s, result & 0xffff, drv_ticks());
    drv_ev_iset((int)s->ev);
}

/* The table word's change on CPU 1 (task CPUCALL_CPU1). It may run after CPU 0 gave the attempt up: then it does nothing */
void drv_dsp_cpu1(void)
{
    dsp_inst_t *b = IB;
    u32 a = b->attempt, v;
    volatile u32 *unc = (volatile u32 *)(uptr)(TABLE13 + DRV_UNCACHED);

    if (!a || b->cancel == a || b->done == a)
        return;
    b->cpu = drv_cpu();
    v = *unc;
    if (v != b->expect && v != b->want) {
        b->seen = v;
        b->state = IB_OTHER;
        b->done = a;
        return;
    }
    *unc = b->want;
#ifdef OMK_DEBUG
    if (b->how == IB_HOW_OLD)
        drv_dcache_inv_fw(TABLE13, 16);     /* [debug] dsp_cpu1_inv = old: the drop before the fix, for the A/B */
    else
#endif
        drv_dcache_wbinv_fw(TABLE13, 16);
    v = *(volatile u32 *)(uptr)TABLE13;
    b->seen = v;
    b->state = v == b->want ? IB_OK : IB_UNSEEN;
    b->done = a;
}

/* ---- CPU 0 ---- */

static u32 table_word(void)
{
    return *(volatile u32 *)(uptr)(TABLE13 + DRV_UNCACHED);
}

/* The table word: expect -> want, on CPU 1. 0, or <0. The firmware's call does not wait for the function and has no
 * answer of its own: the result comes back in the mailbox, polled at 1 ms as the firmware itself waits for its calls
 * (0x6005a72e); an event set from CPU 1 would need the cross-CPU path of OlyEvSt, which nothing of ours has used. A call
 * that has not run within CPU1_WAIT_MS is given up (cancel) and the service stays off until a restart: CPU 1 may still
 * change the word later */
static int word_change(u32 want, u32 expect)
{
    dsp_inst_t *b = IB;
    u32 a = ++attempts, i;
    int rc;

    b->want = want;
    b->expect = expect;
    b->seen = 0;
    b->state = IB_NONE;
    b->cpu = 0xff;
    b->how = how;
    b->attempt = a;                         /* last */
    log_printf(OMK_LOG_DEBUG, "dsp: table word %08x -> %08x: the call on CPU 1", expect, want);
    trail(TR_CHANGE, a);
    rc = drv_fw_cpu_call(1, drv_tramp_dsp_cpu1);
    if (rc) {
        log_printf(OMK_LOG_WARN, "dsp: the call on CPU 1 not posted (%d)", rc);
        return -1;
    }
    for (i = 0; i < CPU1_WAIT_MS && b->done != a; i++)
        drv_sleep(1);
    if (b->done != a) {
        b->cancel = a;
        log_printf(OMK_LOG_WARN, "dsp: the call on CPU 1 did not run in %u ms; the service off", CPU1_WAIT_MS);
        return -2;
    }
    if (b->state != IB_OK) {
        log_printf(OMK_LOG_WARN, "dsp: table word on CPU %u: %s %08x (want %08x)", b->cpu,
                   b->state == IB_OTHER ? "another value" : "not seen through the cache, read", b->seen, want);
        return -3;
    }
    trail(TR_CHANGED, a);
#ifdef OMK_DEBUG
    TRAIL->fresh = 1;                       /* the trail marks the next request as the first after the change */
#endif
    log_printf(OMK_LOG_DEBUG, "dsp: table word %08x on CPU %u after %u ms", want, b->cpu, i);
    return 0;
}

#ifdef OMK_DEBUG
/* What the run before left in the mailbox: its last request and the last change of the table word, with the trail. Only
 * with the trail's magic (a power-off leaves noise). A run that ended at a request tells here how far it got: posted
 * and not set up - CPU 1's engine task never ran our setter; set up and not answered - the engine or the firmware's
 * harness did not finish; the change not done - CPU 1 did not end the call */
static void last_run(void)
{
    const dsp_shared_t *s = MB;
    const dsp_inst_t *b = IB;
    const dsp_trail_t *t = TRAIL;

    if (t->magic != TRAIL_MAGIC)
        return;
    log_printf(OMK_LOG_INFO, "dsp: the run before: step %u (request or change %u, code %x, first after a change %u) at "
               "%u us; table word change %u done %u state %u seen %08x on CPU %x", t->step, t->seq, t->code, t->fresh,
               t->at, b->attempt, b->done, b->state, b->seen, b->cpu);
    log_printf(OMK_LOG_INFO, "dsp: the run before: the table line on CPU 1 dropped by %s", b->how == IB_HOW_OLD ?
               "0x608442e6 (old: with the bus buffer's discard)" : "0x60844232 (write-back and drain)");
    log_printf(OMK_LOG_INFO, "dsp: the run before: request %u posted at %u us, set up %u at %u us (rejected %u), answered "
               "%u at %u us (result %x)", s->posted, s->t_post, s->started, s->t_start, s->rejected, s->done, s->t_done,
               s->result);
}
#endif

int drv_dsp_init(void)
{
    u32 *p, got, crc;
    int ev;

    if (drv_cpu())
        return -1;
    if (state != ST_OFF)
        return state == ST_BROKEN ? -5 : 0;
#ifdef OMK_DEBUG
    last_run();
#endif
    for (p = (u32 *)(uptr)MBOX; p < (u32 *)(uptr)SAFE; p++)
        *(volatile u32 *)p = 0;
    MB->w1 = w1_word;                       /* W1 in core's use since before the service (drv_mem_use) */
    state = ST_BROKEN;
    ev = drv_ev_create("OMK_DSPD");
    if (ev < 0) {
        log_printf(OMK_LOG_WARN, "dsp: no event (%d)", ev);
        return -5;
    }
    MB->ev = (u32)ev;
#ifdef OMK_EMU
    /* An emulator build alone: the emulator models no NAND but the file system's area, and a read of 0x60179b28 stops
     * its session. The case puts job 13's 0x600 bytes at SAFE before core starts; the CRC below checks them as on a
     * camera */
    got = SAFE;
#else
    got = drv_fw_flash_read(SAFE_LEN, SAFE_FLASH, SAFE);
#endif
    crc = got == SAFE ? crc32_update(0, (const void *)(uptr)SAFE, SAFE_LEN) : 0;
    if (got != SAFE || crc != SAFE_CRC) {
        log_printf(OMK_LOG_WARN, "dsp: the safe program: read %08x, crc %08x (want %08x)", got, crc, SAFE_CRC);
        return -5;
    }
    state = ST_READY;
    log_printf(OMK_LOG_INFO, "dsp: ready: mailbox %08x, safe program %08x, event %d", MBOX, SAFE, ev);
#ifdef OMK_DEBUG
    log_printf(how == IB_HOW_OLD ? OMK_LOG_WARN : OMK_LOG_INFO, "dsp: the table line on CPU 1 is dropped by %s ([debug] "
               "dsp_cpu1_inv = %s)", how == IB_HOW_OLD ? "0x608442e6, with the bus buffer's discard" :
               "0x60844232, write-back and drain", how == IB_HOW_OLD ? "old" : "new");
#endif
    return 0;
}

/* Our setter in job 13's table word, seen on CPU 1. Read again before every post: a sleep may have taken it back. The
 * caller holds the claim */
static int install(void)
{
    u32 ours = (u32)(uptr)drv_tramp_dsp_setter, v;

    if (state == ST_SET) {
        if (table_word() == ours)
            return 0;
        state = ST_READY;
    }
    if (state != ST_READY)
        return -2;
    v = table_word();
    if (v != STUB13 && v != ours) {
        log_printf(OMK_LOG_WARN, "dsp: job 13's setter is %08x, not the stub %08x: the service off", v, STUB13);
        state = ST_BROKEN;
        return -6;
    }
    if (word_change(ours, STUB13)) {
        state = ST_BROKEN;
        return -3;
    }
    state = ST_SET;
    return 0;
}

int drv_dsp_install(void)
{
    int rc;

    if (drv_cpu())
        return -1;
    if (!claim())
        return -7;
    rc = install();
    dsp_release(&claimed);
    return rc;
}

/* The stub back (before a sleep or the power off): only with no request pending - its setter may still be called */
static int restore(void)
{
    if (state != ST_SET)
        return 0;
    if (dsp_busy(MB)) {
        log_printf(OMK_LOG_WARN, "dsp: a request pending: the setter stays");
        return -4;
    }
    if (word_change(STUB13, (u32)(uptr)drv_tramp_dsp_setter)) {
        state = ST_BROKEN;
        return -3;
    }
    state = ST_READY;
    return 0;
}

int drv_dsp_restore(void)
{
    int rc;

    if (drv_cpu())
        return -1;
    if (!claim())
        return -7;
    rc = restore();
    dsp_release(&claimed);
    return rc;
}

typedef struct {
    u32 t_post;
} run_ctx;

static void run_wait(void *x, u32 ms)
{
    (void)x;
    drv_ev_wait((int)MB->ev, ms);
    drv_ev_clear((int)MB->ev);
}

static u32 run_since(void *x)
{
    return drv_ticks_since(((run_ctx *)x)->t_post);
}

/* The caller holds the claim. The check that no request is pending and the post are one step under drv_lock as well
 * (the end callback, an interrupt of CPU 0, only ever frees the service) */
static int run(const drv_dsp_req *q, drv_dsp_res *o)
{
    dsp_shared_t *s = MB;
    volatile u32 *r = s->rec;
    run_ctx c;
    dsp_env_t e = {run_wait, run_since, &c};
    u32 seq, code, st;
    int rc;

    rc = install();
    if (rc)
        return rc;
    if (q->slot > 1 || q->res_words > DSP_WIN_COPY || (q->res_local & 3) || q->res_local > 0x2000 - 4 * q->res_words)
        return -4;
#ifndef OMK_DEBUG
    if (q->reset || q->res_words)
        return -4;                          /* the reset and the window's copy: the debug bench's alone */
#endif
    c.t_post = drv_ticks();
    st = drv_lock();
    seq = dsp_post(s, c.t_post);            /* 0: the last request has no answer yet - nothing changed */
    drv_unlock(st);
    if (!seq)
        return -7;
    r[DSP_R_CALLBACK] = (u32)(uptr)drv_tramp_dsp_done;
    r[DSP_R_CONTEXT] = MBOX;
    r[DSP_R_MAGIC] = DSP_MAGIC;
    r[DSP_R_PROG] = q->prog;
    r[DSP_R_PAR] = q->par;
    r[DSP_R_PAR_BYTES] = q->par_bytes;
    r[DSP_R_PAR_LOCAL] = q->par_local;
    r[DSP_R_CONST] = q->cst;
    r[DSP_R_CONST_BYTES] = q->cst_bytes;
    r[DSP_R_CONST_LOCAL] = q->cst_local;
    r[DSP_R_SLOT] = q->slot;
    r[DSP_R_FLAGS] = q->reset ? DSP_F_RESET : 0;
    s->win_at = q->res_local;
    s->win_n = q->res_words;
    /* the setter's own check, here first: a record it would refuse is not posted at all - but for prog 0, which asks
     * for the safe program by the setter's refusal (the bench's first step: the harness alone, no program of ours) */
    {
        u32 a[2 * DSP_AREAS], n = areas(s, a);

        rc = dsp_rec_check(&r[DSP_R_MAGIC], seq, a, n);
    }
    if (q->prog ? rc != DSP_REJ_NONE : rc != DSP_REJ_PROG) {
        dsp_post_failed(s, 0);
        return -4;
    }
    drv_ev_clear((int)s->ev);
#ifdef OMK_EMU
    log_printf(OMK_LOG_INFO, "dsp: emu: request %u, the record's flags %x", seq, r[DSP_R_FLAGS]);
#endif
    trail(TR_POST, seq);
    code = drv_fw_dsp_submit(q->slot, r);
#ifdef OMK_DEBUG
    TRAIL->code = code;
#endif
    trail(TR_SUBMITTED, seq);
    if (code)
        dsp_post_failed(s, code);
    else if (!dsp_wait(s, seq, &e, 10, q->wait_ms * 1000)) {
        o->outcome = DSP_GIVEN_UP;
        o->seq = seq;
        o->waited_us = run_since(&c);
        log_printf(OMK_LOG_WARN, "dsp: request %u on slot %u: no answer in %u ms, pending", seq, q->slot, q->wait_ms);
        return 0;
    }
    trail(TR_ANSWERED, seq);
#ifdef OMK_DEBUG
    TRAIL->fresh = 0;
#endif
    o->outcome = code ? DSP_FW_REFUSED : dsp_outcome(s);
    o->result = s->result;
    o->rejected = s->rejected;
    o->reset = s->reset;
    o->reset_us = s->reset_us;
    o->seq = seq;
    o->start_us = s->started == seq ? (s->t_start - c.t_post) & DRV_TICKS_MASK : 0;
    o->done_us = (s->t_done - c.t_post) & DRV_TICKS_MASK;
    o->waited_us = run_since(&c);
    o->res_n = 0;
    if (!code)
        for (; o->res_n < q->res_words; o->res_n++)
            o->res[o->res_n] = s->win[o->res_n];
    return 0;
}

int drv_dsp_run(const drv_dsp_req *q, drv_dsp_res *o)
{
    int rc;

    if (drv_cpu())
        return -1;
    if (!claim())
        return -7;                          /* another task of CPU 0 is posting or changing the setter's word */
    rc = run(q, o);
    dsp_release(&claimed);
    return rc;
}

/* Core task (drv.c's drv_mem_use for W1): the setter takes the records' blocks in W1 too (on), or in the arena alone
 * (off: also when core gives W1 up at run time). Before drv_dsp_init the word is kept for it (it clears the mailbox) */
void dsp_w1_use(int on)
{
    w1_word = on ? DSP_W1_ON : 0;
    if (state != ST_OFF && !drv_cpu())
        MB->w1 = w1_word;
}

#ifdef OMK_DEBUG
/* [debug] dsp_cpu1_inv (dsp.c, before drv_dsp_init): 1 - the old drop of the table line on CPU 1 (0x608442e6, which also
 * discards CPU 1's bus buffer), 0 - 0x60844232. The same core image for both sides of an A/B on the camera */
void drv_dsp_cpu1_old(int old)
{
    how = old ? IB_HOW_OLD : 0;
}
#endif

/* The mailbox is cleared by drv_dsp_init: before it, or with the service off, nothing was posted */
int drv_dsp_pending(void)
{
    return state != ST_OFF && dsp_busy(MB);
}

#ifdef OMK_EMU
/* An emulator build alone, never a camera: the emulator runs CPU 0 alone, so the word's change on CPU 1 never runs. Our
 * setter goes into job 13's word past the cache from CPU 0 and is taken as set, so that a post runs up to the firmware's
 * ring (the engine is not modelled: no answer, the request is given up) */
int drv_dsp_emu_set(void)
{
    u32 ours = (u32)(uptr)drv_tramp_dsp_setter;

    if (drv_cpu() || state != ST_READY || table_word() != STUB13)
        return -1;
    *(volatile u32 *)(uptr)(TABLE13 + DRV_UNCACHED) = ours;
    state = ST_SET;
    log_printf(OMK_LOG_INFO, "dsp: emu: job 13's setter %08x set from CPU 0, not checked on CPU 1", ours);
    return 0;
}

/* An emulator build alone: the setter's reset (dsp_slot_reset, as compiled for the camera) on two stand-ins for a slot's
 * registers in RAM - the emulator models no engine, and the setter, on CPU 1, never runs there. One stand-in has bit 2
 * of the status set (ended at the first read), the other never does (the bound). 0 - both as expected */
int drv_dsp_emu_reset(void)
{
    static volatile u32 ctl[17], reg[1];
    u32 t, n1, n2, us;

    ctl[(DSP_E_STATUS - DSP_E_CTL) >> 2] = DSP_RESET_ENDED;
    n1 = dsp_slot_reset(ctl, reg, DSP_RESET_READS);
    ctl[(DSP_E_STATUS - DSP_E_CTL) >> 2] = ~DSP_RESET_ENDED;
    reg[0] = 0;
    t = drv_ticks();
    n2 = dsp_slot_reset(ctl, reg, DSP_RESET_READS);
    us = drv_ticks_since(t);
    log_printf(OMK_LOG_INFO, "dsp: emu: reset: ended after %u reads; never ending: %u (0 - not ended) after %u reads, %u us, "
               "then CTL %u, ON %u, +603404 %u", n1, n2, DSP_RESET_READS, us, ctl[0], ctl[(DSP_E_ON - DSP_E_CTL) >> 2],
               reg[0]);
    return n1 == 1 && n2 == 0 && ctl[0] == 0 && ctl[(DSP_E_ON - DSP_E_CTL) >> 2] == 1 && reg[0] == 15 ? 0 : -1;
}
#endif
