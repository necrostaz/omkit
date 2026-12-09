/* The memory probe's plain C (core/memprobe.c, a debug build's; tests/host/test_core.c runs it as it is): the sample's
 * word at an address, a page's hash and its check against the sample, the range's check. A page is MP_PAGE bytes; the
 * memory is read and written a word at a time, past the cache (the caller's pointers are uncached). */
#ifndef OMK_MEMPROBE_H
#define OMK_MEMPROBE_H

#include "omk_types.h"

#define MP_PAGE 4096u
#define MP_WORDS (MP_PAGE / 4)
#define MP_PAGES_MAX 1024u                  /* 4 MB: the largest range one probe takes */
#define MP_SEED 0x4f4d5042u

/* The sample's word at addr: a value of the address alone, so a later run can tell whether the sample outlived a restart;
 * neither 0 nor ~0 nor a small number, unlike memory a reset leaves or a program writes */
static inline u32 mp_word(u32 addr)
{
    u32 x = addr ^ MP_SEED;

    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x | 0x00010000u;                 /* never 0 */
}

/* FNV-1a over the words of a page */
static inline u32 mp_hash(const volatile u32 *p, u32 words)
{
    u32 h = 0x811c9dc5u, i;

    for (i = 0; i < words; i++)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static inline void mp_fill(volatile u32 *p, u32 words, u32 addr)
{
    u32 i;

    for (i = 0; i < words; i++)
        p[i] = mp_word(addr + 4 * i);
}

/* Words of the page not the sample's: their count, the first one's offset in words and value */
static inline u32 mp_bad(const volatile u32 *p, u32 words, u32 addr, u32 *first, u32 *got)
{
    u32 i, n = 0, v;

    for (i = 0; i < words; i++) {
        v = p[i];
        if (v != mp_word(addr + 4 * i) && !n++) {
            *first = i;
            *got = v;
        }
    }
    return n;
}

/* [lo, hi): whole pages inside [wlo, whi), at most MP_PAGES_MAX of them: 1 - good */
static inline int mp_range_ok(u32 lo, u32 hi, u32 wlo, u32 whi)
{
    return !(lo & (MP_PAGE - 1)) && !(hi & (MP_PAGE - 1)) && lo < hi && lo >= wlo && hi <= whi &&
           (hi - lo) / MP_PAGE <= MP_PAGES_MAX;
}

#ifdef OMK_DEBUG
void mem_probe_setup(void);                 /* core task at start, before the spare memory is added ([debug] mem_probe) */
void mem_probe_service(u32 now);            /* core loop: one chunk of the sweep */
#endif

#endif
