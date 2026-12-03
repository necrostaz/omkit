/* The read-only probes of a still's memory and RAW for the effects' pipeline (a debug build's; fxprobe.c): the image
 * work heap the still job takes its buffers from (its allocator's state, its heap object, its list of nodes) and the
 * developments' input descriptor, at the steps of a job and in the core loop. Plain C, no firmware address or call: the
 * host test (tests/host/test_fxprobe.c) runs the very code. The includer defines u32 and u16 (omk_types.h).
 *
 * The heap (firmware code): the block heap object (constructor 0x60410ab9) holds +0 its base, +4 its last block's
 * address, +8 the block's size, +12 its class, u16 +16 its blocks, u16 +80 the blocks free; at +20 a sentinel node of its
 * list of nodes. A node (60 bytes from the firmware's malloc, 0x60410d44) links +8 to the next and +12 to the one before;
 * the allocator's search (0x60410f5c) walks +8 from the sentinel and takes a node with u16 +32 = 0 and u16 +30 >= the
 * blocks asked - so +32 0 reads as "free" and +30 as the node's blocks (inferred, not seen on the camera: what the
 * probe is for). The objects of the allocator's modes 1 and 2 lie 84 bytes apart (0xa263fbdc, 0xa263fc30). */
#ifndef OMK_FXPROBE_H
#define OMK_FXPROBE_H

#define FX_HEAP_WORDS 21                    /* a heap object's words, +0..+83 */
#define FX_HEAP_BLOCKS 4                    /* word 4: u16 +16 the blocks */
#define FX_HEAP_FREE 20                     /* word 20: u16 +80 the blocks free */
#define FX_LIST 20                          /* the sentinel node: heap + 20 */
#define FX_NEXT 8                           /* a node's link to the next */
#define FX_NODE_WORDS 9                     /* a node's words taken, +0..+35 */
#define FX_NODE_REC (FX_NODE_WORDS + 1)     /* in a record: the node's address, then its words */
#define FX_NODES 16                         /* nodes a record holds at most */

enum { FX_END_SENTINEL, FX_END_NULL, FX_END_BAD, FX_END_LIMIT };

/* 1 - [a, a + len) is the CPU's DRAM in one alias (0x6... through the cache, 0xa... past it), words aligned: the only
 * memory a walk reads */
static inline int fx_dram(u32 a, u32 len)
{
    u32 e = a + len - 1;

    if ((a & 3) || !len || e < a)
        return 0;
    return (a >= 0x60000000u && e < 0x70000000u) || (a >= 0xa0000000u && e < 0xb0000000u);
}

typedef u32 (*fx_rd_t)(u32 addr);           /* a word of memory (the camera: the word at addr itself) */

/* The heap's list from its sentinel forward: at most max nodes, each as FX_NODE_REC words of out (its address, then its
 * first FX_NODE_WORDS words); the nodes in *n; FX_END_* - why the walk stopped. A link the walk does not trust (not
 * DRAM, not aligned) stops it: nothing is read at it */
static inline u32 fx_walk(fx_rd_t rd, u32 heap, u32 max, u32 *out, u32 *n)
{
    u32 s = heap + FX_LIST, a, i, k = 0, end;

    *n = 0;
    if (!fx_dram(heap, FX_HEAP_WORDS * 4))
        return FX_END_BAD;
    a = rd(s + FX_NEXT);
    for (;;) {
        if (a == s) {
            end = FX_END_SENTINEL;
            break;
        }
        if (!a) {
            end = FX_END_NULL;
            break;
        }
        if (!fx_dram(a, FX_NODE_WORDS * 4)) {
            end = FX_END_BAD;
            break;
        }
        if (k == max) {
            end = FX_END_LIMIT;
            break;
        }
        out[k * FX_NODE_REC] = a;
        for (i = 0; i < FX_NODE_WORDS; i++)
            out[k * FX_NODE_REC + 1 + i] = rd(a + 4 * i);
        a = out[k * FX_NODE_REC + 1 + FX_NEXT / 4];
        k++;
    }
    *n = k;
    return end;
}

/* The lease probe (B1): a block of the heap of mode 1 taken at the step before the mask's development with the flags
 * FX_LEASE_FLAGS (bit 0 - from the top end of the free run, so the job's own buffers stay where they were; bit 1 - no
 * wait: 0 when it does not fit) and returned there. Its address checked against the heap object's words h (FX_HEAP_WORDS:
 * +0 the base, +4 the last block, +8 the block, u16 +16 the blocks): inside the blocks, on a block's start, 128-aligned.
 * The blocks a lease of len bytes takes: whole blocks */
#define FX_LEASE_FLAGS 3u
#define FX_LEASE_MAX (8u << 20)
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

/* A node's blocks (u16 +30) and its "in use" half (u16 +32) as the allocator's search reads them (little-endian) */
static inline u32 fx_node_blocks(const u32 *node)
{
    return node[1 + 7] >> 16;
}

static inline u32 fx_node_used(const u32 *node)
{
    return node[1 + 8] & 0xffff;
}

/* The free nodes of a walk (u16 +32 = 0), their blocks and the most blocks of one */
static inline void fx_free(const u32 *nodes, u32 n, u32 *count, u32 *blocks, u32 *most)
{
    u32 k, b;

    *count = *blocks = *most = 0;
    for (k = 0; k < n; k++) {
        if (fx_node_used(nodes + k * FX_NODE_REC))
            continue;
        b = fx_node_blocks(nodes + k * FX_NODE_REC);
        ++*count;
        *blocks += b;
        if (b > *most)
            *most = b;
    }
}

#endif
