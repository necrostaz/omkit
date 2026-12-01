/* Host test of the lens (both builds): the lens table's check (src/core/lens.c, lens_table_parse, lens_table_find), the
 * parameter blocks of the engine's programs (src/platform/om5m2/fw1100/lensjob.h), and the lens's start and choice
 * (lens_setup, lens_list, lens_look) with the tables and the programs on a "card" and a stand-in for the driver. The
 * tables are built here field by field as the computer's tool writes them (OLNS: the head of 32 bytes, records of 16).
 * Run as test_lens <dir standing for the card>; prints "ok", or what failed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "omk_types.h"
#include "omk_core.h"
#include "omk_dsp.h"
#include "omk_lens.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_drv.h"
#include "host_drv.h"
#include "lensjob.h"

static int failed;

#define CHECK(c) check((c) != 0, #c, __LINE__)

static void check(int ok, const char *what, int line)
{
    if (!ok) {
        fprintf(stderr, "line %d: %s\n", line, what);
        failed = 1;
    }
}

/* ---- stand-ins of what lens.c calls outside the host's core ---- */

void modules_power(u32 event);              /* power.c's call into module.c, not in this program */
void modules_power(u32 event)
{
    (void)event;
}

static u32 width = 648;                     /* the optics layer's width the test gives */
u32 optics_layer_width(void)
{
    return width;
}

/* the driver's side: host_drv.c's stand-ins */
#define look_on host_look_active
#define got_prog host_lens_prog
#define progs_calls host_lens_progs_calls
#define progs_have host_lens_progs_have
#define got_set host_lens_set
#define sets_given host_lens_sets
#define lens_now_set host_lens_now

/* ---- an OLNS table as the computer's tool (tables.py) packs it ---- */

static u32 put16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    return 2;
}

static void put32(u8 *p, u32 v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* A record of mode attenuate with L levels and J bases (M1: L 7, J 2 - 304 bytes), its fields filled with a pattern */
static u32 make_rec(u8 *p, u32 n10, u32 w, u32 mode, u32 L, u32 J)
{
    u32 n = LENS_REC_HEAD, i;

    if (J)
        n += 2 * 3 * J * (L + 1) + 2 * 3 * J;
    n += 2 * 17 + 2 * 3 * 17 + 30 + (mode == 2 ? 486 : 0);
    n = (n + 15) & ~15u;
    memset(p, 0, n);
    put16(p, n);
    put16(p + 2, n10);
    put16(p + 4, w);
    p[6] = (u8)mode;
    p[7] = (u8)L;
    p[8] = (u8)J;
    for (i = LENS_REC_HEAD; i < n; i++)
        p[i] = (u8)(i * 7 + n10);
    return n;
}

/* A table of the records (n10[i], widths[i]); its bytes */
static u32 make_table(u8 *b, const char *name, const u32 *n10, const u32 *w, u32 n)
{
    u32 off = LENS_HEAD, i;

    memset(b, 0, LENS_HEAD);
    memcpy(b, "OLNS", 4);
    put16(b + 4, 1);
    put16(b + 6, n);
    strncpy((char *)b + 8, name, 16);
    put16(b + 24, 56);
    for (i = 0; i < n; i++)
        off += make_rec(b + off, n10[i], w[i], 1, 7, 2);
    put32(b + 28, crc32_update(0, b + LENS_HEAD, off - LENS_HEAD));
    return off;
}

static void recrc(u8 *b, u32 len)
{
    put32(b + 28, crc32_update(0, b + LENS_HEAD, len - LENS_HEAD));
}

static const u32 N4[4] = {56, 60, 70, 80};
static const u32 W4[4] = {648, 648, 648, 648};

static void test_table(void)
{
    static u8 b[8192];
    lens_table t;
    u32 len, w8[8], n8[8], i;

    len = make_table(b, "monocle", N4, W4, 4);
    CHECK(len == LENS_HEAD + 4 * 304);                 /* M1's record: 304 bytes (73 §6) */
    CHECK(lens_table_parse(b, len, &t) == LENS_OK);
    CHECK(t.n == 4 && !strcmp(t.name, "monocle") && t.n0 == 56);
    CHECK(t.rec[0].off == 32 && t.rec[0].bytes == 304 && t.rec[3].off == 32 + 3 * 304);
    CHECK(t.rec[2].n10 == 70 && t.rec[2].width == 648 && t.rec[2].mode == 1 && t.rec[2].levels == 7 && t.rec[2].bases == 2);
    CHECK(lens_table_find(&t, 70, 648) == 2 && lens_table_find(&t, 70, 1296) == -1 && lens_table_find(&t, 90, 648) == -1);
    /* two widths of each f-number: the find takes the width too */
    for (i = 0; i < 8; i++) {
        n8[i] = N4[i % 4];
        w8[i] = i < 4 ? 648 : 1296;
    }
    len = make_table(b, "kolosov", n8, w8, 8);
    CHECK(lens_table_parse(b, len, &t) == LENS_OK && lens_table_find(&t, 60, 1296) == 5);
    /* refusals */
    len = make_table(b, "monocle", N4, W4, 4);
    CHECK(lens_table_parse(b, 31, &t) == LENS_E_SHORT);
    CHECK(lens_table_parse(b, len - 16, &t) != LENS_OK);       /* cut: the CRC or the length */
    b[len] = 0;
    recrc(b, len + 16);
    CHECK(lens_table_parse(b, len + 16, &t) != LENS_OK);       /* bytes past the records */
    len = make_table(b, "monocle", N4, W4, 4);
    b[3] = 'X';
    CHECK(lens_table_parse(b, len, &t) == LENS_E_MAGIC);
    b[3] = 'S';
    put16(b + 4, 2);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_MAGIC);       /* version 2 */
    put16(b + 4, 1);
    put16(b + 6, 0);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_COUNT);
    put16(b + 6, LENS_RECS + 1);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_COUNT);
    put16(b + 6, 4);
    b[100] ^= 1;
    CHECK(lens_table_parse(b, len, &t) == LENS_E_CRC);
    b[100] ^= 1;
    put16(b + 32, 296);                                       /* a record's length not a multiple of 16 ... */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) != LENS_OK);
    put16(b + 32, 288);                                       /* ... and shorter than its L and J need */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) != LENS_OK);
    len = make_table(b, "monocle", N4, W4, 4);
    b[32 + 6] = 3;                                            /* no mode 3 */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    len = make_table(b, "monocle", N4, W4, 4);
    put16(b + 32 + 4, 0);                                     /* no width */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    CHECK(strcmp(lens_table_error(LENS_E_CRC), lens_table_error(LENS_E_REC)) && !strcmp(lens_table_error(99), "?"));
}

/* ---- the parameter blocks ---- */

static u32 le32(const u8 *r)
{
    return (u32)r[0] | (u32)r[1] << 8 | (u32)r[2] << 16 | (u32)r[3] << 24;
}

static void test_blocks(void)
{
    static u32 par[0x1700 / 4];
    u8 rec[304];
    lj_job j;
    u32 i, y0, rows, ok;

    for (i = 0; i < sizeof(rec); i++)
        rec[i] = (u8)(i * 13 + 1);
    memset(&j, 0, sizeof(j));
    j.frame.bus = 0xcde18480u;              /* the still of card146 */
    j.frame.w = 5184;
    j.frame.h = 3888;
    j.frame.row = 10368;
    j.layer.bus = 0xcc000000u;
    j.layer.w = 1296;
    j.layer.h = 972;
    j.layer.row = 5184;
    j.flags = 0x00240001u;
    j.band = 389;
    /* L1: the whole picture, the record after the head of 128 bytes, zeros to the block's end, nothing past it */
    j.kind = LJ_CELLS;
    memset(par, 0xee, sizeof(par));
    CHECK(lj_block(par, 1024, &j, rec, sizeof(rec)) == LJ_OK);
    CHECK(par[0] == 0x4c534e31u && par[1] == LJ_VERSION && par[2] == j.frame.bus && par[3] == (5184u | 3888u << 16));
    CHECK(par[4] == 10368 && par[5] == j.layer.bus && par[6] == (1296u | 972u << 16) && par[7] == 5184 && !par[8] &&
          !par[9] && par[10] == (0u | 3888u << 16) && par[11] == (0u | 1u << 16) && par[12] == 0x00240001u);
    CHECK(!par[13] && !par[14] && par[15] == 304);
    for (i = 16, ok = 1; i < 32; i++)
        ok &= par[i] == 0;
    for (i = 0; i < 304 / 4; i++)           /* the record by words, little-endian */
        ok &= par[32 + i] == le32(rec + 4 * i);
    for (i = (128 + 304) / 4; i < 1024 / 4; i++)
        ok &= par[i] == 0;
    CHECK(ok && par[1024 / 4] == 0xeeeeeeeeu);
    /* K: band 9 of 389 rows - the last, 387 rows; its border area */
    j.kind = LJ_KERNEL;
    j.k = 9;
    j.work = 0xa3500000u;
    j.work_bytes = 0x1a000;
    CHECK(lj_block(par, 1024, &j, rec, sizeof(rec)) == LJ_OK);
    CHECK(par[0] == 0x4c534e4bu && par[8] == 0xa3500000u && par[9] == 0x1a000 && par[10] == (3501u | 387u << 16) &&
          par[11] == (9u | 10u << 16));
    j.k = 10;
    CHECK(lj_block(par, 1024, &j, rec, sizeof(rec)) == LJ_E_SHAPE);   /* no such band */
    CHECK(lj_bands(3888, 389) == 10 && lj_bands(3888, 0) == 0 && lj_band(3888, 389, 9, &y0, &rows) && y0 == 3501 &&
          rows == 387 && !lj_band(3888, 389, 10, &y0, &rows));
    /* the grain: no record, no layer; its gain and strength, the texture */
    j.kind = LJ_GRAIN;
    j.k = 0;
    j.work = 0;
    j.grain = 300 | 2u << 16;
    j.texture = 0;
    CHECK(lj_block(par, LJ_HEAD, &j, 0, 0) == LJ_OK && par[0] == 0x4c534e47u && !par[5] && par[13] == (300u | 2u << 16) &&
          !par[15]);
    /* L2: the work buffer 0x10A0 */
    j.kind = LJ_LAYER;
    j.work = 0xcc475d00u;
    j.work_bytes = 26873856;
    CHECK(lj_block(par, 1024, &j, rec, sizeof(rec)) == LJ_OK && par[0] == 0x4c534e4cu && par[8] == 0xcc475d00u &&
          par[9] == 26873856 && !par[13]);
    /* refusals write nothing */
    memset(par, 0xee, sizeof(par));
    CHECK(lj_block(par, 128 + 300, &j, rec, 304) == LJ_E_SIZE);       /* the record does not fit */
    CHECK(lj_block(par, 1024, &j, rec, 302) == LJ_E_SIZE);            /* not in words */
    CHECK(lj_block(par, 1024, &j, 0, 0) == LJ_E_SIZE);                /* L2 without a record */
    CHECK(lj_block(par, 0x1704, &j, rec, 304) == LJ_E_SIZE);          /* past the window */
    j.layer.row = 1280 * 4;
    CHECK(lj_block(par, 1024, &j, rec, 304) == LJ_E_SHAPE);           /* a row shorter than the width */
    j.layer.row = 5184;
    j.frame.bus = 0;
    CHECK(lj_block(par, 1024, &j, rec, 304) == LJ_E_SHAPE);
    j.frame.bus = 0xcde18480u;
    j.kind = LJ_KINDS;
    CHECK(lj_block(par, 1024, &j, rec, 304) == LJ_E_SHAPE);
    CHECK(par[0] == 0xeeeeeeeeu);
}

/* ---- the start and the choice, with the files on the "card" ---- */

/* The log on the "card" so far */
static const char *host_logtext(void)
{
    static char t[65536];
    char path[512];
    FILE *f;
    size_t n;

    log_flush();
    snprintf(path, sizeof(path), "%s/LOG/CORE.LOG", host_dir);
    t[0] = 0;
    f = fopen(path, "rb");
    if (!f)
        return t;
    n = fread(t, 1, sizeof(t) - 1, f);
    t[n] = 0;
    fclose(f);
    return t;
}

static void host_mkdir(const char *path)
{
#ifdef _WIN32
    mkdir(path);
#else
    mkdir(path, 0777);
#endif
}

static int put_file(const char *dir, const char *name, const u8 *b, u32 n)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", host_dir, dir);
    host_mkdir(path);
    snprintf(path, sizeof(path), "%s/%s/%s", host_dir, dir, name);
    f = fopen(path, "wb");
    if (!f)
        return -1;
    if (n && fwrite(b, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    return fclose(f);
}

/* A .DSP image (omk_dsp.h) of `words` words taking par_bytes of parameters at 0x100 */
static u32 make_image(u8 *b, u32 words, u32 par_bytes)
{
    u32 n = DSP_IMG_HEAD + words * DSP_IMG_ROW, i;

    memset(b, 0, n);
    put32(b, DSP_IMG_MAGIC);
    put16(b + 4, DSP_IMG_FORMAT);
    put16(b + 6, DSP_IMG_HEAD);
    put32(b + 8, words);
    put16(b + 0x0c, DSP_IMG_ROW);
    put16(b + 0x0e, DSP_IMG_WORD);
    put16(b + 0x10, par_bytes);
    put16(b + 0x12, 0x100);
    memcpy(b + 0x28, "LENS", 4);
    for (i = 0; i < words; i++)
        b[DSP_IMG_HEAD + i * DSP_IMG_ROW] = (u8)(i + 1);
    put32(b + 0x24, 0);
    put32(b + 0x24, crc32_update(crc32_update(crc32_update(0, b, 0x24), "\0\0\0\0", 4), b + 0x28, n - 0x28));
    return n;
}

static void test_start(void)
{
    static u8 b[8192];
    static const u32 W1296[4] = {1296, 1296, 1296, 1296};
    char names[OMK_LENS_TYPES][OMK_LENS_NAME];
    omk_mod m, other;
    u32 len, k;

    memset(&m, 0, sizeof(m));
    memset(&other, 0, sizeof(other));
    m.state = MOD_LOADING;
    other.state = MOD_LOADING;
    host_dsp_init = 0;
    len = make_table(b, "monocle", N4, W1296, 4);
    CHECK(put_file("LENS", "MONOCLE.LNS", b, len) == 0);
    {
        static const u32 n2[2] = {70, 80}, w2[2] = {1296, 648};

        len = make_table(b, "kolosov", n2, w2, 2);     /* f/7 at 1296 alone of its variants (f/8 at another width) */
        CHECK(put_file("LENS", "KOLOSOV.LNS", b, len) == 0);
    }
    len = make_image(b, 4, LJ_HEAD + 304);
    CHECK(put_file("DSP", "LENSC.DSP", b, len) == 0);
    CHECK(put_file("DSP", "LENSL.DSP", b, len) == 0);
    len = make_image(b, 3, LJ_HEAD + 304 - 4);         /* the kernel's program takes too few bytes: not used */
    CHECK(put_file("DSP", "LENSK.DSP", b, len) == 0);
    len = make_image(b, 2, LJ_HEAD);                   /* the grain's: no record */
    CHECK(put_file("DSP", "LENSG.DSP", b, len) == 0);
    lens_setup();
    CHECK(host_dsp_inits == 1);                         /* the service started by the lens (a release build's way) */
    CHECK(progs_calls == 1 && host_lens_width == 1296);
    CHECK(progs_have == (1u << DRV_LENS_CELLS | 1u << DRV_LENS_GRAIN | 1u << DRV_LENS_LAYER));
    for (k = 0; k < DRV_LENS_PROGS; k++)
        if (progs_have >> k & 1)
            CHECK(got_prog[k].prog && !(got_prog[k].prog & 63) && got_prog[k].par && !(got_prog[k].par & 63) &&
                  got_prog[k].par_local == 0x100 && got_prog[k].wait_ms == 1000);   /* no estimate in the head */
    CHECK(got_prog[DRV_LENS_LAYER].par_bytes == LJ_HEAD + 304 && got_prog[DRV_LENS_GRAIN].par_bytes == LJ_HEAD);
    /* monocle's four, kolosov's f/7 (set 1 + 4 + 2 = 7) */
    CHECK(sets_given == (0xfu | 1u << 6));
    CHECK(!strcmp(got_set[2].name, "monocle f/7") && got_set[2].rec_bytes == 304 && !strcmp(got_set[6].name, "kolosov f/7"));
    CHECK(got_set[2].rec && got_set[2].rec != got_set[3].rec);    /* (a u32 on the camera: not read back on a 64-bit host) */
    CHECK(strstr(host_logtext(), "lens: kolosov (KOLOSOV.LNS, 'kolosov', 2 records): 1 of 4 variants"));
    CHECK(strstr(host_logtext(), "LENSK.DSP takes 428 bytes of parameters, the lens needs 432: not used"));
    CHECK(strstr(host_logtext(), "lens: 2 types, layer 1296 wide; the kernel off (no program: the layer alone), the grain "
                                 "by the engine after the kernel"));
    /* the owner: the first caller in its module_init; another module gets nothing after it. The look's lens item gets the
     * types once, at the first call; its refusal is logged, the types stay the owner's */
    k = host_lens_item_calls;
    host_lens_item_rc = -3;
    CHECK(lens_list(&m, names, OMK_LENS_TYPES) == 2 && !strcmp(names[0], "monocle") && !strcmp(names[1], "kolosov"));
    CHECK(host_lens_item_calls == k + 1 && host_lens_items == 2 && !strcmp(host_lens_item[0], "monocle") &&
          !strcmp(host_lens_item[1], "kolosov"));
    CHECK(strstr(host_logtext(), "lens: the look's column has no lens item, code -3"));
    host_lens_item_rc = 0;
    CHECK(lens_list(&m, names, OMK_LENS_TYPES) == 2 && host_lens_item_calls == k + 1);
    CHECK(lens_list(&other, names, OMK_LENS_TYPES) == 0 && host_lens_item_calls == k + 1);
    /* the choice: a set while the look is on, none while it is off or for a variant without a record; the grain told */
    k = host_grain_changes;
    CHECK(lens_look(5, 0, 3) == 0 && lens_now_set == 3 && lens_active() && lens_grain() && host_grain_changes == k + 1);
    CHECK(lens_look(5, 1, 3) == 0 && lens_now_set == 7);
    CHECK(lens_look(5, 1, 4) == 0 && lens_now_set == 0 && !lens_active() && !lens_grain());   /* no record at 1296 */
    CHECK(lens_look(5, 2, 1) == -1 && lens_look(5, 0, 5) == -1);
    CHECK(lens_look(5, 0, 1) == 0 && lens_now_set == 1);
    look_on = 0;
    lens_service();
    CHECK(lens_now_set == 0);
    look_on = 1;
    lens_service();
    CHECK(lens_now_set == 1 && strstr(host_logtext(), "lens: monocle f/5.6 on the look's stills (entry 6)"));
    CHECK(lens_look(5, 0, 0) == 0 && lens_now_set == 0);
}

int main(int argc, char **argv)
{
    host_dir = argc > 1 ? argv[1] : ".";
    test_table();
    test_blocks();
    mem_init();
    cfg_load();
    omk_dir(LOG_DIR);
    log_setup(1, OMK_LOG_DEBUG);
    test_start();
    if (!failed)
        puts("ok");
    return failed != 0;
}
