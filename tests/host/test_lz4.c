/* Host test of the LZ4 block decoder (src/core/include/omk_lz4.h) and of the packed container's check (omk_lensc.h
 * lc_z_check): round trips of the test's encoder (tests/host/lz4_enc.h) over random, repeating and container-like data
 * of many sizes; blocks made by hand (an empty one, literals of 15, 270 and 525 bytes, a match overlapping its source,
 * the longest offset, lengths of 15 + 255 + ...); damaged blocks (cut at every byte, a byte changed at every place, an
 * offset of 0 or before the start, more than the output's room) - each ends with an error or a short output and never
 * writes past its buffer (guard bytes) nor reads past its input (the input at the end of a guarded buffer); in-place
 * unpacks as core does them; a packed container's head and chunks. Prints "ok", or what failed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omk_types.h"
#include "omk_lz4.h"
#include "omk_lensc.h"

static int failed;

static void check(int ok, const char *what, int line)
{
    if (!ok) {
        fprintf(stderr, "line %d: %s\n", line, what);
        failed = 1;
    }
}
#define CHECK(x) check((x), #x, __LINE__)

/* The CRC lz4_enc.h's container packing calls (zlib's) */
static u32 crc32_update(u32 crc, const void *data, u32 n)
{
    const u8 *p = data;
    u32 c = ~crc, k;

    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320u & -(c & 1));
    }
    return ~c;
}

#include "lz4_enc.h"

#define BIG 200000
#define GUARD 64
static u8 src[BIG], packed[BIG + BIG / 255 + 64], out[BIG + 2 * GUARD], inbuf[BIG + BIG / 255 + 64 + GUARD];

static u32 rnd_state = 12345;

static u32 rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

/* Data of a kind: 0 random, 1 a few repeating rows, 2 like a program (rows of 64 bytes: 40 varied, 24 zeros), 3 all
 * one byte, 4 a short period (overlapping matches) */
static void fill(u8 *b, u32 n, int kind)
{
    u32 i;

    for (i = 0; i < n; i++)
        b[i] = kind == 0 ? (u8)rnd() : kind == 1 ? (u8)((i % 192) * 7 + (i / 4096 % 3)) :
               kind == 2 ? (i % 64 < 40 ? (u8)(rnd() % 6) : 0) : kind == 3 ? 0x5a : (u8)"abc"[i % 3];
}

/* Unpack z (p bytes, copied to the end of a guarded input) into a guarded output of cap bytes: the code; *got. The
 * guards must stay */
static int guarded(const u8 *z, u32 p, u32 cap, u32 *got)
{
    u32 i;
    int e, ok = 1;
    u8 *in = inbuf + sizeof(inbuf) - GUARD - p;

    memset(inbuf, 0xa5, sizeof(inbuf));
    memcpy(in, z, p);
    memset(out, 0xc3, sizeof(out));
    e = lz4_unpack(in, p, out + GUARD, cap, got);
    for (i = 0; i < GUARD; i++)
        ok &= out[i] == 0xc3 && out[GUARD + cap + i] == 0xc3;
    CHECK(ok);
    CHECK(*got <= cap);
    return e;
}

static void round_trips(void)
{
    static const u32 sizes[] = {1, 4, 5, 12, 13, 15, 16, 17, 64, 255, 270, 271, 4096, 32768, 65536, 65537, 140000, BIG};
    u32 s, k, p, got;
    int kind;

    for (kind = 0; kind < 5; kind++)
        for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            fill(src, sizes[s], kind);
            p = lz4e_pack(src, sizes[s], packed);
            CHECK(guarded(packed, p, sizes[s], &got) == LZ4_OK && got == sizes[s] && !memcmp(out + GUARD, src, got));
            if (sizes[s] > 1)               /* one byte of room less: refused, not written past */
                CHECK(guarded(packed, p, sizes[s] - 1, &got) == LZ4_E_OUTPUT);
        }
    /* every cut and a changed byte at many places of a block: an error or other bytes, never past the buffers */
    fill(src, 5000, 1);
    p = lz4e_pack(src, 5000, packed);
    for (k = 0; k < p; k++)
        (void)guarded(packed, k, 5000, &got);
    for (k = 0; k < p; k++) {
        u8 was = packed[k];

        packed[k] = (u8)(was ^ (1u << (k % 8)));
        (void)guarded(packed, p, 5000, &got);
        packed[k] = 0xff;
        (void)guarded(packed, p, 5000, &got);
        packed[k] = was;
    }
    for (k = 0; k < 20000; k++) {           /* random bytes as a block */
        u32 n = 1 + rnd() % 600, i;

        for (i = 0; i < n; i++)
            packed[i] = (u8)rnd();
        (void)guarded(packed, n, 1 + rnd() % 3000, &got);
    }
}

static void by_hand(void)
{
    u32 got;
    u8 b[600] = {0};
    u32 i;

    /* an empty input: an error (lz4 writes a token 0 for no bytes: that one is no bytes out) */
    CHECK(guarded(b, 0, 10, &got) == LZ4_E_INPUT);
    b[0] = 0;
    CHECK(guarded(b, 1, 10, &got) == LZ4_OK && got == 0);
    /* literals: 14 in the token; 15 + 0; 15 + 255 + 0 (270); 15 + 255 + 255 + 0 (525) */
    for (i = 0; i < 4; i++) {
        static const u32 n[4] = {14, 15, 270, 525};
        u32 at = 1, k;

        b[0] = (u8)((n[i] < 15 ? n[i] : 15) << 4);
        if (n[i] >= 15) {
            for (k = n[i] - 15; k >= 255; k -= 255)
                b[at++] = 255;
            b[at++] = (u8)k;
        }
        for (k = 0; k < n[i]; k++)
            b[at + k] = (u8)(k * 3);
        CHECK(guarded(b, at + n[i], n[i], &got) == LZ4_OK && got == n[i] && out[GUARD + n[i] - 1] == (u8)((n[i] - 1) * 3));
        CHECK(guarded(b, at + n[i] - 1, n[i], &got) == LZ4_E_INPUT);   /* a literal short */
        if (n[i] >= 15)                     /* the length's bytes cut */
            CHECK(guarded(b, 1, n[i], &got) == LZ4_E_INPUT);
    }
    /* "ab", then a match of offset 2, length 4 + 15 + 3 (overlapping its source), then literals "xyz" */
    {
        static const u8 m[] = {0x2f, 'a', 'b', 2, 0, 3, 0x30, 'x', 'y', 'z'};

        CHECK(guarded(m, sizeof(m), 27, &got) == LZ4_OK && got == 27 && !memcmp(out + GUARD, "ababababababababababababxyz", 27));
        CHECK(guarded(m, sizeof(m), 26, &got) == LZ4_E_OUTPUT);
        CHECK(guarded(m, 5, 27, &got) == LZ4_E_INPUT);         /* the match's length byte missing */
        CHECK(guarded(m, 4, 27, &got) == LZ4_E_INPUT);         /* the offset cut */
    }
    {
        u8 m[] = {0x20, 'a', 'b', 0, 0, 0x10, 'x'};          /* offset 0 */

        CHECK(guarded(m, sizeof(m), 100, &got) == LZ4_E_OFFSET);
        m[3] = 3;                           /* before the start */
        CHECK(guarded(m, sizeof(m), 100, &got) == LZ4_E_OFFSET);
        m[3] = 2;
        CHECK(guarded(m, sizeof(m), 100, &got) == LZ4_OK && got == 7);
    }
    {
        u8 m[] = {0x0f, 0, 0, 255, 255, 255, 255};   /* a match with no literals before it: offset 0 too */

        CHECK(guarded(m, sizeof(m), 100000, &got) == LZ4_E_OFFSET);
    }
    {                                       /* a length that would wrap: 15 + 255 x many - refused when it passes cap */
        static u8 m[20000];

        m[0] = 0x1f;
        m[1] = 'q';
        m[2] = 1;
        m[3] = 0;
        memset(m + 4, 255, sizeof(m) - 4);
        CHECK(guarded(m, sizeof(m), 1000, &got) == LZ4_E_OUTPUT);
        m[0] = 0xf0;                        /* literals' length past the input */
        m[1] = m[2] = m[3] = 255;
        CHECK(guarded(m, sizeof(m), 1000, &got) == LZ4_E_INPUT);
    }
    /* the longest offset, 65535 */
    {
        u32 n = 65535 + 100, p;

        fill(src, 65535, 0);
        memcpy(src + 65535, src, 100);
        p = lz4e_pack(src, n, packed);
        CHECK(guarded(packed, p, n, &got) == LZ4_OK && got == n && !memcmp(out + GUARD, src, n));
    }
}

/* In place, as core: buffer of chunk + margin, the input at its end (rounded to 4), the output from its start */
static void in_place(void)
{
    static u8 buf[LC_Z_CHUNK_MAX + LC_Z_MARGIN_MAX + GUARD];
    u32 kind, p, p4, got, n = LC_Z_CHUNK_MAX, s = LC_Z_CHUNK_MAX + LC_Z_MARGIN_MAX, ok = 0, refused = 0;

    for (kind = 0; kind < 5; kind++) {
        fill(src, n, (int)kind);
        p = lz4e_pack(src, n, packed);
        p4 = (p + 3) & ~3u;
        if (p >= n || !lz4e_inplace(packed, p, n, s)) {
            refused++;
            continue;
        }
        memset(buf, 0xc3, sizeof(buf));
        memcpy(buf + s - p4, packed, p);
        CHECK(lz4_unpack(buf + s - p4, p, buf, n, &got) == LZ4_OK && got == n && !memcmp(buf, src, n));
        CHECK(buf[s] == 0xc3);
        ok++;
    }
    CHECK(ok >= 3);                         /* random data does not pack: stored */
    (void)refused;
}

static void container_check(void)
{
    static u8 c[100000], z[110000];
    lc_zinfo zi;
    u32 n = 70000, len, i;

    fill(c, n, 2);
    for (i = 0; i < 4; i++)                 /* a format 1 head with its CRC field */
        c[0x24 + i] = (u8)(0x11 * (i + 1));
    len = lz4e_container(c, n, z, 0x8000, 0x100, 0);
    CHECK(lc_z_check(z, len, &zi) == LC_OK && zi.bytes == n && zi.chunks == 3 && zi.chunk == 0x8000 &&
          zi.crc == 0x44332211u && lc_z_raw(&zi, 2) == n - 0x10000);
    CHECK(lc_z_check(z, len - 4, &zi) == LC_E_SHORT);
    lz4e_put32(z + 0x1c, len + 4);
    CHECK(lc_z_check(z, len + 4, &zi) == LC_E_SHORT);     /* bytes after the last chunk */
    lz4e_put32(z + 0x1c, len);
    z[4] = 1;
    CHECK(lc_z_check(z, len, &zi) == LC_E_MAGIC);
    z[4] = 2;
    z[0x10] = 0x40;                         /* a chunk of 0x8040: no buffer for it */
    CHECK(lc_z_check(z, len, &zi) == LC_E_MAGIC);
    z[0x10] = 0;
    z[0x18] = 0x01;
    z[0x19] = 0x01;                         /* a margin of 0x101 */
    CHECK(lc_z_check(z, len, &zi) == LC_E_MAGIC);
    z[0x19] = 0;
    z[0x18] = 0;
    z[0x14] = 4;                            /* the chunks' count */
    CHECK(lc_z_check(z, len, &zi) == LC_E_MAGIC);
    z[0x14] = 3;
    CHECK(lc_z_check(z, len, &zi) == LC_OK);
    z[64 + 3] |= 0x80;                      /* the first chunk "stored" with its packed length */
    CHECK(lc_z_check(z, len, &zi) == LC_E_SHORT);
    z[64 + 3] &= 0x7f;
    z[64 + 2] = 0x7f;                       /* a chunk longer than the file */
    CHECK(lc_z_check(z, len, &zi) == LC_E_SHORT);
    /* stored chunks */
    len = lz4e_container(c, n, z, 0x1000, 0, 1);
    CHECK(lc_z_check(z, len, &zi) == LC_OK && zi.chunks == 18 && zi.largest == 0x1000);
}

int main(void)
{
    round_trips();
    by_hand();
    in_place();
    container_check();
    if (!failed)
        puts("ok");
    return failed != 0;
}
