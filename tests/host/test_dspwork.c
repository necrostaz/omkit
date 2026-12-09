/* Host test of the DSP service's request (src/platform/om5m2/fw1100/dspwork.h, the code the service, the setter and the
 * end callback run): a callback of the test answers after a number of the service's waits, a clock moves by the wait's
 * length. Cases: an answer; an answer before the first wait; an event left set with no answer; the firmware's refusal of
 * the post; a request given up (no new one until its late answer, then one again); the engine's deadline; the setter's
 * refusal; the sequence's wrap; the setter's check of the record (magic, number, program, parameters, the arena's
 * bounds). Prints "ok", or what failed. */
#include <stdio.h>
#include "omk_types.h"
#include "dspwork.h"

#define SLICE_MS 10
#define GIVE_UP_US 1000000
#define LO 0xa3470000u
#define HI 0xa375f700u
#define W1LO 0xa16a5000u
#define W1HI 0xa19e0000u

static const u32 AREA[2 * DSP_AREAS] = {LO, HI, W1LO, W1HI};

static int failed;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        failed = 1;
    }
}

typedef struct {
    dsp_shared_t *s;
    u32 now_us;                             /* the clock since the post */
    u32 waits;                              /* the service's waits so far */
    u32 answer_at;                          /* the callback answers at this wait (0 - never) */
    u32 result;                             /* ... with this result */
    u32 reject;                             /* the setter's verdict (DSP_REJ_*) */
} sim_t;

static void sim_wait(void *x, u32 ms)
{
    sim_t *m = x;

    m->now_us += ms * 1000;
    m->waits++;
    if (m->answer_at && m->waits == m->answer_at) {
        m->s->rejected = m->reject;
        m->s->started = m->s->posted;
        dsp_answer(m->s, m->result, m->now_us);
    }
}

static u32 sim_since(void *x)
{
    return ((sim_t *)x)->now_us;
}

static int run(sim_t *m, dsp_shared_t *s, u32 *seq)
{
    dsp_env_t e = {sim_wait, sim_since, m};

    m->s = s;
    *seq = dsp_post(s, 0);
    if (!*seq)
        return -1;
    return dsp_wait(s, *seq, &e, SLICE_MS, GIVE_UP_US);
}

/* A holder of the service that gives it back after `left` naps */
typedef struct {
    volatile u32 claimed;
    u32 left, naps;
} holder_t;

static int hold_try(void *x)
{
    return dsp_claim(&((holder_t *)x)->claimed);
}

static void hold_nap(void *x)
{
    holder_t *hd = x;

    hd->naps++;
    if (hd->left && !--hd->left)
        dsp_release(&hd->claimed);
}

static void rec_set(volatile u32 *r, u32 seq, u32 prog, u32 par, u32 n)
{
    r[DSP_R_MAGIC] = DSP_MAGIC;
    r[DSP_R_SEQ] = seq;
    r[DSP_R_PROG] = prog;
    r[DSP_R_PAR] = par;
    r[DSP_R_PAR_BYTES] = n;
    r[DSP_R_PAR_LOCAL] = 0;
    r[DSP_R_CONST] = 0;
    r[DSP_R_CONST_BYTES] = 0;
    r[DSP_R_CONST_LOCAL] = 0;
}

int main(void)
{
    static dsp_shared_t s;
    sim_t m;
    u32 seq, t;
    int w;
    const volatile u32 *r = &s.rec[DSP_R_MAGIC];   /* the record as the setter sees it */

    check(!dsp_busy(&s), "free at first");

    /* an answer at the third wait */
    m = (sim_t){0};
    m.answer_at = 3;
    w = run(&m, &s, &seq);
    check(w == 1 && seq == 1 && m.waits == 3 && !dsp_busy(&s) && dsp_outcome(&s) == DSP_OK, "an answer at the 3rd wait");
    check(s.rejected == DSP_REJ_NONE && s.started == seq && s.t_done == 30000, "the setter's marks and the time");

    /* the answer came before the wait: no wait at all */
    seq = dsp_post(&s, 0);
    check(seq == 2 && s.rejected == DSP_REJ_NOT_RUN && s.started == 0 && s.rec[DSP_R_SEQ] == 2, "a post: the marks reset");
    dsp_answer(&s, DSP_FW_DONE, 5);
    m = (sim_t){0};
    {
        dsp_env_t e = {sim_wait, sim_since, &m};
        check(dsp_wait(&s, seq, &e, SLICE_MS, GIVE_UP_US) == 1 && m.waits == 0, "answered before the wait: no wait");
    }

    /* an event left set: the wait wakes, done holds the older number, the wait goes on */
    m = (sim_t){0};
    m.answer_at = 5;
    w = run(&m, &s, &seq);
    check(w == 1 && m.waits == 5, "an older number in done: not taken");

    /* the firmware refused the post: closed at once with its code */
    seq = dsp_post(&s, 0);
    dsp_post_failed(&s, 0xa100);
    check(!dsp_busy(&s) && dsp_outcome(&s) == DSP_FW_REFUSED && s.result == 0xa100, "a refused post: closed");

    /* no answer: given up at 1 s (100 waits), not before */
    m = (sim_t){0};
    w = run(&m, &s, &seq);
    check(w == 0 && m.waits == GIVE_UP_US / 1000 / SLICE_MS && dsp_busy(&s), "never answered: given up at the limit");
    t = s.posted;
    check(dsp_post(&s, 0) == 0 && s.posted == t && s.rec[DSP_R_SEQ] == t, "given up: no new request, the record kept");
    /* the late answer frees the service */
    dsp_answer(&s, DSP_FW_DONE, 7);
    check(!dsp_busy(&s), "the late answer: free");
    m = (sim_t){0};
    m.answer_at = 1;
    w = run(&m, &s, &seq);
    check(w == 1 && seq == t + 1, "after the late answer: a new request");

    /* the engine's deadline: the firmware recovered the slot */
    m = (sim_t){0};
    m.answer_at = 10;
    m.result = DSP_FW_TIMEOUT;
    w = run(&m, &s, &seq);
    check(w == 1 && dsp_outcome(&s) == DSP_ENGINE_LATE, "the engine's deadline");

    /* the setter refused the record: the safe program ran to its end */
    m = (sim_t){0};
    m.answer_at = 1;
    m.reject = DSP_REJ_PROG;
    w = run(&m, &s, &seq);
    check(w == 1 && dsp_outcome(&s) == DSP_REJECTED, "the setter's refusal");

    /* the sequence wraps past 0 */
    s.posted = s.done = 0xffffffffu;
    check(dsp_post(&s, 0) == 1 && s.posted == 1 && dsp_busy(&s), "the sequence skips 0");
    dsp_answer(&s, DSP_FW_DONE, 0);

    /* the setter's check */
    seq = dsp_post(&s, 0);
    rec_set(s.rec, seq, LO + 0x1000, LO + 0x2000, 0x100);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "check: a good record");
    rec_set(s.rec, seq, LO + 0x1000, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "check: no parameters");
    s.rec[DSP_R_MAGIC] = 0;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_MAGIC, "check: the magic");
    rec_set(s.rec, seq + 1, LO + 0x1000, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_SEQ, "check: another number");
    rec_set(s.rec, 0, LO + 0x1000, 0, 0);
    check(dsp_rec_check(r, 0, AREA, 1) == DSP_REJ_SEQ, "check: nothing posted");
    rec_set(s.rec, seq, LO + 0x1020, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PROG, "check: a program off the 64-byte boundary");
    rec_set(s.rec, seq, LO - 0x40, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PROG, "check: a program below the arena");
    rec_set(s.rec, seq, HI, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PROG, "check: a program at the arena's end");
    rec_set(s.rec, seq, LO, LO, DSP_WIN_MAX + 4);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: parameters longer than the window");
    rec_set(s.rec, seq, LO, LO, 6);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: parameters not in words");
    rec_set(s.rec, seq, LO, LO + 2, 8);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: parameters off a word");
    rec_set(s.rec, seq, LO, HI - 8, 16);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: parameters past the arena's end");
    rec_set(s.rec, seq, LO, HI - 16, 16);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "check: parameters to the arena's very end");
    rec_set(s.rec, seq, LO, LO, 16);
    s.rec[DSP_R_PAR_LOCAL] = DSP_WIN_MAX - 16;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "check: parameters to the window's end");
    s.rec[DSP_R_PAR_LOCAL] = DSP_WIN_MAX - 12;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: parameters past the window's end");
    s.rec[DSP_R_PAR_LOCAL] = 0xfffffff0u;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: a window offset that wraps");
    s.rec[DSP_R_PAR_LOCAL] = 2;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "check: a window offset off a word");
    rec_set(s.rec, seq, LO, 0, 0);
    s.rec[DSP_R_CONST] = LO + 0x40;
    s.rec[DSP_R_CONST_BYTES] = 0x100;
    s.rec[DSP_R_CONST_LOCAL] = 0x1000;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "check: constants");
    s.rec[DSP_R_CONST] = HI;
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_CONST, "check: constants out of the arena");
    /* W1, the second area: refused while the setter takes the arena alone, taken with it; a block across the areas'
     * gap or past W1's end refused either way */
    rec_set(s.rec, seq, W1LO + 0x1000, W1LO + 0x2000, 0x100);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PROG, "W1: a program there refused with the arena alone");
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_NONE, "W1: program and parameters there taken with it");
    rec_set(s.rec, seq, LO + 0x1000, W1LO + 0x2000, 0x100);
    check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_PAR, "W1: parameters there refused with the arena alone");
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_NONE, "W1: a program in the arena, parameters in W1");
    rec_set(s.rec, seq, W1HI - 0x40, W1HI - 8, 16);
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_PAR, "W1: parameters past its end");
    rec_set(s.rec, seq, W1HI, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_PROG, "W1: a program at its end");
    rec_set(s.rec, seq, W1LO - 0x40, 0, 0);
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_PROG, "W1: a program below it");
    rec_set(s.rec, seq, LO, 0, 0);
    s.rec[DSP_R_CONST] = W1HI - 0x80;
    s.rec[DSP_R_CONST_BYTES] = 0x100;
    s.rec[DSP_R_CONST_LOCAL] = 0x1000;
    check(dsp_rec_check(r, s.posted, AREA, 2) == DSP_REJ_CONST, "W1: constants past its end");
    dsp_answer(&s, DSP_FW_DONE, 0);

    /* one caller at a time (the driver claims under drv_lock): a second claim is refused and changes nothing; given
     * back, the service can be claimed again */
    {
        volatile u32 claimed = 0;

        check(dsp_claim(&claimed) && claimed == 1, "a claim: taken");
        check(!dsp_claim(&claimed) && claimed == 1, "a second claim: refused, the first one's kept");
        dsp_release(&claimed);
        check(!claimed && dsp_claim(&claimed), "given back: taken again");
        /* a request given up under the claim: the next caller (another task) claims the service, but its post is
         * refused and the request, its number and its record stay as they were - busy until the late answer */
        dsp_release(&claimed);
        m = (sim_t){0};
        w = run(&m, &s, &seq);
        t = s.posted;
        check(w == 0 && dsp_busy(&s), "a request given up");
        check(dsp_claim(&claimed), "given up: the service can be claimed");
        check(dsp_post(&s, 0) == 0 && dsp_busy(&s) && s.posted == t && s.done != t && s.rec[DSP_R_SEQ] == t,
              "given up: the next post refused, still busy, the number and the record kept");
        dsp_release(&claimed);
        dsp_answer(&s, DSP_FW_DONE, 0);
        check(!dsp_busy(&s), "its late answer: free");
    }

    /* the claim with a wait (a request while the setter is put back before a sleep or the power-off): claimed at once
     * when free, after the holder's end when it ends within the naps, refused when it holds longer */
    {
        holder_t hd;
        u32 waited;

        hd = (holder_t){0, 0, 0};
        check(dsp_claim_wait(hold_try, hold_nap, &hd, 60, &waited) && !waited && hd.claimed, "claim, waited: free at once");
        hd = (holder_t){1, 50, 0};
        check(dsp_claim_wait(hold_try, hold_nap, &hd, 60, &waited) && waited == 50 && hd.claimed == 1,
              "claim, waited: after the holder's 50 ms");
        hd = (holder_t){1, 60, 0};
        check(dsp_claim_wait(hold_try, hold_nap, &hd, 60, &waited) && waited == 60, "claim, waited: the last nap");
        hd = (holder_t){1, 1000, 0};
        check(!dsp_claim_wait(hold_try, hold_nap, &hd, 60, &waited) && waited == 60 && hd.naps == 60 && hd.claimed == 1,
              "claim, waited: refused after 60 naps, the holder's claim kept");
    }

    /* the record's flags: the reset known, another bit refused; the post clears the setter's reset marks */
    {
        seq = dsp_post(&s, 0);
        rec_set(s.rec, seq, LO, 0, 0);
        s.rec[DSP_R_FLAGS] = DSP_F_RESET;
        check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_NONE, "flags: the reset accepted");
        s.rec[DSP_R_FLAGS] = 2;
        check(dsp_rec_check(r, s.posted, AREA, 1) == DSP_REJ_FLAGS, "flags: an unknown bit refused");
        s.rec[DSP_R_FLAGS] = 0;
        dsp_answer(&s, DSP_FW_DONE, 0);
        s.reset = 7;
        s.reset_us = 9;
        seq = dsp_post(&s, 0);
        check(seq && s.reset == 0 && s.reset_us == 0, "a post: the reset marks cleared");
        dsp_answer(&s, DSP_FW_DONE, 0);
        check(DSP_R_FLAGS - DSP_R_MAGIC < 17 && DSP_R_FLAGS < DSP_REC_WORDS, "flags: a word the firmware hands the setter");
    }

    /* the slot's reset: ctl as E + 0x800000 (words +0, +4, +8, +0x40), reg as E + 0x603404 */
    {
        static volatile u32 ctl[17], reg[1];

        ctl[0] = 9;
        ctl[1] = 1;
        ctl[2] = DSP_RESET_ENDED;           /* ended at the first read */
        ctl[16] = 5;
        check(dsp_slot_reset(ctl, reg, DSP_RESET_READS) == 1, "reset: ended at the first status read");
        check(ctl[0] == 0 && ctl[1] == 0 && ctl[16] == 1 && reg[0] == 15, "reset: GO 0, then the start's step 3 again");
        ctl[2] = ~DSP_RESET_ENDED;          /* never ends: the other bits set */
        ctl[1] = 1;
        ctl[16] = 0;
        reg[0] = 0;
        check(dsp_slot_reset(ctl, reg, 1000) == 0, "reset: not ended within the bound - 0");
        check(ctl[0] == 0 && ctl[1] == 0 && ctl[16] == 1 && reg[0] == 15,
              "reset not ended: the start's step 3 written all the same");
        check(dsp_slot_reset(ctl, reg, 0) == 0, "reset: a bound of 0 reads - not ended");
        check((DSP_E_GO - DSP_E_CTL) >> 2 == 1 && (DSP_E_STATUS - DSP_E_CTL) >> 2 == 2 &&
              (DSP_E_ON - DSP_E_CTL) >> 2 == 16, "reset: the registers' places");
    }

    if (!failed)
        printf("ok\n");
    return failed;
}
