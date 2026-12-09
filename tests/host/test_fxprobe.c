/* Host test of the read-only probe's walk of a block heap's list (src/platform/om5m2/fw1100/fxprobe.h, the code the
 * job's steps run): a heap object and its nodes laid out in a simulated memory as the firmware keeps them (the sentinel
 * at +20, the links at +8, u16 +30 the blocks, u16 +32 "in use"), the walk back to the sentinel, its limit, a null link,
 * a link it does not trust (nothing read at it), and the free nodes' count; the lease's checks and reserves (fxlease.h).
 * Prints "ok", or what failed. */
#include <stdio.h>
#include <string.h>
#include "omk_types.h"
#include "fxprobe.h"

static int failed;
static u32 mem[1024];                       /* the simulated DRAM at BASE */
static u32 reads_bad;
#define BASE 0xa0100000u

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        failed = 1;
    }
}

static u32 rd(u32 a)
{
    if (a < BASE || a + 4 > BASE + sizeof(mem) || (a & 3)) {
        reads_bad++;
        return 0xdeadbeefu;
    }
    return mem[(a - BASE) / 4];
}

static void put(u32 a, u32 v)
{
    mem[(a - BASE) / 4] = v;
}

/* A node at a: its link, blocks and "in use" (the words +28 / +32 as little-endian halves) */
static void node(u32 a, u32 next, u32 blocks, u32 used)
{
    put(a + 0, a ^ 0x1234);
    put(a + FX_NEXT, next);
    put(a + 28, blocks << 16 | 7);
    put(a + 32, used & 0xffff);
}

int main(void)
{
    u32 heap = BASE, s = heap + FX_LIST, out[FX_NODES * FX_NODE_REC], n, e, cnt, blocks, most;
    u32 a = BASE + 0x400, b = BASE + 0x500, c = BASE + 0x600;

    memset(mem, 0, sizeof(mem));
    put(s + FX_NEXT, a);
    node(a, b, 562, 1);
    node(b, c, 1934, 0);
    node(c, s, 1600, 0);
    e = fx_walk(rd, heap, FX_NODES, out, &n);
    check(e == FX_END_SENTINEL && n == 3 && out[0] == a && out[FX_NODE_REC] == b && out[2 * FX_NODE_REC] == c,
          "walk: three nodes back to the sentinel");
    check(out[1] == (a ^ 0x1234) && fx_node_blocks(out) == 562 && fx_node_used(out) == 1, "walk: a node's words");
    fx_free(out, n, &cnt, &blocks, &most);
    check(cnt == 2 && blocks == 3534 && most == 1934, "free: two nodes, their blocks, the most");
    e = fx_walk(rd, heap, 2, out, &n);
    check(e == FX_END_LIMIT && n == 2, "walk: the limit");
    put(b + FX_NEXT, 0);
    e = fx_walk(rd, heap, FX_NODES, out, &n);
    check(e == FX_END_NULL && n == 2, "walk: a null link");
    put(b + FX_NEXT, 0xb0000000u);
    reads_bad = 0;
    e = fx_walk(rd, heap, FX_NODES, out, &n);
    check(e == FX_END_BAD && n == 2 && !reads_bad, "walk: a link not trusted, nothing read at it");
    put(b + FX_NEXT, a + 2);
    e = fx_walk(rd, heap, FX_NODES, out, &n);
    check(e == FX_END_BAD && n == 2 && !reads_bad, "walk: a link not aligned");
    put(b + FX_NEXT, a);                    /* a loop: the limit ends it */
    e = fx_walk(rd, heap, FX_NODES, out, &n);
    check(e == FX_END_LIMIT && n == FX_NODES, "walk: a loop ends at the limit");
    check(fx_walk(rd, 0x50000000u, FX_NODES, out, &n) == FX_END_BAD && !n, "walk: a heap not in DRAM");
    check(fx_dram(0x60000000u, 4) && fx_dram(0xaffffffcu, 4) && !fx_dram(0xaffffffcu, 8) && !fx_dram(0x70000000u, 4) &&
          !fx_dram(0x9ffffffcu, 4), "dram: the two aliases and their ends");
    {
        /* B1: the heap of mode 1 as a read-only probe saw it - 4096 blocks of 72064 bytes from 0xc9dd6200; 1 MiB takes 15 blocks, from
         * the top end the last 15 */
        u32 hp[FX_HEAP_WORDS] = {0xc9dd6200u, 0xc9dd6200u + 4095u * 72064u, 72064, 0, 4096};
        u32 top = 0xc9dd6200u + (4096u - 15u) * 72064u;

        check(fx_lease_blocks(1u << 20, 72064) == 15 && fx_lease_blocks(72064, 72064) == 1 &&
              fx_lease_blocks(72065, 72064) == 2, "lease: whole blocks");
        check(top == 0xdb64e380u && fx_lease_ok(hp, top, 1u << 20), "lease: the top 15 blocks");
        check(fx_lease_ok(hp, 0xc9dd6200u, 1u << 20), "lease: the first block");
        check(!fx_lease_ok(hp, top + 72064u, 1u << 20), "lease: past the last block");
        check(!fx_lease_ok(hp, 0xc9dd6200u + 64u, 4096), "lease: not a block's start");
        check(!fx_lease_ok(hp, 0xc9dd6200u - 72064u, 4096), "lease: below the base");
        check(!fx_lease_ok(hp, 0xc9dd6200u, 0), "lease: no bytes");
    }
    /* the reserves the planner and the lease take (fxlease.h, firmware 1.100's heap): the mask route's buffers and the
     * plain route's, both with the playback's picture and the margin */
    check(FX_RESERVE_BLOCKS == 373 + 560 + 70 + 560 + 560 + 64 && fx_reserve(0) == FX_RESERVE_BLOCKS &&
          fx_reserve(1) == 912 + 560 + 64, "lease: the reserves");
    if (!failed)
        printf("ok\n");
    return failed;
}
