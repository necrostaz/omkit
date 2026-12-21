/* Packed pictures (tools/packpics.py): a picture file's pixel bytes in PackBits runs, about a third of the size. A file
 * is packed when bit 15 of its width is set: u16 width | 0x8000, u16 height, then the runs. A control byte c below 128 is
 * followed by c + 1 bytes as they are; 128 or more by one byte repeated c - 125 times (3..130).
 * Smaller module files are read faster at start: core reads and checks every byte of the on-demand data then */
#ifndef CREATPRF_PACKBITS_H
#define CREATPRF_PACKBITS_H

#include "omk_types.h"

#define PB_PACKED 0x8000u

/* in, n: the runs; out: exactly want bytes. 0, or -1 when the runs do not make exactly want bytes */
static inline int pb_unpack(const u8 *in, u32 n, u8 *out, u32 want)
{
    u32 i = 0, o = 0;

    while (i < n) {
        u32 c = in[i++], k;

        if (c < 128) {
            if (c + 1 > n - i || c + 1 > want - o)
                return -1;
            for (k = 0; k <= c; k++)
                out[o++] = in[i++];
        } else {
            if (i >= n || c - 125 > want - o)
                return -1;
            for (k = 0; k < c - 125; k++)
                out[o++] = in[i];
            i++;
        }
    }
    return o == want ? 0 : -1;
}

#endif
