/* Host test of the phase `raw`'s plain parts (src/platform/om5m2/fw1100/fxraw.h, the code the job's steps run): the RAW's
 * descriptor as the camera gave it and each refusal; the engine's requests over the rows (every row once, in order, none
 * longer than asked); the debug mark on packed rows against a plain unpack, add, clip and pack - at the area's edges,
 * on a group's edge and at the clip, a group's byte 15 (past its tenth pixel) kept; the guards; the dump's header; the
 * frame's black. Prints "ok", or what failed. */
#include <stdio.h>
#include <string.h>
#include "omk_types.h"
#include "omk_fx.h"
#include "omk_fxbh.h"
#include "omk_fxh2.h"
#include "fxraw.h"

static int failed;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        failed = 1;
    }
}

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* The descriptor a read-only probe read: b0000000 00000000 14780107 0f481458 0f301440 */
static void desc(u8 *d)
{
    memset(d, 0, 64);
    put32(d, 0xb0000000u);
    put32(d + 8, 0x14780107u);
    put32(d + 12, 0x0f481458u);
    put32(d + 16, 0x0f301440u);
}

/* Reference: a row of packed pixels (bytes, 16 to 10 pixels, low first) */
static u32 ref_px(const u8 *row, u32 p)
{
    u32 g = p / 10, b = 12 * (p % 10), v = 0, i;

    for (i = 0; i < 12; i++)
        v |= (u32)(row[16 * g + (b + i) / 8] >> ((b + i) % 8) & 1) << i;
    return v;
}

static void ref_set(u8 *row, u32 p, u32 v)
{
    u32 g = p / 10, b = 12 * (p % 10), i, k;

    for (i = 0; i < 12; i++) {
        k = 16 * g + (b + i) / 8;
        row[k] = (u8)((row[k] & ~(1u << ((b + i) % 8))) | (v >> i & 1) << ((b + i) % 8));
    }
}

static u32 rnd = 12345;

static u32 next(void)
{
    rnd = rnd * 1103515245u + 12345u;
    return rnd >> 8;
}

static void test_desc(void)
{
    u8 d[64];
    fx_geom g;

    desc(d);
    check(fxr_geom(d, 0xc9dd6200u, 0xdb73d200u, &g) == FXR_DESC_OK, "desc: the camera's");
    check(g.pitch == 8384 && g.width == 5240 && g.rows == 3912 && g.x == 12 && g.y == 12 && g.w == 5184 && g.h == 3888,
          "desc: the geometry");
    check(fx_geom_ok(&g), "desc: the plan's check");
    desc(d);
    put16(d + 8, 0x302);
    check(fxr_geom(d, 0, 0, &g) == FXR_DESC_FORMAT, "desc: a format");
    desc(d);
    put16(d + 10, 5248);
    check(fxr_geom(d, 0, 0, &g) == FXR_DESC_SHAPE, "desc: a row");
    desc(d);
    put16(d + 18, 3880);
    check(fxr_geom(d, 0, 0, &g) == FXR_DESC_SHAPE, "desc: an area");
    desc(d);
    put32(d + 4, 1);
    check(fxr_geom(d, 0, 0, &g) == FXR_DESC_ZERO, "desc: D+4");
    desc(d);
    put32(d, 0xd9640000u);
    check(fxr_geom(d, 0xc9dd6200u, 0xdb73d200u, &g) == FXR_DESC_ADDR, "desc: in the heap");
    put32(d, 0xc9000000u);
    check(fxr_geom(d, 0xc9dd6200u, 0xdb73d200u, &g) == FXR_DESC_ADDR, "desc: its end in the heap");
    put32(d, 0xb0000020u);
    check(fxr_geom(d, 0xc9dd6200u, 0xdb73d200u, &g) == FXR_DESC_ADDR, "desc: not 64-aligned");
    put32(d, 0);
    check(fxr_geom(d, 0, 0, &g) == FXR_DESC_ADDR, "desc: none");
}

static void test_band(void)
{
    u32 per, n, i, first, k, next_row;

    for (per = 1; per <= 70; per += 23)
        for (n = 1; n <= 200; n += 37) {
            next_row = 0;
            for (i = 0; (k = fxr_band(n, per, i, &first)); i++) {
                check(first == next_row && k <= per && k, "band: in order, at most per");
                next_row = first + k;
            }
            check(next_row == n, "band: every row");
        }
    check(!fxr_band(3912, 0, 0, &first), "band: none a request");
    check(fxr_band(3912, 64, 61, &first) == 8 && first == 3904 && !fxr_band(3912, 64, 62, &first), "band: the frame's last");
}

#define W 60                                /* 6 groups */
static void test_mark(void)
{
    u8 row[W / 10 * 16], ref[sizeof(row)];
    u32 words[sizeof(row) / 4], x, w, i, p, v;
    int bad = 0;

    for (x = 0; x < 24; x += 3)
        for (w = 1; x + w <= W + 5; w += 7) {
            for (i = 0; i < sizeof(row); i++)
                row[i] = (u8)next();
            memcpy(ref, row, sizeof(row));
            for (p = x; p < x + w && p < W; p++) {
                v = ref_px(ref, p) + FXR_MARK_ADD;
                ref_set(ref, p, v > 4095 ? 4095 : v);
            }
            memcpy(words, row, sizeof(row));
            fxr_mark_row(words, W, x, w, FXR_MARK_ADD);
            bad |= memcmp(words, ref, sizeof(row)) != 0;
        }
    check(!bad, "mark: against the plain reference");
    memset(row, 0xff, sizeof(row));        /* every pixel 4095: clipped, unchanged */
    memcpy(words, row, sizeof(row));
    fxr_mark_row(words, W, 0, W, FXR_MARK_ADD);
    check(!memcmp(words, row, sizeof(row)), "mark: the clip");
    memset(words, 0, sizeof(words));
    fxr_mark_row(words, W, 12, 5, 7);
    memcpy(row, words, sizeof(row));
    for (p = 0, bad = 0; p < W; p++)
        bad |= ref_px(row, p) != (p >= 12 && p < 17 ? 7u : 0u);
    check(!bad, "mark: only the columns asked");
}

static void test_guard_head(void)
{
    u32 g[FXR_GUARD_WORDS], hd[FXR_H_WORDS];
    u8 d[64];
    fx_geom geo;

    fxr_guard_put(g, 0xd9640000u);
    check(!fxr_guard_bad(g, 0xd9640000u), "guard: whole");
    check(fxr_guard_bad(g, 0xd9640080u) == FXR_GUARD_WORDS, "guard: another lease's");
    g[5] ^= 1;
    check(fxr_guard_bad(g, 0xd9640000u) == 1, "guard: one word");
    desc(d);
    fxr_geom(d, 0, 0, &geo);
    fxr_dump_head(hd, &geo, d, 7, 0x60, 0x60, 1, 0xd9640000u, 0xd9641000u);
    check(hd[FXR_H_MAGIC] == FXR_DUMP_MAGIC && hd[FXR_H_VERSION] == 3 && hd[FXR_H_HEAD] == 640 &&
          hd[FXR_H_PITCH] == 8384 && hd[FXR_H_ROWS] == 3912 && hd[FXR_H_JOB] == 7 && hd[FXR_H_BASE] == 0xd9641000u &&
          hd[FXR_H_DESC] == 0xb0000000u && hd[FXR_H_DESC + 2] == 0x14780107u && hd[FXR_H_X] == 12 &&
          hd[FXR_H_PROW] == 2624 && FXR_H_DESC + 16 == FXR_H_NSEG && FXR_H_SEG + 2 * FXR_SEGS <= FXR_H_LOOK &&
          FXR_H_BSRC < FXR_H_WORDS && FXR_H_SEG + 2 * FXR_SEGS <= FXR_H_LOOK && sizeof(fxbh_set) == 46 &&
          sizeof(fxbh_set) <= 4 * FXR_SET_WORDS &&
          (FXR_H_WORDS + FXR_H2_WORDS) * 4 == FXR_DUMP_HEAD && sizeof(fxh2_set) == 54 &&
          FXR_H_H2SET + (sizeof(fxh2_set) + 3) / 4 <= FXR_H_EDGE && FXR_H_EDGE < FXR_H2_WORDS, "dump: the header");
}

/* The dump's bands: the copy's 3 bands (the middle one from the mark's first row), the cells' rows under them in each
 * plane, the sources' offsets, the bytes within fxr_dump_max */
static void test_dump_segs(void)
{
    u32 hd[FXR_H_WORDS], i, n, b, off, y;
    u8 d[64];
    fx_geom geo;

    desc(d);
    fxr_geom(d, 0, 0, &geo);
    fxr_dump_head(hd, &geo, d, 1, 0, 0, 0, 0, 0);
    n = fxr_dump_segs(hd, &geo, 8, 1, 1, 1);
    check(hd[FXR_H_NSEG] == 27 && n == hd[FXR_H_BYTES] && n == 3u * (8u * 8384u + 8u * 2u * 2624u) &&
          n == fxr_dump_max(&geo, 8), "dump: bands of the copy, M0 and M");
    check((hd[FXR_H_SEG] >> 24) == FXR_A_COPY && (hd[FXR_H_SEG] & 0xffffff) == 12 + 972 && hd[FXR_H_SEG + 1] == 8 &&
          (hd[FXR_H_SEG + 18] & 0xffffff) == 12 + 1944 && (hd[FXR_H_SEG + 36] & 0xffffff) == 12 + 2916,
          "dump: the copy's bands at a quarter, the middle (the mark's first row), three quarters");
    check((hd[FXR_H_SEG + 2] >> 24) == FXR_A_M0 && (hd[FXR_H_SEG + 2] & 0xffffff) == 243 && hd[FXR_H_SEG + 3] == 2 &&
          (hd[FXR_H_SEG + 16] >> 24) == FXR_A_M + 3, "dump: the cells' rows under the band, M0 then M");
    off = fxr_seg_src(hd, 0, 0x1000, 0x2000000, 0x3000000, 2550528u, &b);
    check(off == 0x1000 + (12 + 972) * 8384u && b == 8 * 8384u, "dump: the copy's source");
    off = fxr_seg_src(hd, 8, 0x1000, 0x2000000, 0x3000000, 2550528u, &b);
    check(off == 0x3000000 + 3u * 2550528u + 243u * 2624u && b == 2 * 2624u, "dump: a plane's source");
    n = fxr_dump_segs(hd, &geo, 8, 0, 1, 0);
    check(hd[FXR_H_NSEG] == 12 && n == 3u * 4u * 2u * 2624u, "dump: the cells alone");
    n = fxr_dump_segs(hd, &geo, 64, 1, 0, 0);
    for (i = 0, y = 0; i < 3; i++)
        y |= (hd[FXR_H_SEG + 2 * i] & 0xffffff) + 64 > 12 + 3888;
    check(hd[FXR_H_NSEG] == 3 && !y, "dump: bands inside the area");
}

/* The frame's black from the descriptor's D+240..246 (quarters of a code; the ORF's BlackLevel2 is it >> 2): read in
 * order R, Gr, Gb, B, the mean in codes, the setting kept without `auto` and when the levels are not plausible */
static void test_black(void)
{
    u8 d[300];
    u32 q[4], src, why, v;

    memset(d, 0, sizeof(d));
    put16(d + 240, 1017);                   /* a real still's BlackLevel2 254/257/257/254, in quarters */
    put16(d + 242, 1029);
    put16(d + 244, 1030);
    put16(d + 246, 1018);
    put16(d + 256, 1017);
    fxr_black_read(d, q);
    check(q[0] == 1017 && q[1] == 1029 && q[2] == 1030 && q[3] == 1018, "black: read R, Gr, Gb, B");
    check(q[0] >> 2 == 254 && q[1] >> 2 == 257 && q[2] >> 2 == 257 && q[3] >> 2 == 254, "black: >> 2 the ORF's");
    check(fxr_black_check(q) == FXR_BLACK_OK, "black: a real still's plausible");
    check(fxr_black_mean(q) == 256, "black: the mean (4094 / 16 = 255.9 -> 256)");
    v = fxr_black_pick(FXR_BLACK_DEF, 1, q, &src, &why);
    check(v == 256 && src == FXR_BS_FRAME && why == FXR_BLACK_OK, "black: auto takes the frame's");
    v = fxr_black_pick(250, 0, q, &src, &why);
    check(v == 250 && src == FXR_BS_SETTING && why == FXR_BLACK_OK, "black: a number keeps the setting");
    q[0] = q[1] = q[2] = q[3] = 1040;       /* 260 */
    check(fxr_black_mean(q) == 260, "black: the mean of equal levels");
    q[2] = 4 * FXR_BLACK_HI + 1;
    v = fxr_black_pick(FXR_BLACK_DEF, 1, q, &src, &why);
    check(v == FXR_BLACK_DEF && src == FXR_BS_FALLBACK && why == FXR_BLACK_RANGE, "black: above the range -> the setting");
    q[2] = 0;
    check(fxr_black_check(q) == FXR_BLACK_RANGE, "black: 0 (a descriptor without it) not plausible");
    q[0] = 4 * FXR_BLACK_LO, q[1] = q[2] = 4 * FXR_BLACK_LO, q[3] = 4 * (FXR_BLACK_LO + FXR_BLACK_SPREAD);
    check(fxr_black_check(q) == FXR_BLACK_OK, "black: the spread at its bound");
    q[3]++;
    v = fxr_black_pick(FXR_BLACK_DEF, 1, q, &src, &why);
    check(v == FXR_BLACK_DEF && src == FXR_BS_FALLBACK && why == FXR_BLACK_APART, "black: channels too far apart");
}

/* The phase's flag in the JPEG's EXIF: the reason's order and the text */
static void test_exif(void)
{
    char t[FXR_EXIF_FLAG + 1];

    check(fxr_exif_code(0, 0, 0, 0) == FXR_EXIF_OK, "exif: all made");
    check(fxr_exif_code(8, 1, 1, 1) == 8, "exif: why first");
    check(fxr_exif_code(0, 4, 1, 1) == FXR_EXIF_FAILED, "exif: a stage failed before left out");
    check(fxr_exif_code(0, 0, 2, 1) == FXR_EXIF_LEFT, "exif: left out before the lens");
    check(fxr_exif_code(0, 0, 0, 1) == FXR_EXIF_LENS, "exif: the lens refused");
    t[FXR_EXIF_FLAG] = 0;
    fxr_exif_text(t, FXR_EXIF_OK);
    check(!strcmp(t, " RAWFX=ok"), "exif: ok");
    fxr_exif_text(t, 8);
    check(!strcmp(t, " RAWFX=08"), "exif: two digits");
    fxr_exif_text(t, FXR_EXIF_LENS);
    check(!strcmp(t, " RAWFX=32"), "exif: the lens");
    fxr_exif_text(t, 400);
    check(!strcmp(t, " RAWFX=99"), "exif: at most 99");
}

int main(void)
{
    test_exif();
    test_desc();
    test_band();
    test_mark();
    test_guard_head();
    test_dump_segs();
    test_black();
    if (!failed)
        printf("ok\n");
    return failed;
}
