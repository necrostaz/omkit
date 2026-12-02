/* The LZ4 block decoder (the block format of the lz4 project, no frame): plain C, no tables, no heap, byte by byte. core
 * unpacks the lens's packed containers with it (lens.c, omk_lensc.h's format 2); the firmware has no LZ4 decoder for
 * this CPU (its section loader's unpacker posts the work to another processor through a mailbox and is not used once
 * the camera runs). The includer defines u8 and u32.
 *
 * A block is a run of sequences: a token (literals' length in the high 4 bits, the match's length - 4 in the low 4; 15
 * - more bytes follow, each added, until one below 255), the literals, then a 2-byte little-endian offset back into
 * what was written (1..65535) and the match's further length bytes. The last sequence has literals alone: the input
 * ends right after them.
 *
 * Every read is checked against the input's end and every write against the output's: a damaged or hostile block
 * ends with an error and never reads past src[n - 1] or writes past dst[cap - 1]. src and dst may share one buffer with
 * the input at its end (an in-place unpack, as lens.c does): the decoder stays inside both ranges whatever the bytes,
 * and a packer that checked the layout (tools: no write reaches an input byte not read yet) gets the right output. */
#ifndef OMK_LZ4_H
#define OMK_LZ4_H

enum { LZ4_OK = 0, LZ4_E_INPUT = -1, LZ4_E_OUTPUT = -2, LZ4_E_OFFSET = -3 };

/* A length's further bytes (after a nibble of 15) added to *len: 0, or LZ4_E_INPUT at the input's end. A length above
 * limit stops at once (it can only fail later): the sum never wraps */
static inline int lz4_more(const u8 *src, u32 n, u32 *i, u32 *len, u32 limit)
{
    u32 b;

    do {
        if (*i >= n)
            return LZ4_E_INPUT;
        b = src[(*i)++];
        *len += b;
        if (*len > limit)
            return 1;
    } while (b == 255);
    return 0;
}

/* Block src[0..n) into dst[0..cap): LZ4_OK and *out the bytes written; LZ4_E_INPUT - the input ends inside a sequence or
 * a length asks for more literals than are left; LZ4_E_OUTPUT - more than cap bytes; LZ4_E_OFFSET - an offset of 0 or
 * before dst's start */
static inline int lz4_unpack(const u8 *src, u32 n, u8 *dst, u32 cap, u32 *out)
{
    u32 i = 0, o = 0, len, off, t;
    int e;
    const u8 *m;

    *out = 0;
    for (;;) {
        if (i >= n)
            return LZ4_E_INPUT;             /* (an empty block too: lz4 writes one token for no bytes) */
        t = src[i++];
        len = t >> 4;
        if (len == 15 && (e = lz4_more(src, n, &i, &len, n)) != 0)
            return e < 0 ? e : LZ4_E_INPUT;
        if (len > n - i)
            return LZ4_E_INPUT;
        if (len > cap - o)
            return LZ4_E_OUTPUT;
        while (len--)
            dst[o++] = src[i++];
        if (i == n) {
            *out = o;                       /* the last sequence: literals alone */
            return LZ4_OK;
        }
        if (n - i < 2)
            return LZ4_E_INPUT;
        off = src[i] | (u32)src[i + 1] << 8;
        i += 2;
        if (!off || off > o)
            return LZ4_E_OFFSET;
        len = t & 15;
        if (len == 15 && (e = lz4_more(src, n, &i, &len, cap)) != 0)
            return e < 0 ? e : LZ4_E_OUTPUT;
        len += 4;
        if (len > cap - o)
            return LZ4_E_OUTPUT;
        for (m = dst + o - off; len--; )    /* forward, a byte at a time: an offset below the length repeats them */
            dst[o++] = *m++;
    }
}

#endif
