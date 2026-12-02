/* A small LZ4 block encoder for the host tests (greedy, one hash slot of 4 bytes; the block rules: the last match starts
 * 12 bytes or more before the end, the last 5 bytes are literals) and the packing of a container into format 2
 * (omk_lensc.h) with it. The tools' packer (a hash chain, a lazy step) packs better; the format is the same. */
#ifndef LZ4_ENC_H
#define LZ4_ENC_H

#include <string.h>

static unsigned lz4e_run(unsigned char *o, unsigned v)
{
    unsigned n = 0;

    for (; v >= 255; v -= 255)
        o[n++] = 255;
    o[n++] = (unsigned char)v;
    return n;
}

/* src[0..n) into out (room for n + n / 255 + 16): its bytes */
static unsigned lz4e_pack(const unsigned char *src, unsigned n, unsigned char *out)
{
    static int slot[4096];
    unsigned i = 0, anchor = 0, o = 0, h, m, ll, c, limit = n > 12 ? n - 12 : 0, mend = n > 5 ? n - 5 : 0;

    memset(slot, 0xff, sizeof(slot));
    while (i < limit) {
        h = ((unsigned)src[i] | src[i + 1] << 8 | src[i + 2] << 16 | (unsigned)src[i + 3] << 24) * 2654435761u >> 20;
        c = (unsigned)slot[h];
        slot[h] = (int)i;
        if (c == 0xffffffffu || i - c > 65535 || memcmp(src + c, src + i, 4)) {
            i++;
            continue;
        }
        for (m = 4; i + m < mend && src[c + m] == src[i + m]; m++)
            ;
        ll = i - anchor;
        out[o++] = (unsigned char)((ll < 15 ? ll : 15) << 4 | (m - 4 < 15 ? m - 4 : 15));
        if (ll >= 15)
            o += lz4e_run(out + o, ll - 15);
        memcpy(out + o, src + anchor, ll);
        o += ll;
        out[o++] = (unsigned char)(i - c);
        out[o++] = (unsigned char)((i - c) >> 8);
        if (m - 4 >= 15)
            o += lz4e_run(out + o, m - 19);
        i += m;
        anchor = i;
    }
    ll = n - anchor;
    out[o++] = (unsigned char)((ll < 15 ? ll : 15) << 4);
    if (ll >= 15)
        o += lz4e_run(out + o, ll - 15);
    memcpy(out + o, src + anchor, ll);
    return o + ll;
}

static void lz4e_put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned lz4e_rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

/* Chunk's block z (p bytes) unpacks in place in a buffer of s bytes (input at its end rounded to 4): 1 - it does (the
 * decoder's order of reads and writes, as tools/dsp/pack.py inplace_need) */
static int lz4e_inplace(const unsigned char *z, unsigned p, unsigned raw, unsigned s)
{
    unsigned i = 0, o = 0, b, len, p4 = (p + 3) & ~3u, t;

    if (p4 > s || raw > s)
        return 0;
    for (;;) {
        t = z[i++];
        len = t >> 4;
        if (len == 15)
            do len += b = z[i++]; while (b == 255);
        if (o + p4 > s + i)
            return 0;
        o += len;
        i += len;
        if (i >= p)
            return o == raw;
        i += 2;
        len = t & 15;
        if (len == 15)
            do len += b = z[i++]; while (b == 255);
        o += len + 4;
        if (o + p4 > s + i)
            return 0;
    }
}

/* Container c (n bytes, format 1) packed into format 2 in out: chunk (a multiple of 64, 4096..32768), margin (<= 256);
 * stored - every chunk stored as it is. Its bytes. The CRC function is the includer's (crc32_update of core) */
static unsigned lz4e_container(const unsigned char *c, unsigned n, unsigned char *out, unsigned chunk, unsigned margin,
                               int stored)
{
    static unsigned char z[65536 + 1024];
    unsigned at = 64, k, raw, p, crc;

    memset(out, 0, 64);
    for (k = 0; k * chunk < n; k++) {
        raw = n - k * chunk < chunk ? n - k * chunk : chunk;
        p = stored ? raw + 1 : lz4e_pack(c + k * chunk, raw, z);
        if (p >= raw || !lz4e_inplace(z, p, raw, chunk + margin)) {
            lz4e_put32(out + at, 0x80000000u | raw);
            memcpy(out + at + 4, c + k * chunk, raw);
            at += 4 + ((raw + 3) & ~3u);
            continue;
        }
        lz4e_put32(out + at, p);
        memcpy(out + at + 4, z, p);
        memset(out + at + 4 + p, 0, ((p + 3) & ~3u) - p);
        at += 4 + ((p + 3) & ~3u);
    }
    lz4e_put32(out, 0x434b4d4fu);
    out[4] = 2;
    out[6] = 64;
    lz4e_put32(out + 0x08, n);
    lz4e_put32(out + 0x0c, lz4e_rd32(c + 0x24));
    lz4e_put32(out + 0x10, chunk);
    lz4e_put32(out + 0x14, k);
    lz4e_put32(out + 0x18, margin);
    lz4e_put32(out + 0x1c, at);
    memcpy(out + 0x28, c + 0x28, 16);
    crc = crc32_update(0, out, at);         /* (the field is 0 here) */
    lz4e_put32(out + 0x24, crc);
    return at;
}

#endif
