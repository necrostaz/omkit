/* The lease of the firmware's image work heap for the phase `raw` (fxlease.c, both build kinds): firmware 1.100's numbers
 * of the heap and the checks of a lease. Plain C, no firmware address or call: the host test (tests/host/test_fxprobe.c)
 * runs the very code. The includer defines u32 (omk_types.h).
 *
 * The heap (firmware code): the block heap object (constructor 0x60410ab9) holds +0 its base, +4 its last block's
 * address, +8 the block's size, +12 its class, u16 +16 its blocks, u16 +80 the blocks free; at +20 a sentinel node of its
 * list of nodes. The objects of the allocator's modes 1 and 2 lie 84 bytes apart (0xa263fbdc, 0xa263fc30). */
#ifndef OMK_FXLEASE_H
#define OMK_FXLEASE_H

#define FX_HEAP_WORDS 21                    /* a heap object's words, +0..+83 */
#define FX_HEAP_BLOCKS 4                    /* word 4: u16 +16 the blocks */
#define FX_HEAP_FREE 20                     /* word 20: u16 +80 the blocks free */

/* The image work heap of mode 1: blocks of FX_HEAP_BLOCK bytes. After a lease the heap must keep what the still's own
 * buffers and the playback take later with a wait without a deadline - and they wait holding the heap's lock, which our
 * lease's return needs too: a lease that leaves less could stop the camera for good. The mask route: the mask's plane
 * (373 blocks) and the developed picture (560) - measured on the camera, the free blocks at the step before the mask's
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

/* The blocks the heap must keep after a lease: the still's route plain (1, omk_fx.h FX_ROUTE_PLAIN) or the mask's (0).
 * The planner takes it through fx_have.reserve, the lease checks it again before its call */
static inline u32 fx_reserve(u32 plain)
{
    return plain ? FX_RESERVE_PLAIN : FX_RESERVE_BLOCKS;
}

/* 1 - [a, a + len) is the CPU's DRAM in one alias (0x6... through the cache, 0xa... past it), words aligned: the only
 * memory read through a pointer the firmware gave */
static inline int fx_dram(u32 a, u32 len)
{
    u32 e = a + len - 1;

    if ((a & 3) || !len || e < a)
        return 0;
    return (a >= 0x60000000u && e < 0x70000000u) || (a >= 0xa0000000u && e < 0xb0000000u);
}

/* The lease: a block of the heap of mode 1 taken with the flags FX_LEASE_FLAGS (bit 0 - from the top end of the free run,
 * so the job's own buffers stay where they were; bit 1 - no wait: 0 when it does not fit). Its address checked against
 * the heap object's words h (FX_HEAP_WORDS: +0 the base, +4 the last block, +8 the block, u16 +16 the blocks): inside the
 * blocks, on a block's start, 128-aligned. The blocks a lease of len bytes takes: whole blocks */
#define FX_LEASE_FLAGS 3u
#define FX_LEASE_MAX (8u << 20)             /* a debug build's lease probe B1 (fxprobe.c) at most */
#define FX_LEASE_TAG 0x314b4d4fu            /* "OMK1": the owner's tag the heap's node keeps (+56) */
static inline u32 fx_lease_blocks(u32 len, u32 block)
{
    return block ? (len + block - 1) / block : 0;
}

static inline int fx_lease_ok(const u32 *h, u32 addr, u32 len)
{
    u32 base = h[0], block = h[2], blocks = h[FX_HEAP_BLOCKS] & 0xffff, n = fx_lease_blocks(len, block);

    return block && n && n <= blocks && addr >= base && !((addr - base) % block) && !(addr & 127) &&
           (addr - base) / block + n <= blocks && addr <= h[1];
}

/* Why a lease was not taken (fxlease.c; drv_fx_lease_why words it): the job (the lease probe's own check), the
 * allocator's mode, the heap object, the reserve, a lock held, the heap's refusal, an address out of the heap, the free
 * blocks not back (the probe's own check) */
enum { FX_L_OK, FX_L_JOB, FX_L_ALLOC, FX_L_HEAP, FX_L_RESERVE, FX_L_LOCK, FX_L_REFUSED, FX_L_ADDRESS, FX_L_COUNT };

/* fxlease.c (the job's task, CPU 0; the return also H3's, any CPU): the lease taken - 0 (*addr), or FX_L_*; plain - the
 * still's route is the plain one (fx_reserve); kind, job, h - a debug build's crumbs; w: [0] the heap's free blocks
 * before, [1] with the lease, [2] the call's us, [3] the allocator's mode, its last allocation's mode, its flags (a byte
 * each). Its return: w [0] the free blocks after, [1] the call's us. drv_fx_lease_why - FX_L_* in words; the heap's
 * free blocks now; the heap's span [lo, hi) */
u32 drv_fx_lease_take(u32 bytes, u32 plain, u32 kind, u32 job, const u8 *h, u32 *addr, u32 *w);
void drv_fx_lease_give(u32 addr, u32 kind, u32 job, const u8 *h, u32 *w);
const char *drv_fx_lease_why(u32 why);
u32 drv_fx_heap_free(void);
void drv_fx_heap_span(u32 *lo, u32 *hi);

#endif
