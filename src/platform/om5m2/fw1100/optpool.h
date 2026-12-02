/* The optics pool (opticsdrv.c), as plain C: one block of the arena for two users that never work on one still - the CPU
 * layer's work buffer (Bloom and Halation, read and written through CPU 0's cache by the worker) and the lens's
 * containers (the image engine's programs, read past the cache by the worker and by the engine). A still with a lens
 * gets no Bloom and Halation, one without a lens gets no engine work, so the pool holds one of them at a time: the arena
 * has no room for both next to the grain's tile slot (the camera: 0.83 + 1.26 MB). The host test
 * (tests/host/test_optpool.c) runs this very code.
 *
 * The words, all under the driver's lock of CPU 0 (the core task, the listing hook W and the worker all run there):
 *   on      1 - the pool serves the lens too; 0 - the layer's buffer alone (no lens on the card): every check passes,
 *           as before the pool;
 *   holds   what it holds now: OPOOL_LAYER, OPOOL_LENS, or OPOOL_NONE while the core task gives it to the other user
 *           (no job gets either then);
 *   last    what it held before it was given up (what is in it: the containers stay until written over);
 *   users   the worker's: 1 while a job's work uses what the pool holds.
 * The core task gives what it holds up (opool_release: from then on no job is listed with it and the worker takes it
 * for no job), waits until no job listed with it is left and the worker is off it - and, for the lens, until no
 * request of the engine is pending (a request given up may still read its program) - then writes the pool (the
 * containers) and gives it to the other user (opool_give). Giving it back to the user it was taken from before
 * anything was written is the same call. */
#ifndef OMK_OPTPOOL_H
#define OMK_OPTPOOL_H

enum { OPOOL_NONE, OPOOL_LAYER, OPOOL_LENS };
enum { OPOOL_FREE, OPOOL_BUSY, OPOOL_ENGINE };  /* opool_release's answer */

typedef struct {
    u32 on, holds, last, users;
} opool_t;

/* The listing and the worker: may a job use `need` now (OPOOL_NONE - a job that uses neither) */
static inline int opool_can(const volatile opool_t *p, u32 need)
{
    return !p->on || need == OPOOL_NONE || p->holds == need;
}

/* The worker, under the lock, before a job's work: 1 - taken (opool_drop after the work), 0 - the pool does not hold
 * what the job needs (the job goes without its step) */
static inline int opool_take(volatile opool_t *p, u32 need)
{
    if (!opool_can(p, need))
        return 0;
    if (p->on && need != OPOOL_NONE)
        p->users++;
    return 1;
}

static inline void opool_drop(volatile opool_t *p, u32 need)
{
    if (p->on && need != OPOOL_NONE && p->users)
        p->users--;
}

/* The core task, under the lock: what the pool holds given up (no job gets it from now on). listed - jobs listed with
 * it and not ended yet (the caller counts them, or 0 to wait no more for them); engine - a request of the engine
 * pending (for the lens: its programs may still be read). OPOOL_FREE - nobody uses it: the caller may write it;
 * OPOOL_BUSY, OPOOL_ENGINE - ask again later (it stays given up). *was - what it held before it was given up */
static inline u32 opool_release(volatile opool_t *p, u32 listed, u32 engine, u32 *was)
{
    if (p->holds != OPOOL_NONE) {
        p->last = p->holds;
        p->holds = OPOOL_NONE;
    }
    *was = p->last;
    if (p->users || listed)
        return OPOOL_BUSY;
    return p->last == OPOOL_LENS && engine ? OPOOL_ENGINE : OPOOL_FREE;
}

/* The core task, under the lock: the pool holds `what` from now on */
static inline void opool_give(volatile opool_t *p, u32 what)
{
    p->holds = what;
    p->last = what;
}

#endif
