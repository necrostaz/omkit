/* The lease of the firmware's image work heap for the phase `raw` (both build kinds; fxraw.c takes and gives it, a debug
 * build's lease probe B1 in fxprobe.c too): a block of the heap of mode 1 taken by the heap's own entry (0x604132e0,
 * flags FX_LEASE_FLAGS: the top end, no wait) and given back by its return (0x604132fa). Only when the allocator is in
 * mode 1 with its reserve and no refusal, the heap object is the one known, the heap keeps the route's reserve after it
 * (fxlease.h fx_reserve: its own buffers and the playback's take theirs with a wait, holding the heap's lock 513, which the
 * return needs too) and neither the lock 513 nor the heap's lock is held (read up to 3 times, 1 ms apart): a holder that
 * waits for memory would hold the lease's call for good.
 *
 * What is read (firmware code): u16 0xa263fbd4 the allocator's mode (1 - the ART kind, 2 - plain; 0x604131dc),
 * 0xa263fbd6 its copy, u16 0xa263fbd8 its flags (bit 0 the PRIM reserve taken, bit 1 allocations refused; 0x60413448,
 * 0x604133e6); the heap object of mode 1 (0x6057d4a8: 0xa263fbdc; fxlease.h has its layout). All on CPU 0, the job's
 * task. A debug build leaves crumbs (drv_probe_crumb) at the call and its return: phases 3 to 5 of the caller's kind */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "fxlease.h"

#define ALLOC_MODE 0xa263fbd4u              /* u16 the mode, u16 its copy */
#define ALLOC_FLAGS 0xa263fbd8u             /* u16 the flags */
#define HEAP_ART 0xa263fbdcu                /* the heap of mode 1 */
#define LOCK_513 0xa264050eu                /* u8, bit 0: the allocator's lock 513 (0x60413e0d, not recursive) */
#define LOCK_HEAP 0xa264050fu               /* u8, bit 7: the lock of the heap of mode 1 (0x380) */
#define HEAP_BASE 0xc9dd6200u               /* the heap of mode 1 as a read-only probe saw it on the camera: base, block, blocks */
#define HEAP_BLOCKS 4096u

static const char *const lease_why[FX_L_COUNT + 1] = {"", "not the JPEG's job of a plain still", "the allocator not in "
    "mode 1 with its reserve", "not the heap known", "the heap would keep less than the effects' reserve", "the heap's "
    "lock held", "refused (no room)", "an address out of the heap", "the free blocks not back as before"};

u32 drv_fw_iw_alloc(u32 len, u32 flags, const char *name, u32 tag);   /* thunks.s: 0x604132e0 */
void drv_fw_iw_free(u32 addr);              /* thunks.s: 0x604132fa */

#ifdef OMK_DEBUG
static void crumb(u32 kind, u32 phase, u32 job, const u8 *h)
{
    volatile u32 *c = drv_probe_crumb();

    c[1] = kind << 28 | phase << 24 | (job & 0xffffff);
    c[2] = drv_ticks();
    c[3] = (u32)h;
}
#define LEASE_CRUMB(kind, phase, job, h) crumb(kind, phase, job, h)
#else
#define LEASE_CRUMB(kind, phase, job, h) ((void)(kind), (void)(job), (void)(h))
#endif

static u32 rd(u32 a)
{
    return *(const volatile u32 *)a;
}

static u32 free_blocks(void)
{
    return rd(HEAP_ART + 4 * FX_HEAP_FREE) & 0xffff;
}

/* The lease of `bytes` (the job's task, CPU 0): the checks before the call, the call, the address checked against the
 * heap. l: [1] the address, [2] the free blocks before, [3] with the lease, [5] the call's us, [7] the allocator's mode,
 * the last allocation's mode and its flags (a byte each, low first); the result FX_L_OK (l[1] the lease, to give back)
 * or why not (l[1] 0 - nothing to give back, but FX_L_ADDRESS: the heap's answer, given back by the caller all the same) */
static u32 lease_take(u32 *l, u32 bytes, u32 plain, u32 kind, u32 job, const u8 *h)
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
    if ((mode & 0xffff) != 1 || (flags & 2) || ((flags & 1) ? (mode >> 16) != 1 : l[2] != HEAP_BLOCKS))
        return FX_L_ALLOC;
    if (hp[0] != HEAP_BASE || hp[2] != FX_HEAP_BLOCK || (hp[FX_HEAP_BLOCKS] & 0xffff) != HEAP_BLOCKS)
        return FX_L_HEAP;
    if (l[2] < n || l[2] - n < fx_reserve(plain))
        return FX_L_RESERVE;
    for (i = 0; (*(const volatile u8 *)LOCK_513 & 1) || (*(const volatile u8 *)LOCK_HEAP & 0x80); i++) {
        if (i == 3)
            return FX_L_LOCK;
        drv_sleep(1);
    }
    LEASE_CRUMB(kind, 3, job, h);
    t = drv_ticks();
    addr = drv_fw_iw_alloc(bytes, FX_LEASE_FLAGS, name, FX_LEASE_TAG);
    l[5] = drv_ticks_since(t);
    l[1] = addr;
    l[3] = free_blocks();
    if (!addr)
        return FX_L_REFUSED;
    LEASE_CRUMB(kind, 4, job, h);
    return fx_lease_ok(hp, addr, bytes) ? FX_L_OK : FX_L_ADDRESS;
}

/* The lease back (the job's task, CPU 0; H3: any CPU). w: [0] free after, [1] the call's us */
void drv_fx_lease_give(u32 addr, u32 kind, u32 job, const u8 *h, u32 *w)
{
    u32 t = drv_ticks();

    drv_fw_iw_free(addr);
    w[1] = drv_ticks_since(t);
    w[0] = free_blocks();
    LEASE_CRUMB(kind, 5, job, h);
}

/* 0 - leased (*addr), else why not (FX_L_*, the text by drv_fx_lease_why); plain: the still's route is the plain one
 * (its reserve, fx_reserve); kind: the crumbs' (phases 3 to 5); w: [0] free before, [1] with it, [2] the call's us, [3]
 * the allocator's mode, the last allocation's mode and its flags (a byte each) */
u32 drv_fx_lease_take(u32 bytes, u32 plain, u32 kind, u32 job, const u8 *h, u32 *addr, u32 *w)
{
    u32 l[8], why, g[2];

    l[1] = l[2] = l[3] = l[5] = l[7] = 0;   /* (set one by one: an initializer would be a call of memset) */
    why = lease_take(l, bytes, plain, kind, job, h);
    w[0] = l[2];
    w[1] = l[3];
    w[2] = l[5];
    w[3] = l[7];
    if (why == FX_L_ADDRESS && l[1])        /* not where the heap's blocks are: back at once */
        drv_fx_lease_give(l[1], kind, job, h, g);
    *addr = why ? 0 : l[1];
    return why;
}

const char *drv_fx_lease_why(u32 why)
{
    return why <= FX_L_COUNT ? lease_why[why] : "?";
}

u32 drv_fx_heap_free(void)
{
    return free_blocks();
}

/* The heap of mode 1 as known (its object's base, its blocks of FX_HEAP_BLOCK): [lo, hi) */
void drv_fx_heap_span(u32 *lo, u32 *hi)
{
    *lo = HEAP_BASE;
    *hi = HEAP_BASE + HEAP_BLOCKS * FX_HEAP_BLOCK;
}
