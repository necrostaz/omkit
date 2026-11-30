/* The DSP service's request to the image engine, as plain C: the block shared with the setter and the end callback, the
 * caller's record, the setter's check of the record, and the request's post, wait and answer. The waits and the clock
 * come from the caller, so the host test (tests/host/test_dspwork.c) runs the very code. The includer defines u32.
 *
 * Who runs what:
 * - the service (a task of CPU 0): dsp_post, dsp_wait, dsp_post_failed, dsp_outcome;
 * - the setter (the firmware's engine task on CPU 1, called as the job's set-up just before the engine starts):
 *   dsp_rec_check, then it writes the parameters and the program's address into the slot's window. The firmware starts
 *   the engine after the setter in every case, so a record that fails the check gets the safe program (a program that
 *   only stops), never no program;
 * - the end callback (the firmware calls it in an interrupt handler on the CPU that posted the job): dsp_answer.
 *
 * The shared block and the safe program live at a fixed address out of the arena (the driver's mailbox, uncached: the
 * three sides run on two CPUs whose data caches are not coherent). The setter takes both from constants in its code, not
 * from the record, so a record it cannot trust still leads to the safe program. The order of the writes carries the
 * meaning: the data first, then the number (started, done), as a one-way seqlock.
 *
 * One request at a time: a request is answered by the callback - a result of the engine's job, of the firmware's recovery
 * after the job's deadline, or of a refusal on the way. A request whose wait ran out is given up, not cancelled: the
 * engine may still run it, so its buffers and the setter stay, and no new request is posted before its answer
 * (dsp_busy). */
#ifndef OMK_DSPWORK_H
#define OMK_DSPWORK_H

#define DSP_REC_WORDS 19                    /* the caller's record of the firmware's post: 19 words, 76 bytes */
#define DSP_MAGIC 0x50534448u               /* "HDSP": the service's record */
#define DSP_PROG_ALIGN 64                   /* a program's rows are 64 bytes, at a 64-byte boundary */
#define DSP_WIN_MAX 0x1700u                 /* the part of the slot's window (the engine's local memory) the setter
                                               writes: the firmware's own set-ups write up to +0x16f0; the window's full
                                               size (8 KB) is not measured */
#define DSP_WIN_COPY 64                     /* words of the window the debug bench's callback copies back */

/* The record's words as the setter sees them: the firmware hands the setter the record from word 2 on */
enum {
    DSP_R_CALLBACK = 0,                     /* word 0: the end callback */
    DSP_R_CONTEXT = 1,                      /* word 1: its context - the shared block */
    DSP_R_MAGIC = 2,                        /* the setter's words from here (its rec[0] is word 2) */
    DSP_R_SEQ,                              /* the request's number */
    DSP_R_PROG,                             /* the program's rows */
    DSP_R_PAR,                              /* the parameters to copy into the window (arena; 0 bytes - none) */
    DSP_R_PAR_BYTES,                        /* their length, a multiple of 4 */
    DSP_R_PAR_LOCAL,                        /* where in the window, bytes, a multiple of 4 */
    DSP_R_CONST,                            /* the program's constants (the image's block past its rows) */
    DSP_R_CONST_BYTES,
    DSP_R_CONST_LOCAL,
    DSP_R_SLOT                              /* the engine's slot (the callback's copy of the result) */
};

/* Why the setter refused a record (the shared block's rejected; 0 - accepted) */
enum {
    DSP_REJ_NONE = 0,
    DSP_REJ_NOT_RUN = 1,                    /* the service's mark before a post: the setter has not run yet */
    DSP_REJ_MAGIC = 2,
    DSP_REJ_PROG = 3,                       /* the program out of the arena or not at a 64-byte boundary */
    DSP_REJ_PAR = 4,                        /* the parameters out of the arena or of the window, or not in words */
    DSP_REJ_SEQ = 5,                        /* not the request the service posted */
    DSP_REJ_CONST = 6                       /* the constants: as the parameters */
};

/* The firmware's results in the callback (observed in the firmware's code; see the service's notes) */
#define DSP_FW_DONE 0u                      /* the job ran to its end */
#define DSP_FW_TIMEOUT 0xa111u              /* the job's deadline passed: the firmware reset the slot */

typedef enum {
    DSP_OK = 0,                             /* the program ran to its end */
    DSP_REJECTED,                           /* the setter refused the record: the safe program ran */
    DSP_ENGINE_LATE,                        /* the engine's deadline passed, the firmware recovered the slot */
    DSP_FW_REFUSED,                         /* the firmware refused the post on the way (the result code says where) */
    DSP_GIVEN_UP                            /* no answer within the service's wait: the request is left pending */
} dsp_outcome_t;

typedef struct {
    volatile u32 rec[DSP_REC_WORDS];        /* the record the service posts (the firmware copies it) */
    volatile u32 posted;                    /* the service: the last request's number (0 - none yet) */
    volatile u32 done;                      /* the callback: the number it answered, written last */
    volatile u32 result;                    /* the callback: the firmware's result */
    volatile u32 t_post;                    /* the service: the clock (us) at the post */
    volatile u32 t_start;                   /* the setter: the clock at the set-up */
    volatile u32 t_done;                    /* the callback: the clock at the answer */
    volatile u32 started;                   /* the setter: the number it set up, written after rejected and t_start */
    volatile u32 rejected;                  /* the setter: DSP_REJ_* */
    volatile u32 ev;                        /* the service: the event the callback sets (an RTOS flag of CPU 0) */
    volatile u32 win_at;                    /* the debug bench: where in the window the callback copies from, bytes */
    volatile u32 win_n;                     /* ... and how many words (<= DSP_WIN_COPY) */
    volatile u32 win[DSP_WIN_COPY];
} dsp_shared_t;

typedef struct {
    void (*wait_done)(void *ctx, u32 ms);   /* the wait on the callback's event, at most ms, the event cleared */
    u32 (*since)(void *ctx);                /* us since the post */
    void *ctx;
} dsp_env_t;

/* 1 - the last request has no answer yet (one under way, or one given up) */
static inline int dsp_busy(const dsp_shared_t *s)
{
    return s->done != s->posted;
}

/* The service: a new request's number (never 0), or 0 - the last one has no answer yet: nothing posted. The record's
 * words 2 and on are the caller's; this sets its number and the setter's marks. */
static inline u32 dsp_post(dsp_shared_t *s, u32 now_us)
{
    u32 seq;

    if (dsp_busy(s))
        return 0;
    seq = s->posted + 1;
    if (seq == 0)                           /* 0 means "none": the sequence skips it when it wraps */
        seq = 1;
    s->rec[DSP_R_SEQ] = seq;
    s->rejected = DSP_REJ_NOT_RUN;
    s->started = 0;
    s->result = 0;
    s->t_post = now_us;
    s->posted = seq;                        /* last: the request exists from here */
    return seq;
}

/* The service: the firmware refused the post itself (its return code): no answer will come, the request is closed */
static inline void dsp_post_failed(dsp_shared_t *s, u32 code)
{
    s->result = code;
    s->done = s->posted;
}

/* The callback: the answer to the posted request. The callback does not know the number: there is only one request at a
 * time, so it is the posted one. */
static inline void dsp_answer(dsp_shared_t *s, u32 result, u32 now_us)
{
    s->result = result;
    s->t_done = now_us;
    s->done = s->posted;                    /* last */
}

/* The service: wait for the answer to request seq, slice_ms a wait, at most give_up_us; 1 - answered, 0 - given up
 * (the request stays pending: dsp_busy until its answer). An event left set by an older answer is told by the number. */
static inline int dsp_wait(const dsp_shared_t *s, u32 seq, const dsp_env_t *e, u32 slice_ms, u32 give_up_us)
{
    for (;;) {
        if (s->done == seq)
            return 1;
        if (e->since(e->ctx) >= give_up_us)
            return 0;
        e->wait_done(e->ctx, slice_ms);
    }
}

/* The service's callers are tasks of one CPU (core's bench over USB, the optics worker): one at a time. The check that
 * the service is free and its claim are one step under the caller's lock (the driver's drv_lock), so that a task switch
 * between them cannot let two callers fill one record or change the setter's word together; the claim is given back
 * by its holder. 1 - claimed, 0 - another caller holds it (nothing changed) */
static inline int dsp_claim(volatile u32 *claimed)
{
    if (*claimed)
        return 0;
    *claimed = 1;
    return 1;
}

static inline void dsp_release(volatile u32 *claimed)
{
    *claimed = 0;
}

/* The service: what an answered request means */
static inline dsp_outcome_t dsp_outcome(const dsp_shared_t *s)
{
    if (s->result == DSP_FW_TIMEOUT)
        return DSP_ENGINE_LATE;
    if (s->result != DSP_FW_DONE)
        return DSP_FW_REFUSED;
    if (s->rejected != DSP_REJ_NONE)
        return DSP_REJECTED;
    return DSP_OK;
}

/* One block for the window: src in the arena [lo, hi), n bytes to the window's offset off; all in words, inside the
 * window's part DSP_WIN_MAX. n = 0 - nothing to copy, always good */
static inline int dsp_block_ok(u32 src, u32 n, u32 off, u32 lo, u32 hi)
{
    if (!n)
        return 1;
    if ((n | src | off) & 3)
        return 0;
    if (off > DSP_WIN_MAX || n > DSP_WIN_MAX - off)
        return 0;
    return src >= lo && src < hi && hi - src >= n;
}

/* The setter: check the record (r - its words as the setter sees them, word 2 first) against the arena [lo, hi) and the
 * posted number. DSP_REJ_NONE - copy the blocks into the window and start the program at r[DSP_R_PROG - 2]; otherwise
 * start the safe program. Reads only the record; no calls. */
static inline u32 dsp_rec_check(const volatile u32 *r, u32 posted, u32 lo, u32 hi)
{
#define DSP_RW(i) (r[(i) - DSP_R_MAGIC])
    u32 prog = DSP_RW(DSP_R_PROG);

    if (DSP_RW(DSP_R_MAGIC) != DSP_MAGIC)
        return DSP_REJ_MAGIC;
    if (DSP_RW(DSP_R_SEQ) != posted || posted == 0)
        return DSP_REJ_SEQ;
    if (prog < lo || prog >= hi || (prog & (DSP_PROG_ALIGN - 1)))
        return DSP_REJ_PROG;
    if (!dsp_block_ok(DSP_RW(DSP_R_PAR), DSP_RW(DSP_R_PAR_BYTES), DSP_RW(DSP_R_PAR_LOCAL), lo, hi))
        return DSP_REJ_PAR;
    if (!dsp_block_ok(DSP_RW(DSP_R_CONST), DSP_RW(DSP_R_CONST_BYTES), DSP_RW(DSP_R_CONST_LOCAL), lo, hi))
        return DSP_REJ_CONST;
    return DSP_REJ_NONE;
#undef DSP_RW
}

#endif
