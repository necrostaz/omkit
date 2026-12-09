/* Host test of the .DSP image's check (src/core/dsp.c, dsp_image_parse) and, in a debug build, of its load from the
 * card and of the service's start and power steps (dsp_image_load, dsp_start, dsp_power). The images are built here,
 * field by field as the PC tools write them: a good one; each refusal (short, magic and format, sizes, CRC, a row's
 * tail, the areas out of the window, parameters over constants, the result over 256 bytes); the edges (the areas ending
 * exactly at 0x1700 and 0x2000, 8192 words, a result over the parameters). Run as test_dspimg <dir standing for the
 * card>; prints "ok", or what failed. */
#include <stdio.h>
#include <string.h>
#include "omk_types.h"
#include "omk_dsp.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_drv.h"
#include "host_drv.h"

static int failed;

#define CHECK(c) check((c), #c, __LINE__)

void modules_power(u32 event);              /* power.c's call into module.c, not in this program */

void modules_power(u32 event)
{
    (void)event;
}

static void check(int ok, const char *what, int line)
{
    if (!ok) {
        fprintf(stderr, "line %d: %s\n", line, what);
        failed = 1;
    }
}

typedef struct {
    u32 words;
    u32 par_b, par_l, cst_b, cst_l, res_b, res_l;
} shape;

#define BIG (DSP_IMG_HEAD + DSP_IMG_WORDS_MAX * DSP_IMG_ROW + DSP_IMG_WIN_WRITE + DSP_IMG_ROW)
static u8 img[BIG + 64] __attribute__((aligned(64)));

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

static u32 size_of(const shape *s)
{
    return DSP_IMG_HEAD + s->words * DSP_IMG_ROW + ((s->cst_b + DSP_IMG_ROW - 1) & ~(DSP_IMG_ROW - 1u));
}

/* The CRC-32 of the whole file with zero in its field, written into it */
static void seal(u8 *b, u32 size)
{
    put32(b + 0x24, 0);
    put32(b + 0x24, crc32_update(0, b, size));
}

/* An image of the shape into b: the head, rows of 40 bytes of a pattern and 24 zeros, the constants, the padding */
static u32 build(u8 *b, const shape *s)
{
    u32 size = size_of(s), i, k;

    memset(b, 0, size);
    put32(b, DSP_IMG_MAGIC);
    put16(b + 0x04, DSP_IMG_FORMAT);
    put16(b + 0x06, DSP_IMG_HEAD);
    put32(b + 0x08, s->words);
    put16(b + 0x0c, DSP_IMG_ROW);
    put16(b + 0x0e, DSP_IMG_WORD);
    put16(b + 0x10, s->par_b);
    put16(b + 0x12, s->par_l);
    put16(b + 0x14, s->cst_b);
    put16(b + 0x16, s->cst_l);
    put16(b + 0x18, s->res_b);
    put16(b + 0x1a, s->res_l);
    put32(b + 0x1c, 99);
    put32(b + 0x20, DSP_IMG_LINTED);
    memcpy(b + 0x28, "test-image", 10);
    put16(b + 0x38, 1);
    put16(b + 0x3a, 100);
    for (i = 0; i < s->words; i++)
        for (k = 0; k < DSP_IMG_WORD; k++)
            b[DSP_IMG_HEAD + i * DSP_IMG_ROW + k] = (u8)(i * 7 + k + 1);
    for (k = 0; k < s->cst_b; k++)
        b[DSP_IMG_HEAD + s->words * DSP_IMG_ROW + k] = (u8)(k ^ 0x5a);
    seal(b, size);
    return size;
}

static const shape GOOD = {15, 16, 0, 32, 0x100, 4, 0x1f00};

/* The answer for an image of the shape, with the head's 16-bit field at off changed to v (off 0 - none) */
static int parse_with(const shape *s, u32 off, u32 v, int reseal)
{
    dsp_image im;
    u32 size = build(img, s);

    if (off)
        put16(img + off, v);
    if (reseal)
        seal(img, size);
    return dsp_image_parse(img, size, &im);
}

static int parse_shape(const shape *s)
{
    return parse_with(s, 0, 0, 0);
}

static void test_good(void)
{
    dsp_image im;
    u32 size = build(img, &GOOD);
    shape s;

    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_OK);
    CHECK(im.size == size && size == 64 + 15 * 64 + 64);
    CHECK(im.rows == img + 64 && im.consts == img + 64 + 15 * 64);
    CHECK(im.h.words == 15 && im.h.param_bytes == 16 && im.h.const_local == 0x100 && im.h.result_local == 0x1f00);
    CHECK(im.h.est_us == 99 && im.h.flags == DSP_IMG_LINTED && im.h.deadline_ms == 100 && im.h.lint == 1);
    CHECK(!memcmp(im.h.name, "test-image\0\0\0\0\0\0", 16));
    /* no constants: no block after the rows */
    s = GOOD;
    s.cst_b = 0;
    size = build(img, &s);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_OK && !im.consts && im.size == 64 + 15 * 64);
    /* no parameters and no result */
    s.par_b = s.res_b = 0;
    CHECK(parse_shape(&s) == DSP_IMG_OK);
}

static void test_size(void)
{
    dsp_image im;
    u32 size = build(img, &GOOD);

    CHECK(dsp_image_parse(img, 0, &im) == DSP_IMG_SHORT);
    CHECK(dsp_image_parse(img, DSP_IMG_HEAD - 1, &im) == DSP_IMG_SHORT);
    CHECK(dsp_image_parse(img, DSP_IMG_HEAD, &im) == DSP_IMG_SHORT);
    CHECK(dsp_image_parse(img, size - 1, &im) == DSP_IMG_SHORT);
    CHECK(dsp_image_parse(img, size - DSP_IMG_ROW, &im) == DSP_IMG_SHORT);     /* the constants' row missing */
    /* longer than its head says: bytes past the image would be under no CRC */
    CHECK(dsp_image_parse(img, size + 1, &im) == DSP_IMG_SHORT);
    CHECK(dsp_image_parse(img, size + DSP_IMG_ROW, &im) == DSP_IMG_SHORT);
}

static void test_magic_shape(void)
{
    dsp_image im;
    shape s = GOOD;
    u32 size;

    size = build(img, &GOOD);
    img[0] ^= 1;
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_MAGIC_BAD);
    CHECK(parse_with(&GOOD, 0x04, 2, 1) == DSP_IMG_MAGIC_BAD);                /* format 2 */
    CHECK(parse_with(&GOOD, 0x04, 0, 1) == DSP_IMG_MAGIC_BAD);
    CHECK(parse_with(&GOOD, 0x06, 32, 1) == DSP_IMG_SHAPE);                   /* head */
    CHECK(parse_with(&GOOD, 0x06, 128, 1) == DSP_IMG_SHAPE);
    CHECK(parse_with(&GOOD, 0x0c, 32, 1) == DSP_IMG_SHAPE);                   /* row */
    CHECK(parse_with(&GOOD, 0x0e, 41, 1) == DSP_IMG_SHAPE);                   /* word */
    CHECK(parse_with(&GOOD, 0x0e, 64, 1) == DSP_IMG_SHAPE);
    s.words = 1;
    CHECK(parse_shape(&s) == DSP_IMG_OK);
    CHECK(parse_with(&s, 0x08, 0, 1) == DSP_IMG_SHAPE);                       /* no words */
    /* more than 8192 words: refused before the size is looked at (the head's words' high half too) */
    size = build(img, &GOOD);
    put32(img + 0x08, DSP_IMG_WORDS_MAX + 1);
    seal(img, size);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_SHAPE);
    put32(img + 0x08, 0x10000 + 15);
    seal(img, size);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_SHAPE);
}

static void test_crc(void)
{
    dsp_image im;
    u32 size = build(img, &GOOD);

    img[0x24] ^= 1;                                                            /* the field itself */
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_CRC);
    size = build(img, &GOOD);
    img[0x30] ^= 0x80;                                                         /* the name */
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_CRC);
    size = build(img, &GOOD);
    img[64 + 3 * 64 + 5] ^= 1;                                                 /* a program word */
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_CRC);
    size = build(img, &GOOD);
    img[size - 1] ^= 1;                                                        /* the constants' padding */
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_CRC);
    size = build(img, &GOOD);
    img[0x3c] = 1;                                                             /* reserved: under the CRC as well */
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_CRC);
}

static void test_row_tail(void)
{
    dsp_image im;
    u32 size = build(img, &GOOD);

    img[64 + 40] = 1;                                                          /* row 0, byte 40 */
    seal(img, size);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_ROW_TAIL);
    size = build(img, &GOOD);
    img[64 + 14 * 64 + 63] = 0x80;                                             /* the last row's last byte */
    seal(img, size);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_ROW_TAIL);
    size = build(img, &GOOD);
    img[64 + 14 * 64 + 39] = 0;                                                /* byte 39 is the word's */
    seal(img, size);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_OK);
}

static int with(u32 par_b, u32 par_l, u32 cst_b, u32 cst_l, u32 res_b, u32 res_l)
{
    shape s = {15, par_b, par_l, cst_b, cst_l, res_b, res_l};

    return parse_shape(&s);
}

static void test_layout(void)
{
    /* the parameters: in words, inside 0x1700 */
    CHECK(with(16, 2, 0, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(6, 0, 0, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(16, 0x1700 - 16, 0, 0, 0, 0) == DSP_IMG_OK);
    CHECK(with(16, 0x1700 - 12, 0, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0x1700, 0, 0, 0, 0, 0) == DSP_IMG_OK);
    CHECK(with(0x1704, 0, 0, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0x1700, 0, 0, 0, 0) == DSP_IMG_OK);                          /* nothing, at the very end */
    CHECK(with(0, 0x1704, 0, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(4, 0xfffc, 0, 0, 0, 0) == DSP_IMG_LAYOUT);                      /* no wrap of the end */
    /* the constants: the same */
    CHECK(with(0, 0, 32, 2, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 30, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0x1700, 0, 0, 0) == DSP_IMG_OK);
    CHECK(with(0, 0, 0x100, 0x1600, 0, 0) == DSP_IMG_OK);
    CHECK(with(0, 0, 0x100, 0x1604, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0x1704, 0, 0, 0) == DSP_IMG_LAYOUT);
    /* the result: in words, inside 8 KB, at most 256 bytes */
    CHECK(with(0, 0, 0, 0, 256, 0x2000 - 256) == DSP_IMG_OK);
    CHECK(with(0, 0, 0, 0, 256, 0x2000 - 252) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0, 0, 260, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0, 0, 4, 0x1ffe) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0, 0, 2, 0) == DSP_IMG_LAYOUT);
    CHECK(with(0, 0, 0, 0, 4, 0x2000) == DSP_IMG_LAYOUT);
    /* the result may lie over the parameters and the constants: it is read after the run */
    CHECK(with(64, 0, 64, 0x40, 128, 0) == DSP_IMG_OK);
    /* parameters and constants: no overlap, either way round; touching is good */
    CHECK(with(16, 0, 32, 12, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(16, 0x20, 36, 0, 0, 0) == DSP_IMG_LAYOUT);
    CHECK(with(16, 0x10, 4, 0x14, 0, 0) == DSP_IMG_LAYOUT);                   /* the constants inside the parameters */
    CHECK(with(64, 0x20, 0x100, 0, 0, 0) == DSP_IMG_LAYOUT);                  /* the parameters inside the constants */
    CHECK(with(16, 0, 32, 16, 0, 0) == DSP_IMG_OK);
    CHECK(with(16, 32, 32, 0, 0, 0) == DSP_IMG_OK);
    CHECK(with(0, 0x10, 32, 0, 0, 0) == DSP_IMG_OK);                           /* no parameters: no overlap */
}

static void test_edges(void)
{
    dsp_image im;
    shape s = {DSP_IMG_WORDS_MAX, 0x700, 0, 0x1000, 0x700, 256, 0x1f00};
    u32 size = build(img, &s);

    CHECK(size == 64 + 8192 * 64 + 0x1000 && size <= sizeof(img));
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_OK);
    CHECK(im.rows == img + 64 && im.consts == img + 64 + 8192 * 64 && im.size == size);
    /* the window's part filled exactly, the constants padded to a row */
    s.words = 1;
    s.par_b = 0x14;
    s.par_l = 0x16ec;
    s.cst_b = 0x16ec;
    s.cst_l = 0;
    size = build(img, &s);
    CHECK(size == 64 + 64 + 0x1700);
    CHECK(dsp_image_parse(img, size, &im) == DSP_IMG_OK);
}

static void test_errors(void)
{
    int e, k;

    for (e = DSP_IMG_OK; e <= DSP_IMG_LAYOUT; e++) {
        CHECK(dsp_image_error(e) && strcmp(dsp_image_error(e), "?"));
        for (k = DSP_IMG_OK; k < e; k++)
            CHECK(strcmp(dsp_image_error(e), dsp_image_error(k)));
    }
    CHECK(!strcmp(dsp_image_error(DSP_IMG_LAYOUT + 1), "?"));
    CHECK(!strcmp(dsp_image_error(-1), "?"));
}

#ifdef OMK_DEBUG
extern int host_dsp_init, host_dsp_inits, host_dsp_restores;

static int put_file(const char *name, const u8 *b, u32 n)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", host_dir, name);
    f = fopen(path, "wb");
    if (!f)
        return -1;
    if (n && fwrite(b, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    return fclose(f);
}

/* The load from the card: a good image into a block of the arena at 64; refusals free their block (a leak would run
 * the arena dry within the loop); a file longer than the load's buffer; one exactly as long */
static void test_load(void)
{
    dsp_image im;
    void *blk;
    u32 size, i;
    shape s = GOOD;

    size = build(img, &GOOD);
    CHECK(put_file("GOOD.DSP", img, size) == 0);
    CHECK(dsp_image_load("GOOD.DSP", &im, &blk) == 0);
    CHECK(blk && !((uptr)blk & 63) && im.rows == (const u8 *)blk + 64 && im.size == size);
    CHECK(blk && !memcmp(blk, img, size));
    mem_free(blk);
    CHECK(dsp_image_load("NONE.DSP", &im, &blk) == -1 && !blk);
    img[100] ^= 1;
    CHECK(put_file("BAD.DSP", img, size) == 0);
    for (i = 0; i < 40; i++)
        CHECK(dsp_image_load("BAD.DSP", &im, &blk) == -3 && !blk);
    CHECK(put_file("EMPTY.DSP", img, 0) == 0);
    CHECK(dsp_image_load("EMPTY.DSP", &im, &blk) == -3 && !blk);
    /* the image after a good one, longer than its head says */
    size = build(img, &GOOD);
    CHECK(put_file("LONG.DSP", img, size + 4) == 0);
    CHECK(dsp_image_load("LONG.DSP", &im, &blk) == -3 && !blk);
    /* 1023 words fill the load's 64 KB exactly; one byte more is too long */
    s.words = (DSP_IMG_LOAD_MAX - DSP_IMG_HEAD) / DSP_IMG_ROW;
    s.cst_b = 0;
    size = build(img, &s);
    CHECK(size == DSP_IMG_LOAD_MAX);
    CHECK(put_file("FULL.DSP", img, size) == 0);
    CHECK(dsp_image_load("FULL.DSP", &im, &blk) == 0 && blk && im.h.words == s.words);
    mem_free(blk);
    CHECK(put_file("OVER.DSP", img, size + 1) == 0);
    CHECK(dsp_image_load("OVER.DSP", &im, &blk) == -3 && !blk);
    /* still room: nothing leaked */
    size = build(img, &GOOD);
    CHECK(dsp_image_load("GOOD.DSP", &im, &blk) == 0 && blk);
    mem_free(blk);
}

/* The debug bench (dsp_bench): the pattern, the relocation, its refusals, the buffer and parameters it hands the driver,
 * its blocks kept while a request is pending and freed after */
extern int host_dsp_run_rc, host_dsp_runs, host_dsp_pending;
extern u32 host_dsp_outcome;
extern drv_dsp_req host_dsp_last;

static u32 rd32le(const u8 *p)
{
    return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static void test_bench(void)
{
    static const shape K3 = {15, 8, 0x1600, 0, 0, 4, 0x1f00};
    u8 par[12] = {0, 0, 0, 0, 0, 8, 0, 0, 7, 0, 0, 0}, keep[12];
    dsp_bench_req b;
    dsp_bench_out x;
    drv_dsp_res o;
    const u8 *buf, *pb;
    u32 size, i, bad;
    int k;

    CHECK(dsp_pattern(0, 0) == 0 && dsp_pattern(0x100, 0) == 0x9d && dsp_pattern(1, 1) == (1 ^ 0x5b) &&
          dsp_pattern(0x3ff05, 0x29) == ((0x05 ^ (0x3ff * 0x9d & 0xff) ^ (0x29 * 0x5b & 0xff)) & 0xff));
    memcpy(keep, par, sizeof(par));
    CHECK(dsp_relocate(par, 12, 1u << 3, 0x1000) == -1 && !memcmp(par, keep, 12));   /* word 3 past 12 bytes */
    CHECK(dsp_relocate(par, 10, 1, 0x1000) == -1 && !memcmp(par, keep, 12));
    CHECK(dsp_relocate(par, 12, 3, 0xa3500000u) == 0 && rd32le(par) == 0xa3500000u && rd32le(par + 4) == 0xa3500800u &&
          rd32le(par + 8) == 7);
    CHECK(dsp_relocate(par, 12, 0, 0x1000) == 0 && rd32le(par) == 0xa3500000u);
    memcpy(par, keep, sizeof(par));

    size = build(img, &K3);
    CHECK(put_file("K3.DSP", img, size) == 0);
    memset(&b, 0, sizeof(b));
    b.path = "K3.DSP";
    b.par = par;
    b.par_len = 8;
    b.buf_bytes = 0x1000;
    b.fill = DSP_FILL_PATTERN;
    b.seed = 0x29;
    b.reloc = 3;
    b.wait_ms = 100;
    /* refusals: nothing reaches the driver */
    host_dsp_runs = 0;
    b.buf_bytes = 100;
    CHECK(dsp_bench(&b, &o, &x) == -9);
    b.buf_bytes = DSP_BUF_MAX + 64;
    CHECK(dsp_bench(&b, &o, &x) == -9);
    b.buf_bytes = 0x1000;
    b.fill = 2;
    CHECK(dsp_bench(&b, &o, &x) == -9);
    b.fill = DSP_FILL_PATTERN;
    b.seed = 256;
    CHECK(dsp_bench(&b, &o, &x) == -9);
    b.seed = 0x29;
    b.buf_bytes = 0;
    CHECK(dsp_bench(&b, &o, &x) == -9);     /* a relocation without a buffer */
    b.buf_bytes = 0x1000;
    b.par_len = 4;
    CHECK(dsp_bench(&b, &o, &x) == -8);     /* not the image's 8 bytes */
    b.par_len = 12;
    CHECK(dsp_bench(&b, &o, &x) == -8);
    b.par_len = 8;
    b.reloc = 1u << 2;
    CHECK(dsp_bench(&b, &o, &x) == -8);     /* word 2 past the 8 bytes */
    b.reloc = 3;
    b.path = 0;
    CHECK(dsp_bench(&b, &o, &x) == -9);     /* the safe program takes no buffer */
    b.buf_bytes = 0;
    b.reloc = 0;
    CHECK(dsp_bench(&b, &o, &x) == -8);     /* ... nor parameters */
    CHECK(host_dsp_runs == 0);

    /* posted: the request the driver gets, the buffer's fill, the parameters relocated */
    b.path = "K3.DSP";
    b.buf_bytes = 0x1000;
    b.reloc = 3;
    host_dsp_run_rc = 0;
    host_dsp_outcome = DRV_DSP_OK;
    host_dsp_pending = 0;
    CHECK(dsp_bench(&b, &o, &x) == 0 && host_dsp_runs == 1);
    buf = x.buf;
    pb = x.par;
    CHECK(buf && !((uptr)buf & 63) && x.buf_bytes == 0x1000 && pb && !((uptr)pb & 63) && x.par_bytes == 8);
    for (i = bad = 0; buf && i < 0x1000; i++)
        bad += buf[i] != dsp_pattern(i, 0x29);
    CHECK(bad == 0);
    CHECK(pb && rd32le(pb) == (u32)(uptr)buf && rd32le(pb + 4) == (u32)(uptr)buf + 0x800);
    CHECK(!memcmp(par, keep, 8));           /* the computer's bytes are not changed: the block is a copy */
    CHECK(host_dsp_last.par == (u32)(uptr)pb && host_dsp_last.par_bytes == 8 && host_dsp_last.par_local == 0x1600 &&
          host_dsp_last.res_local == 0x1f00 && host_dsp_last.res_words == 1 && !(host_dsp_last.prog & 63) &&
          host_dsp_last.wait_ms == 100);
    /* a byte fill */
    b.fill = DSP_FILL_BYTE;
    b.seed = 0xee;
    CHECK(dsp_bench(&b, &o, &x) == 0);
    buf = x.buf;
    CHECK(buf && buf[0] == 0xee && buf[0xfff] == 0xee);
    /* a request pending: the next probe is refused, the blocks stay as they are */
    host_dsp_pending = 1;
    k = host_dsp_runs;
    CHECK(dsp_bench(&b, &o, &x) == -7 && host_dsp_runs == k && !x.buf);
    CHECK(buf[0] == 0xee && buf[0x800] == 0xee);
    host_dsp_pending = 0;
    /* the driver refuses (not posted): the blocks go at once; answered: they go at the next probe. 40 of the largest
     * buffer in a row would not fit if one were kept */
    b.buf_bytes = DSP_BUF_MAX;
    b.fill = DSP_FILL_PATTERN;
    host_dsp_run_rc = -4;
    for (k = 0; k < 40; k++)
        CHECK(dsp_bench(&b, &o, &x) == -4 && !x.buf);
    host_dsp_run_rc = 0;
    for (k = 0; k < 40; k++)
        CHECK(dsp_bench(&b, &o, &x) == 0 && x.buf);
    host_dsp_run_rc = -2;
}

/* The start and the power steps: the driver's init once a start; the stock setter given back only by a started service */
static void test_start(void)
{
    host_dsp_init = -5;
    dsp_start();
    CHECK(host_dsp_inits == 1);
    dsp_power(1);
    CHECK(host_dsp_restores == 0);
    host_dsp_init = 0;
    dsp_start();
    CHECK(host_dsp_inits == 2);
    dsp_power(1);
    dsp_power(2);
    CHECK(host_dsp_restores == 2);
}

/* [core] dsp_service = off: the driver is not asked */
static void test_off(void)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/OMKIT.INI", host_dir);
    f = fopen(path, "wb");
    CHECK(f != 0);
    if (!f)
        return;
    fputs("[core]\r\ndsp_service = off\r\n", f);
    fclose(f);
    CHECK(cfg_load() == 1);
    dsp_start();
    dsp_power(1);
    CHECK(host_dsp_inits == 0 && host_dsp_restores == 0);
    remove(path);
    CHECK(cfg_load() == 0);                 /* the sample again: the service on by default */
}
#endif

int main(int argc, char **argv)
{
    host_dir = argc > 1 ? argv[1] : ".";
    test_good();
    test_size();
    test_magic_shape();
    test_crc();
    test_row_tail();
    test_layout();
    test_edges();
    test_errors();
#ifdef OMK_DEBUG
    mem_init();
    log_setup(0, OMK_LOG_DEBUG);
    test_load();
    test_bench();
    test_off();                             /* before the start: dsp_start runs once a boot, its state stays */
    test_start();
#endif
    if (!failed)
        puts("ok");
    return failed;
}
