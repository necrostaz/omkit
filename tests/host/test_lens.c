/* Host test of the lens (both builds): the lens table's check (src/core/lens.c, lens_table_parse, lens_table_find), the
 * lens's containers (src/core/include/omk_lensc.h: lc_check), the jobs' parameter blocks and the tables' block of the
 * engine's programs (src/platform/om5m2/fw1100/lensjob.h, lenstab.h), and the lens's start and choice (lens_setup,
 * lens_list, lens_look) with the tables and the containers on a "card" and a stand-in for the driver. The tables and
 * the containers are built here field by field as the computer's tools write them (OLNS: the head of 32 bytes, records
 * of 16; OMKC: docs/formats/dsp.md; on the card packed, format 2, by lz4_enc.h). The tables' values against the tools' are checked byte for byte elsewhere, with the
 * tools themselves; here: their shapes, the edges and a few values worked out by hand.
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
#include "omk_isp.h"
#include "host_drv.h"
#include "omk_lensc.h"
#include "omk_gmask.h"
#include "lensjob.h"
#include "lenstab.h"
#include "lz4_enc.h"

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
#define got host_lens_progs
#define progs_calls host_lens_progs_calls
#define progs_have host_lens_progs_have
#define got_set host_lens_set
#define sets_given host_lens_sets
#define lens_now_set host_lens_now
extern u8 host_look_str[2];                 /* the look's strengths (look_optics_now, look_optics_chosen) */
extern int host_look_str_on;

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
    if (mode == LENS_MODE_RAW)              /* the lens on the mosaic: the head's 16 bytes more, L <= 3 levels of 17 */
        n = LENS_REC_HEAD + 16 + 2 * (3 * L * 17 + 4 * 17 + 15);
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
    b[32 + 6] = 3;                                            /* mode raw: no bases */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    len = make_table(b, "monocle", N4, W4, 4);
    b[32 + 6] = 4;                                            /* no mode 4 */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    /* a record of mode raw (the lens on the mosaic, 1312 wide) after the others: read, the others' as they were */
    len = make_table(b, "monocle", N4, W4, 4);
    len += make_rec(b + len, 56, 1312, LENS_MODE_RAW, 3, 0);
    put16(b + 6, 5);
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_OK && t.n == 5 && t.rec[4].mode == LENS_MODE_RAW && t.rec[4].bytes == 512);
    CHECK(lens_table_find(&t, 56, 1312) == 4 && lens_table_find(&t, 56, 648) == 0);
    b[len - 512 + 7] = 4;                                     /* 4 levels: at most 3 */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    b[len - 512 + 7] = 3;
    b[len - 512 + 8] = 1;                                     /* a base */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    len = make_table(b, "monocle", N4, W4, 4);
    len += make_rec(b + len, 56, 1312, LENS_MODE_RAW, 2, 0);  /* 2 levels: 416 bytes */
    put16(b + 6, 5);
    b[len - 416 + 7] = 3;                                     /* 3 levels in its head: shorter than they need */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    len = make_table(b, "monocle", N4, W4, 4);
    put16(b + 32 + 4, 0);                                     /* no width */
    recrc(b, len);
    CHECK(lens_table_parse(b, len, &t) == LENS_E_REC);
    CHECK(strcmp(lens_table_error(LENS_E_CRC), lens_table_error(LENS_E_REC)) && !strcmp(lens_table_error(99), "?"));
}

/* ---- the parameter blocks ---- */

/* ---- a container (OMKC) as the computer's tool (pack.py) builds it ---- */

typedef struct {
    u32 prog;                               /* the program's number */
    u32 words;                              /* the template's words past the head */
    const u32 *tmpl;
    u32 nfix;
    const u8 (*fix)[4];                     /* u16 word, kind, argument */
    u32 est;
} t_job;

typedef struct {
    u32 kind, arg, first, vectors, extra;
} t_sec;

static u32 pad64(u32 n)
{
    return (n + 63) & ~63u;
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

static void cont_crc(u8 *b, u32 n)
{
    put32(b + LC_H_CRC, 0);
    put32(b + LC_H_CRC, crc32_update(0, b, n));
}

/* A container: programs of 4, 3, .. words, the jobs, the recipe (static sections' data: a pattern), the geometry of a
 * still 5184 x 3888 with a layer 1296 x 972 (layer_w 0 - none); its bytes */
static u32 make_cont(u8 *b, const char *name, u32 progs, const t_job *jobs, u32 nj, const t_sec *secs, u32 ns, u32 tvec,
                     u32 layer_w)
{
    u32 i, k, n, fix = 0, tmpl = 0, at, dir = LC_DIR, fx, tp, tab, data, prog;

    for (k = 0; k < nj; k++) {
        fix += LC_FIX * jobs[k].nfix;
        tmpl += LC_PAR_HEAD + 4 * jobs[k].words;
    }
    fx = dir + LC_PROG * progs + LC_JOB * nj;
    tp = fx + fix;
    tab = pad64(tp + tmpl);
    data = pad64(tab + LC_TAB * ns);
    prog = data;
    for (k = 0; k < ns; k++)
        prog += secs[k].kind == LC_TAB_STATIC ? LC_VEC * secs[k].vectors : 0;
    memset(b, 0, prog + 8 * 64 * progs);
    put32(b, LC_MAGIC);
    put16(b + 4, LC_FORMAT);
    put16(b + 6, LC_HEAD);
    put16(b + LC_H_PROGRAMS, progs);
    put16(b + LC_H_JOBS, nj);
    put32(b + LC_H_DIR, dir);
    put32(b + LC_H_FIXUPS, fx);
    put32(b + LC_H_TEMPLATES, tp);
    put32(b + LC_H_TABLES, tab);
    put32(b + LC_H_FLAGS, 1);
    strncpy((char *)b + LC_H_NAME, name, 16);
    put16(b + LC_H_PARAM_VERSION, LC_PARAM_VERSION);
    put16(b + LC_H_NTABLES, ns);
    put16(b + LC_H_TVECTORS, tvec);
    put16(b + 0x40, 5184);
    put16(b + 0x42, 3888);
    put16(b + 0x44, layer_w);
    put16(b + 0x46, layer_w ? 972 : 0);
    put16(b + 0x48, 4);
    put16(b + 0x4a, 7);
    put32(b + 0x4c, 10368);
    put32(b + 0x50, layer_w ? 5184 : 0);
    put32(b + 0x54, 4096);
    for (k = 0, fix = 0, tmpl = 0; k < nj; k++) {
        u8 *e = b + dir + LC_PROG * progs + LC_JOB * k;

        snprintf((char *)e, 16, "J%u", k);
        put16(e + 16, jobs[k].prog);
        put16(e + 18, 1);
        put32(e + 20, jobs[k].est);
        put16(e + 24, LC_PAR_LOCAL);
        put16(e + 26, LC_PAR_HEAD + 4 * jobs[k].words);
        put32(e + 28, tmpl);
        put16(e + 32, fix);
        put16(e + 34, jobs[k].nfix);
        put16(e + 36, 100);
        for (i = 0; i < jobs[k].nfix; i++)
            memcpy(b + fx + LC_FIX * (fix + i), jobs[k].fix[i], 4);
        for (i = 0; i < jobs[k].words; i++)
            put32(b + tp + tmpl + LC_PAR_HEAD + 4 * i, jobs[k].tmpl[i]);
        fix += jobs[k].nfix;
        tmpl += LC_PAR_HEAD + 4 * jobs[k].words;
    }
    for (k = 0, at = data; k < ns; k++) {
        u8 *e = b + tab + LC_TAB * k;

        e[0] = (u8)secs[k].kind;
        e[1] = (u8)secs[k].arg;
        put16(e + 2, secs[k].first);
        put16(e + 4, secs[k].vectors);
        put16(e + 6, secs[k].extra);
        if (secs[k].kind == LC_TAB_STATIC) {
            put32(e + 8, at);
            for (i = 0; i < LC_VEC * secs[k].vectors; i++)
                b[at + i] = (u8)(i * 5 + 3);
            at += LC_VEC * secs[k].vectors;
        }
    }
    for (k = 0, at = prog; k < progs; k++) {
        n = make_image(b + at, 4 - k % 2, 256);
        put32(b + dir + LC_PROG * k, at);
        put32(b + dir + LC_PROG * k + 4, n);
        put32(b + dir + LC_PROG * k + 8, 4 - k % 2);
        at = pad64(at + n);
    }
    put32(b + LC_H_SIZE, at);
    cont_crc(b, at);
    return at;
}

static const u32 T0[4] = {0x100, 8, 0x40, 64}, T1[4] = {24, 0, 1, 7}, T2[2] = {5, 6};
static const u8 F0[4][4] = {{32, 0, LC_FIX_FRAME, 0}, {33, 0, LC_FIX_LAYER, 0}, {34, 0, LC_FIX_WORK, 0},
                            {35, 0, LC_FIX_TABLES, 0}};
static const u8 F1[3][4] = {{32, 0, LC_FIX_REC16, 0}, {33, 0, LC_FIX_TONE, 0}, {34, 0, LC_FIX_PRESET, 0}};
static const t_job JOBS[3] = {{0, 4, T0, 4, F0, 12000}, {1, 4, T1, 3, F1, 3000}, {0, 2, T2, 0, 0, 0xffffffffu}};
/* every kind of section: 57 vectors, 1 + 1 + 4 x 21 = 86 preset words */
static const t_sec SECS[7] = {{LC_TAB_STATIC, 0, 0, 1, 0}, {LC_TAB_LIN, 0, 1, 4, 0}, {LC_TAB_LOSS, 0, 5, 2, 0},
                              {LC_TAB_INV, 0, 7, 11, 0}, {LC_TAB_HCA, 0, 18, 12, 0}, {LC_TAB_PWL, 1, 30, 6, 0},
                              {LC_TAB_VW, 2, 36, 21, 324}};

static void test_container(void)
{
    static u8 b[16384], c[16384];
    static u32 par[0x1700 / 4], pw[100];
    static u16 tab[57 * 32];
    u8 rec[304];
    u32 n, i, ok;
    lc_info ci;
    lc_job o;
    lj_job j;
    lt_rec r;
    lt_ca a;
    s32 i0, sl[LT_TONE];
    u32 w, sh;

    n = make_cont(b, "LENSC", 2, JOBS, 3, SECS, 7, 57, 1296);
    CHECK(lc_check(b, n, &ci) == LC_OK && ci.programs == 2 && ci.jobs == 3 && ci.presets == 86 && ci.rec_need == 26 &&
          ci.par_max == LC_PAR_HEAD + 16 && ci.words == 7 && ci.est_us == LC_EST_NONE && ci.tables_vectors == 57 &&
          ci.layer_w == 1296 && ci.frame_pitch == 10368 && ci.work_bytes == 4096);
    /* refusals: each a copy with one thing wrong */
#define BAD(at, v, code) do { memcpy(c, b, n); put16(c + (at), (v)); CHECK(lc_check(c, n, &ci) == (code)); } while (0)
    BAD(0, 0x4d4e, LC_E_MAGIC);                                   /* not OMKC */
    BAD(LC_H_PARAM_VERSION, 1, LC_E_MAGIC);                       /* blocks of version 1 */
    BAD(LC_H_SIZE, n - 4, LC_E_SHORT);
    BAD(LC_H_DIR, 0x90, LC_E_DIR);
    BAD(LC_DIR + 0, n & ~63u, LC_E_PROG);                         /* program 0 past the file */
    BAD(LC_DIR + 2 * LC_PROG + 16, 2, LC_E_JOB);                  /* job 0's program 2 of 2 */
    BAD(LC_DIR + 2 * LC_PROG + 24, 0x700, LC_E_JOB);              /* below the window's 0x0800 */
    BAD(LC_DIR + 2 * LC_PROG + 26, 0x1000, LC_E_JOB);             /* past 0x1700 */
    BAD(lc_rd32(b + LC_H_FIXUPS), 31, LC_E_FIX);                  /* a fixup in the head */
    BAD(lc_rd32(b + LC_H_FIXUPS), 36, LC_E_FIX);                  /* past its block */
    BAD(lc_rd32(b + LC_H_FIXUPS) + 2, LC_FIX_END, LC_E_FIX);      /* no such kind */
    BAD(lc_rd32(b + LC_H_FIXUPS) + 4 * 5 + 2, LC_FIX_TONE | 1 << 8, LC_E_FIX);   /* a tone value not known */
    BAD(lc_rd32(b + LC_H_TEMPLATES) + 2 * LC_PAR_HEAD + 16 + 8, 86, LC_E_FIX);   /* job 1: preset word 86 of 86 */
    BAD(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD + 8, 4096, LC_E_FIX);   /* the work area's byte 4096 of 4096 */
    BAD(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD + 12, 57 * 64, LC_E_FIX);   /* the tables' byte 3648 of 3648 */
    BAD(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD + 8, 4095, LC_OK);      /* the work area's last byte */
    BAD(0x54, 0, LC_E_FIX);                                      /* a work fixup with no work area */
    BAD(0x44, 0, LC_E_FIX);                                      /* a layer fixup with no layer */
#define BAD32(at, v, code) do { memcpy(c, b, n); put32(c + (at), (v)); CHECK(lc_check(c, n, &ci) == (code)); } while (0)
    BAD32(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD, 10368 * 3888, LC_E_FIX);   /* the picture's byte past its last row */
    BAD32(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD, 10368 * 3888 - 1, LC_OK);
    BAD32(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD + 4, 5184 * 972, LC_E_FIX);  /* the layer's byte past its last row */
    BAD32(lc_rd32(b + LC_H_TEMPLATES) + LC_PAR_HEAD, 0xffffffc0u, LC_E_FIX);   /* 64 bytes before the picture */
#undef BAD32
    BAD(lc_rd32(b + LC_H_TABLES) + 4, 58, LC_E_TAB);             /* a static section past the block */
    BAD(lc_rd32(b + LC_H_TABLES) + LC_TAB + 4, 3, LC_E_TAB);     /* lin of 3 vectors */
    BAD(lc_rd32(b + LC_H_TABLES) + 4 * LC_TAB + 4, 11, LC_E_TAB); /* a ribbon of 11 */
    BAD(lc_rd32(b + LC_H_TABLES) + 5 * LC_TAB, LC_TAB_PWL | 3 << 8, LC_E_TAB);   /* channel 3 */
#undef BAD
    /* the blocks: the head, the template, the fixups */
    for (i = 0; i < sizeof(rec); i++)
        rec[i] = (u8)(i * 13 + 1);
    memset(&j, 0, sizeof(j));
    j.kind = LJ_CELLS;
    j.frame.bus = 0xcde18480u;              /* the still of card146 */
    j.frame.w = 5184;
    j.frame.h = 3888;
    j.frame.row = 10368;
    j.layer.bus = 0xcc000000u;
    j.layer.w = 1296;
    j.layer.h = 972;
    j.layer.row = 5184;
    j.work = 0xcc475d00u;
    j.work_bytes = 26873856;
    j.tables = 0xa3500000u;
    j.flags = 0x00240001u;
    j.rec = rec;
    j.rec_bytes = sizeof(rec);
    j.preset = pw;
    j.presets = 86;
    j.tone_shift = 11;
    pw[1] = 0x12345678u;
    CHECK(lc_check(b, n, &ci) == LC_OK && lj_fits(&ci, &j));
    memset(par, 0xee, sizeof(par));
    CHECK(lj_block(par, sizeof(par), b, 0, &j, &o) == LJ_OK && o.par_bytes == 144 && o.par_local == 0x800 &&
          o.est_us == 12000 && o.prog == lc_rd32(b + LC_DIR));
    CHECK(par[0] == 0x4c534e31u && par[1] == 2 && par[2] == j.frame.bus && par[3] == (5184u | 3888u << 16) &&
          par[4] == 10368 && par[5] == j.layer.bus && par[6] == (1296u | 972u << 16) && par[7] == 5184 &&
          par[8] == j.work && par[9] == 26873856 && par[10] == 3888u << 16 && par[11] == 1u << 16 &&
          par[12] == 0x00240001u && !par[13] && !par[14] && par[15] == 304 && par[16] == 0xa3500000u &&
          par[17] == (128u | 4u << 16) && par[18] == (0u | 3u << 16));
    for (i = 19, ok = 1; i < 32; i++)
        ok &= par[i] == 0;
    CHECK(ok && par[32] == 0xcde18580u && par[33] == 0xcc000008u && par[34] == 0xcc475d40u && par[35] == 0xa3500040u &&
          par[36] == 0xeeeeeeeeu);
    CHECK(lj_block(par, sizeof(par), b, 1, &j, &o) == LJ_OK && par[18] == (1u | 3u << 16) &&
          par[32] == (rec[24] | (u32)rec[25] << 8) && par[33] == 11 && par[34] == 0x12345678u && par[35] == 7);
    CHECK(lj_block(par, sizeof(par), b, 2, &j, &o) == LJ_OK && o.est_us == LC_EST_NONE && par[32] == 5 && par[33] == 6);
    CHECK(lj_block(par, 140, b, 0, &j, &o) == LJ_E_SIZE);       /* the block longer than the buffer */
    j.rec_bytes = 25;
    CHECK(lj_block(par, sizeof(par), b, 1, &j, &o) == LJ_E_FIX);   /* the record shorter than its field */
    j.rec_bytes = sizeof(rec);
    j.presets = 1;
    CHECK(lj_block(par, sizeof(par), b, 1, &j, &o) == LJ_E_FIX);   /* the preset word not made */
    j.presets = 86;
    /* the planes against the geometry */
    j.layer.row = 1280 * 4;
    CHECK(!lj_fits(&ci, &j));
    j.layer.row = 5184;
    j.frame.h = 2916;
    CHECK(!lj_fits(&ci, &j));
    j.frame.h = 3888;
    j.work_bytes = 4095;
    CHECK(!lj_fits(&ci, &j));
    j.work_bytes = 26873856;
    /* the lateral colour: exact values (K = 16777 along 5184 points, -30000 along 3888: clipped at both ends) */
    {
        static const s32 x1[7] = {0, 1, 1000, 2591, 2592, 5182, 5183}, i1[7] = {2, 3, 1001, 2591, 2591, 5179, 5180};
        static const u32 w1[7] = {38593, 38527, 38659, 33, 65503, 27009, 26943};
        static const s32 x2[6] = {0, 1, 100, 1943, 3886, 3887}, i2[6] = {0, 0, 96, 1942, 3887, 3887};
        static const u32 w2[6] = {0, 0, 45722, 65477, 0, 0};

        lt_ca_start(&a, 16777, 5184, 0);
        for (i = 0, ok = 1; i < 7; i++) {
            lt_ca_get(&a, x1[i], &i0, &w);
            ok &= i0 == i1[i] && w == w1[i];
        }
        CHECK(ok);
        lt_ca_start(&a, -30000, 3888, 0);
        for (i = 0, ok = 1; i < 6; i++) {
            lt_ca_get(&a, x2[i], &i0, &w);
            ok &= i0 == i2[i] && w == w2[i];
        }
        CHECK(ok);
        lt_ca_start(&a, 16777, 5184, 0);    /* a run point by point = each point anew */
        for (i = 0, ok = 1; i < 5184; i++) {
            lt_ca b2;
            s32 j0;
            u32 w0;

            lt_ca_get(&a, (s32)i, &i0, &w);
            lt_ca_start(&b2, 16777, 5184, (s32)i);
            lt_ca_get(&b2, (s32)i, &j0, &w0);
            ok &= i0 == j0 && w == w0;
        }
        CHECK(ok);
    }
    /* the tone: the inverse's slope shift and slopes of the sRGB curve */
    CHECK(lt_slopes(lt_srgb.enc, sl, &sh) == LT_OK && sh == 11 && sl[0] == 26112 && sl[1] == 25941 && sl[30] == 948 &&
          sl[31] == 910 && sl[32] == 0);
    /* the tables' block: k 0 for every channel - the sources are the points themselves */
    make_rec(rec, 56, 1296, 1, 7, 2);
    for (i = 12; i < 24; i++)
        rec[i] = 0;
    memset(rec + 24 + 2 * 3 * 2 * 8, 0, 2 * 6 + 2 * 17);   /* F = 0: the kept share 1 (65535) everywhere; no loss */
    CHECK(lt_rec_read(rec, 304, &r) == LT_OK && r.F == 120 && r.loss == 132 && r.mix == 166);
    memset(tab, 0, sizeof(tab));
    CHECK(lt_apply(tab, 57, b, rec, &r, &lt_srgb, 0, pw, 86) == LT_OK);
    CHECK(tab[0] == 0x0803 && tab[31] == 0x3e39);                    /* the static section: bytes 3, 8, .. 57, 62 */
    CHECK(tab[32] == 0 && tab[32 + 16] == 0 && tab[64 + 15] == 3844 && tab[64 + 31] == 3844 && tab[96] == 10 &&
          tab[128 + 15] == 288);                                          /* lin: y_31 3844, dy_0 10, dy_31 288 */
    CHECK(tab[7 * 32] == 1024 && tab[8 * 32] == 2303 && tab[8 * 32 + 1] == 256 && tab[8 * 32 + 2] == 0 &&
          tab[11 * 32] == 3843 && tab[11 * 32 + 15] == 4 && tab[11 * 32 + 16] == 3843);   /* inv: x_16, the levels */
    for (i = 0, ok = 1; i < 192; i++)       /* the ribbon: S 0, t the point's place in its half, no shares */
        ok &= tab[18 * 32 + i] == (i & 15) && tab[18 * 32 + 192 + i] == 0;
    CHECK(ok && pw[0] == (u32)-64);
    for (i = 0, ok = 1; i < 16; i++)        /* pwl: the kept share 65535 everywhere, no differences */
        ok &= tab[33 * 32 + i] == 65535 && tab[34 * 32 + i] == 0 && tab[35 * 32 + i] == 0;
    CHECK(ok);
    CHECK(pw[1] == 316 && pw[2] == 0x01010100u && pw[3] == 0x01010101u && pw[85] == 0x01010101u);   /* rows 316.. */
    put32(rec + 20, (u32)-5);               /* k of B, Q24, negative */
    CHECK(lt_rec_read(rec, 304, &r) == LT_OK && r.k[2] == -5);
    put32(rec + 20, 0x800000);              /* |k| 0.5: refused */
    CHECK(lt_rec_read(rec, 304, &r) == LT_E_REC);
    put32(rec + 20, 0);
    put32(rec + 12, (u32)-6710886);         /* k of R -0.4: a ribbon's sources spread past its window */
    CHECK(lt_rec_read(rec, 304, &r) == LT_OK && lt_apply(tab, 57, b, rec, &r, &lt_srgb, 0, pw, 86) == LT_E_FIT);
    put32(rec + 12, 0);
    rec[8] = 3;                             /* J 3: not the programs' */
    CHECK(lt_rec_read(rec, 304, &r) == LT_E_REC);
    rec[8] = 2;
    CHECK(lt_rec_read(rec, 200, &r) == LT_E_REC);
}

/* ---- the lens's grain (R22): its container's fixups and section, the texture's checks, core's mask curve ---- */

/* The lens's layer in the blend block's image: Y's offset -128 in the layer's input alone (case 11: input B at +124;
 * case 12: input A at +80), the chroma's half and every other byte as they were */
static void test_blend_y(void)
{
    static u8 img[256], was[256];
    u32 i, k, n;

    for (k = 0; k < 2; k++) {
        for (i = 0; i < sizeof(img); i++)
            img[i] = was[i] = (u8)(i * 7 + 3);
        img[126] = was[126] = img[82] = was[82] = 0x80;     /* the chroma's -128 in the high halves, as the stock */
        img[127] = was[127] = img[83] = was[83] = 0xff;
        lj_blend_y(img, k);
        for (i = n = 0; i < sizeof(img); i++)
            n += img[i] != was[i];
        if (k) {
            CHECK(img[80] == 0x80 && img[81] == 0xff && img[82] == 0x80 && img[83] == 0xff && n == 2);
            CHECK(img[124] == was[124] && img[125] == was[125]);
        } else {
            CHECK(img[124] == 0x80 && img[125] == 0xff && img[126] == 0x80 && img[127] == 0xff && n == 2);
            CHECK(img[80] == was[80] && img[81] == was[81]);
        }
    }
}

static void test_grain(void)
{
    static u8 b[16384], c[16384];
    static u32 par[0x1700 / 4], pw[1];
    static u16 tab[8 * 32];
    static const u32 TG[4] = {0x40, 3 * 10368, 0, 0};
    static const u8 FG[4][4] = {{32, 0, LC_FIX_FRAME, 0}, {33, 0, LC_FIX_GRAIN, 0}, {34, 0, LC_FIX_GRAIN, 1},
                                {35, 0, LC_FIX_GRAIN, 2}};
    static const t_job GJ[1] = {{0, 4, TG, 4, FG, 15340}};
    static const t_sec GS[1] = {{LC_TAB_GMASK, 0, 4, 4, 0}};
    /* a still's texture (the record's descriptor as the stand read it): 5184 x 3904, the centre (2592, 1952) */
    static const lj_tex T = {0xc4000000u, 0x302, 5184, 5184, 3904, 2592, 1952, 1089, 32, 0};
    u16 nodes[GM_NODES], w[256];
    u32 n, i, ok, row0 = 0;
    lc_info ci;
    lc_job o;
    lj_job j;
    lj_tex tx;
    lt_rec r;

    n = make_cont(b, "LENSG", 1, GJ, 1, GS, 1, 8, 0);
    CHECK(lc_check(b, n, &ci) == LC_OK && ci.presets == 0 && ci.tables_vectors == 8 && ci.rec_need == 0);
#define BAD(at, v, code) do { memcpy(c, b, n); put16(c + (at), (v)); CHECK(lc_check(c, n, &ci) == (code)); } while (0)
    BAD(lc_rd32(b + LC_H_FIXUPS) + 4 * 3 + 2, LC_FIX_GRAIN | 3 << 8, LC_E_FIX);   /* a grain value not known */
    BAD(lc_rd32(b + LC_H_TABLES) + 4, 3, LC_E_TAB);              /* the weight of 3 vectors */
#undef BAD
    /* the texture against the picture */
    memset(&j, 0, sizeof(j));
    j.kind = LJ_GRAIN;
    j.frame.bus = 0xcde18480u;
    j.frame.w = 5184;
    j.frame.h = 3888;
    j.frame.row = 10368;
    j.tables = 0xa3500000u;
    j.work = 0xcc475d00u;                   /* the test's containers ask for 4096 bytes of it */
    j.work_bytes = 26873856;
    CHECK(lc_check(b, n, &ci) == LC_OK && lj_fits(&ci, &j));
    tx = T;
    CHECK(lj_texture(&tx, &j.frame, &row0) == LJ_T_OK && row0 == 0xc4000000u + 8 * 10368);
#define TEX(field, v, code) do { tx = T; tx.field = (v); CHECK(lj_texture(&tx, &j.frame, &row0) == (code)); } while (0)
    TEX(bus, 0, LJ_T_NONE);
    TEX(format, 0x304, LJ_T_FORMAT);
    TEX(w2, 5120, LJ_T_ROWS);                                    /* the widths differ */
    TEX(w, 5120, LJ_T_ROWS);                                     /* rows not the picture's */
    TEX(cy, 1900, LJ_T_CENTRE);                                  /* the picture's centre above the texture's */
    TEX(cx, 2560, LJ_T_CENTRE);
    TEX(h, 3888, LJ_T_COVER);                                    /* 8 rows short */
    TEX(cx, 2624, LJ_T_COVER);                                   /* 32 columns to the right: past its right edge */
    TEX(bus, 0xc4000020u, LJ_T_ALIGN);
    TEX(gain, 0, LJ_T_GAIN);
    TEX(gain, 2048, LJ_T_GAIN);
    TEX(mean, 64, LJ_T_GAIN);
#undef TEX
    tx = T;
    tx.cy = 1968;                                                /* 24 rows lower: still inside (3904 - 3888 + 8) */
    tx.h = 3920;
    CHECK(lj_texture(&tx, &j.frame, &row0) == LJ_T_OK && row0 == 0xc4000000u + 24 * 10368);
    /* the block: the texture's row on the picture's row 0, the gain, 4 x the mean; the head's words 13, 14, 19 */
    tx = T;
    CHECK(lj_texture(&tx, &j.frame, &row0) == LJ_T_OK);
    j.grain = tx.gain | 2u << 16;
    j.texture = row0;
    j.mean = tx.mean;
    memset(par, 0xee, sizeof(par));
    CHECK(lj_block(par, sizeof(par), b, 0, &j, &o) == LJ_OK && o.par_bytes == LC_PAR_HEAD + 16 && o.est_us == 15340);
    CHECK(par[0] == 0x4c534e47u && par[13] == (1089u | 2u << 16) && par[14] == row0 && par[15] == 0 && par[19] == 32 &&
          par[20] == 0 && par[32] == 0xcde184c0u && par[33] == row0 + 3 * 10368 && par[34] == 1089 && par[35] == 128);
    j.texture = 0;                          /* none: the picture's own rows and the gain 0 - the picture written back */
    CHECK(lj_block(par, sizeof(par), b, 0, &j, &o) == LJ_OK && par[14] == 0 && par[33] == 0xcde18480u + 3 * 10368 &&
          par[34] == 0 && par[35] == 0);
    j.texture = row0;
    j.kind = LJ_KERNEL;                     /* another group's job: no grain whatever it is given */
    CHECK(lj_block(par, sizeof(par), b, 0, &j, &o) == LJ_OK && par[0] == 0x4c534e4bu && par[13] == 0 && par[14] == 0 &&
          par[19] == 0 && par[33] == 0xcde18480u + 3 * 10368 && par[34] == 0 && par[35] == 0);
    /* core's mask curve (grain.c's, the ISP driver's): film by the bands' middles, step, flat */
    gm_curve(GM_FILM, w);
    CHECK(w[0] == 481 && w[25] == 481 && w[50] == 701 && w[75] == 921 && w[125] == 1023 && w[100] == 987 && w[101] == 990 && w[200] == 768 &&
          w[225] == 573 && w[255] == 573);
    gm_curve(GM_STEP, w);
    CHECK(w[0] == 0 && w[127] == 0 && w[128] == 1023 && w[255] == 1023);
    gm_curve(GM_FLAT, w);
    CHECK(w[0] == 1023 && w[255] == 1023);
    gm_curve(GM_FILM, w);
    gm_nodes(GM_FILM, nodes);
    for (i = 0, ok = 1; i < GM_NODES; i++)
        ok &= nodes[i] == w[8 * i < 255 ? 8 * i : 255];
    CHECK(ok && nodes[32] == 573 && nodes[31] == 573 && nodes[4] == 542);
    /* the section: the nodes and their differences as the tone's lin, twice in a vector */
    memset(&r, 0, sizeof(r));
    memset(tab, 0x5a, sizeof(tab));
    CHECK(lt_apply(tab, 8, b, 0, &r, &lt_srgb, nodes, pw, 0) == LT_OK);
    for (i = 0, ok = 1; i < 32; i++)
        ok &= tab[4 * 32 + 32 * (i / 16) + i % 16] == nodes[i] && tab[4 * 32 + 32 * (i / 16) + 16 + i % 16] == nodes[i] &&
              tab[6 * 32 + 32 * (i / 16) + i % 16] == (u16)(nodes[i + 1] - nodes[i]) &&
              tab[6 * 32 + 32 * (i / 16) + 16 + i % 16] == (u16)(nodes[i + 1] - nodes[i]);
    CHECK(ok && tab[0] == 0x5a5a && tab[6 * 32 + 3] == 61 && tab[7 * 32 + 9] == (u16)-62);
    CHECK(lt_apply(tab, 8, b, 0, &r, &lt_srgb, 0, pw, 0) == LT_OK);   /* no weight given: flat */
    for (i = 0, ok = 1; i < 64; i++)
        ok &= tab[4 * 32 + i] == 1023 && tab[6 * 32 + i] == 0;
    CHECK(ok);
    nodes[5] = 2000;                        /* a node above 1023: taken as 1023 */
    CHECK(lt_apply(tab, 8, b, 0, &r, &lt_srgb, nodes, pw, 0) == LT_OK && tab[4 * 32 + 5] == 1023 &&
          tab[6 * 32 + 4] == (u16)(1023 - nodes[4]));
    CHECK(lt_apply(tab, 7, b, 0, &r, &lt_srgb, nodes, pw, 0) == LT_E_SIZE);   /* the block too short */
}

/* ---- the look's tone (lenstab.h's lt_look) ---- */

/* An ISPB block with the parts present: the gamma R = G = B g(i) and the tone t(j) */
static void make_ispb(u8 *b, u32 present, u32 (*g)(u32), u32 (*t)(u32))
{
    u32 i, c;

    memset(b, 0, OMK_ISPB_SIZE);
    b[0] = 1;
    b[OMK_ISPB_PRESENT] = (u8)present;
    for (i = 0; i < 256; i++) {
        for (c = 0; c < 3; c++) {
            b[OMK_ISPB_GAMMA + 512 * c + 2 * i] = (u8)g(i);
            b[OMK_ISPB_GAMMA + 512 * c + 2 * i + 1] = (u8)(g(i) >> 8);
        }
        b[OMK_ISPB_TONE + 2 * i] = (u8)t(i);
        b[OMK_ISPB_TONE + 2 * i + 1] = (u8)(t(i) >> 8);
    }
}

static u32 g_lin(u32 i) { return (4095 * i + 127) / 255; }               /* linear light, full scale */
static u32 t_lin(u32 j) { return (1023 * j + 128) / 256; }               /* Y to its 10 bits: node j at j/256 */
static u32 t_dark(u32 j) { return (1023 * j + 128) / 256 * 150 / 255; }   /* white at a code of 150 */
static u32 t_lift(u32 j) { return 300 + (1023 * j + 128) / 256 * 2 / 3; }  /* black 75, white 245 */
static u32 g_sol(u32 i) { return i < 128 ? 32 * i : 32 * (255 - i); }   /* solarised: up, then down */
static u32 g_wig(u32 i) { return i == 100 ? g_lin(99) - 1 : g_lin(i); }  /* falls by 1 of 4095 at node 100 */

/* The values: the computer's model of the very count (camera.look_tone_nodes, the lens's checks) */
static void test_tone(void)
{
    static u8 b[OMK_ISPB_SIZE];
    lt_tone t, t2;
    lt_look_info in;
    s32 sl[LT_TONE];
    u32 sh;

    /* linear gamma and tone: the code is the light x 255/4095 */
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_lin, t_lin);
    CHECK(lt_look(b, &t, &in) == LT_OK && in.white == 4080 && in.black == 0 && in.dip == 0);
    CHECK(t.lin[0] == 0 && t.lin[1] == 129 && t.lin[9] == 1155 && t.lin[31] == 3982 && t.lin[32] == 4111);
    CHECK(t.enc[0] == 0 && t.enc[1] == 4 && t.enc[2] == 16 && t.enc[31] == 3829 && t.enc[32] == 4080);
    CHECK(lt_slopes(t.enc, sl, &sh) == LT_OK && sh == 14 && sl[0] == 16384);
    /* a lifted black and a white below 255: below the black no light, above the white all of it */
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_lin, t_lift);
    CHECK(lt_look(b, &t, &in) == LT_OK && in.black == 1196 && in.white == 3916 && in.dip == 0);
    CHECK(t.lin[9] == 0 && t.lin[10] == 128 && t.lin[30] == 3981 && t.lin[31] == 4095 && t.lin[32] == 4095 &&
          t.enc[0] == 1196 && t.enc[1] == 1198 && t.enc[32] == 3916);
    CHECK(lt_slopes(t.enc, sl, &sh) == LT_OK && sh == LT_SHIFT_MAX && sl[0] == 16384);   /* 16 would fit: 15 at most */
    /* a fall of 1 of 4095 in the gamma: taken flat - the light the same, the code at x_20 (in the fall) the hull's */
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_lin, t_lin);
    lt_look(b, &t2, &in);
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_wig, t_lin);
    CHECK(lt_look(b, &t, &in) == LT_OK && in.dip == 1 && !memcmp(t.lin, t2.lin, sizeof(t.lin)) && t.enc[20] == 1586 &&
          t2.enc[20] == 1596 && !memcmp(t.enc, t2.enc, 40) && !memcmp(t.enc + 21, t2.enc + 21, 24));
    /* not a tone: solarised, too dark; no curve: no gamma or no tone, no block */
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_sol, t_lin);
    CHECK(lt_look(b, &t, &in) == LT_E_DIP && in.dip == 4049 && in.white == 4049);
    make_ispb(b, OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE, g_lin, t_dark);
    CHECK(lt_look(b, &t, &in) == LT_E_WHITE && in.white == 2397);
    make_ispb(b, OMK_ISPB_P_TONE, g_lin, t_lin);
    CHECK(lt_look(b, &t, &in) == LT_E_NONE);
    make_ispb(b, OMK_ISPB_P_GAMMA, g_lin, t_lin);
    CHECK(lt_look(b, &t, &in) == LT_E_NONE && lt_look(0, &t, &in) == LT_E_NONE);
}

/* ---- the start and the choice, with the files on the "card" ---- */

static u8 tone_block[OMK_ISPB_SIZE];        /* a look's tables for isp_override (the driver's tone is the host's stub) */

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

/* A container packed (format 2, chunks of 4 KB: several of them) onto the card; stored - its chunks as they are */
static int zput(const char *name, const u8 *b, u32 len, int stored)
{
    static u8 z[20000];

    return put_file("DSP", name, z, lz4e_container(b, len, z, LC_Z_CHUNK_MIN, LC_Z_MARGIN_MAX, stored));
}

/* The packed copy of the container named name in the arena (the test's look into core's memory), 0 - none */
static u8 *zcopy(const char *name)
{
    u32 i;

    for (i = 0; i + 64 <= sizeof(host_heap); i += 16)
        if (!memcmp(host_heap + i, "OMKC\2\0@\0", 8) && !strncmp((const char *)host_heap + i + 0x28, name, 16))
            return host_heap + i;
    return 0;
}

static int pool;                            /* 1 - the run with the optics pool (run.sh's second run, "pool") */
static int w1;                              /* 1 - the run with spare memory (W1; run.sh's third run, "spare") */
static u8 pool_mem[65536] __attribute__((aligned(64)));
static u32 len_c, len_k, len_g;              /* the containers' lengths (LENSL is LENSC's) */

static u32 al64(u32 n)
{
    return (n + 63) & ~63u;
}

static void test_start(void)
{
    static u8 b[16384];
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
    {
        static const t_sec ks[1] = {{LC_TAB_HCA, 1, 57, 12, 0}}, gs[1] = {{LC_TAB_STATIC, 0, 0, 1, 0}};
        static const t_job kj[1] = {{1, 2, T2, 0, 0, 1000}}, gj[1] = {{0, 2, T2, 0, 0, 1000}};

        len = len_c = make_cont(b, "LENSC", 2, JOBS, 3, SECS, 7, 57, 1296);
        CHECK(zput("LENSC.DSP", b, len, 0) == 0);
        CHECK(zput("LENSL.DSP", b, len, 1) == 0);           /* the same recipe: made once; its chunks stored */
        len = len_k = make_cont(b, "LENSK", 2, kj, 1, ks, 1, 69, 0);   /* the kernel: its tables after the layer's */
        CHECK(zput("LENSK.DSP", b, len, 0) == 0);
        len = len_g = make_cont(b, "LENSG", 1, gj, 1, gs, 1, 1, 0);    /* vector 0 again, another recipe: refused */
        if (pool || w1)
            CHECK(zput("LENSG.DSP", b, len, 0) == 0);
        else                                /* not packed: refused as it is (the run without the pool) */
            CHECK(put_file("DSP", "LENSG.DSP", b, len) == 0);
    }
    if (w1)                                 /* the containers go to spare memory: the layer's buffer as without the lens */
        CHECK(lens_pool_bytes() == 0);
    if (pool) {                             /* optics.c asks before it makes the layer's buffer, then the pool is there */
        k = lens_pool_bytes();
        CHECK(k == 2 * al64(len_c) + al64(len_k) + al64(len_g) && k <= sizeof(pool_mem));
        host_pool = pool_mem;
        host_pool_bytes = sizeof(pool_mem);
        host_pool_holds = host_pool_last = DRV_POOL_LAYER;
    }
    lens_setup();
    if (pool) {                             /* given up by the layer (no job yet), the containers in, given to the lens */
        CHECK(host_pool_releases == 1 && host_pool_holds == DRV_POOL_LENS && host_pool_gives == 1);
        CHECK(strstr(host_logtext(), "lens: the containers (") && strstr(host_logtext(), " bytes) in the optics pool"));
    } else if (w1) {                        /* the containers, the records and the blocks in spare memory; no pool */
        u32 lo = (u32)(uptr)host_w1, n = sizeof(host_w1);

        CHECK(host_pool_releases == 0 && !strstr(host_logtext(), "in the optics pool"));
        CHECK(strstr(host_logtext(), "lens: the containers and their blocks in spare memory for good (") &&
              strstr(host_logtext(), "used): no optics pool - Bloom and Halation keep their buffer"));
        for (k = 0; k < DRV_LENS_PROGS; k++)
            if (progs_have >> k & 1)
                CHECK(got.g[k].cont - lo < n);
        CHECK(got.par - lo < n && got.tables - lo < n && got.preset - lo < n);
    } else {
        CHECK(host_pool_releases == 0 && !strstr(host_logtext(), "optics pool"));
    }
    CHECK(host_dsp_inits == 1);                         /* the service started by the lens (a release build's way) */
    CHECK(progs_calls == 1 && host_lens_width == 1296);
#ifdef OMK_DEBUG                            /* [optics] lens_jobs (main's OMKIT.INI): the driver stops after 14 jobs */
    CHECK(got.stop == 14 && strstr(host_logtext(), "lens: [optics] lens_jobs = 14: a still's lens stops after its first "
                                                   "14 jobs"));
    CHECK(got.y_flat == 1 && strstr(host_logtext(), "lens: [optics] lens_y_signed = off: the lens's layer Y is blended "
                                                    "without its offset -128"));
#else                                       /* a release build reads no debug key: the offset always */
    CHECK(got.stop == 0 && got.y_flat == 0 && !strstr(host_logtext(), "lens_jobs") &&
          !strstr(host_logtext(), "lens_y_signed"));
#endif
    CHECK(progs_have == (1u << DRV_LENS_CELLS | 1u << DRV_LENS_KERNEL | 1u << DRV_LENS_LAYER));
    for (k = 0; k < DRV_LENS_PROGS; k++)
        if (progs_have >> k & 1)
            CHECK(got.g[k].cont && !(got.g[k].cont & 63) && got.g[k].cont_bytes);
    CHECK(got.g[DRV_LENS_CELLS].recipe && !got.g[DRV_LENS_LAYER].recipe && got.g[DRV_LENS_KERNEL].recipe);
    CHECK(got.g[DRV_LENS_CELLS].preset_at == 0 && got.g[DRV_LENS_LAYER].preset_at == 0 &&
          got.g[DRV_LENS_KERNEL].preset_at == 86 && got.presets == 87 && got.tables_vectors == 69);
    CHECK(got.par && !(got.par & 63) && got.par_bytes == LC_PAR_HEAD + 16 && got.tables && got.preset);
    CHECK(strstr(host_logtext(), "lens: LENSC.DSP: 2 programs (7 words), 3 jobs, estimate 4294967295 us"));
    if (pool || w1)
        CHECK(strstr(host_logtext(), "lens: LENSG.DSP: its tables overlap those of LENSC.DSP: not used"));
    else
        CHECK(strstr(host_logtext(), "lens: LENSG.DSP: a container of format 1: core takes them packed (format 2): not "
                                     "used"));
    CHECK(strstr(host_logtext(), "lens: LENSC.DSP: ") && strstr(host_logtext(), " bytes packed in "));
    CHECK(!strstr(host_logtext(), "does not unpack") && !strstr(host_logtext(), "its chunks"));
    if (pool)                               /* kept for the pool's unpacks; without the pool freed after the start */
        CHECK(zcopy("LENSC") && zcopy("LENSK"));     /* (LENSL.DSP is LENSC's container: its name) */
    /* monocle's four, kolosov's f/7 (set 1 + 4 + 2 = 7) */
    CHECK(sets_given == (0xfu | 1u << 6));
    CHECK(!strcmp(got_set[2].name, "monocle f/7") && got_set[2].rec_bytes == 304 && !strcmp(got_set[6].name, "kolosov f/7"));
    CHECK(got_set[2].rec && got_set[2].rec != got_set[3].rec);    /* (a u32 on the camera: not read back on a 64-bit host) */
    if (w1)
        CHECK(got_set[2].rec - (u32)(uptr)host_w1 < sizeof(host_w1));
    CHECK(strstr(host_logtext(), "lens: kolosov (KOLOSOV.LNS, 'kolosov', 2 records) read"));
    CHECK(strstr(host_logtext(), "lens: kolosov: 1 of 4 variants"));
    CHECK(strstr(host_logtext(), "lens: 2 types, layer 1296 wide; the kernel on, the grain the stock one (under the "
                                 "kernel)"));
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
    CHECK(lens_look(5, 0, 3) == 0 && lens_now_set == 3 && lens_active() && !lens_grain() && host_grain_changes == k + 1);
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
    /* the lens's tone: isp.c asks the driver at a change of the tables, the loop logs what it took */
    CHECK(strstr(host_logtext(), "lens: the tables in force set no gamma and tone: the lens's tables take the sRGB tone"));
    host_isp_ok = 1;
    k = host_lens_tones;
    host_lens_tone_rc = DRV_LENS_TONE_LOOK;
    host_lens_tone_info.white = 3858;
    host_lens_tone_info.black = 255;
    host_lens_tone_info.dip = 188;
    CHECK(isp_override(&m, tone_block, sizeof(tone_block)) == 0 && host_lens_tones == k + 1 &&
          host_lens_tone_block == tone_block);
    lens_service();
    CHECK(strstr(host_logtext(), "lens: the look's tone for its tables: white 241, black 16, a fall of 188/16 of a code "
                                 "taken flat"));
    host_lens_tone_rc = DRV_LENS_TONE_DIP;
    host_lens_tone_info.dip = 4080;
    tone_block[0] ^= 1;
    CHECK(isp_override(&m, tone_block, sizeof(tone_block)) == 0 && host_lens_tones == k + 2);
    lens_service();
    CHECK(strstr(host_logtext(), "lens: the look's curve falls by 4080/16 of a code below what it reached, not a tone"));
}

/* The core clock on (both kinds: omk_ms_add is a debug build's) */
static void wait_ms(u32 ms)
{
    host_ticks = (host_ticks + ms * 1000) & 0x3fffffff;
}

/* The pool's switches (pool run, after test_start: the owner chose no lens for entry 6, the look on) */
static void test_pool(void)
{
    u32 r0, g0, n, i;
    const char *t;
    u8 *z;

    /* no lens and no Bloom or Halation chosen: the pool keeps the containers (nothing to switch for) */
    r0 = host_pool_releases;
    host_pool_rc = DRV_POOL_FREE;
    host_look_str_on = 1;
    host_look_str[0] = host_look_str[1] = 0;
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_releases == r0 && host_pool_holds == DRV_POOL_LENS);
    /* Bloom chosen: the pool to Bloom and Halation once the choice held POOL_DELAY_MS */
    host_look_str[0] = 2;
    lens_service();
    CHECK(host_pool_releases == r0 && host_pool_holds == DRV_POOL_LENS);   /* the dial may still be turning */
    wait_ms(350);
    lens_service();
    CHECK(host_pool_releases == r0 + 1 && host_pool_rows == 1 && host_pool_holds == DRV_POOL_LAYER);
    CHECK(strstr(host_logtext(), "lens: the optics pool now Bloom and Halation's (the look's entry has no lens)"));
    /* a lens chosen: none on the stills until the pool holds the containers; the layer's jobs under way first */
    CHECK(lens_look(5, 0, 2) == 0 && lens_now_set == 0 && !lens_active() && !lens_grain());
    memset(pool_mem, 0xaa, sizeof(pool_mem));   /* the layer's planes over the containers */
    host_pool_rc = DRV_POOL_BUSY;
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_NONE && host_pool_last == DRV_POOL_LAYER && lens_now_set == 0);
    host_pool_rc = DRV_POOL_FREE;
    n = host_file_opens;
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LENS && lens_now_set == 2 && lens_active());
    CHECK(host_file_opens == n);            /* the card is not read: unpacked from the copies in the arena */
    t = strstr(host_logtext(), "lens: the optics pool now the lens's: its containers unpacked again (");
    CHECK(t && (u32)strtoul(t + strlen("lens: the optics pool now the lens's: its containers unpacked again ("), 0, 10) ==
                   2 * len_c + len_k);    /* LENSG left out at start: not unpacked */
    CHECK(!strstr(host_logtext(), "until a restart"));
    lens_service();
    CHECK(strstr(host_logtext(), "lens: monocle f/6 on the look's stills (entry 6)"));
    /* back to none (Bloom chosen) while a request of the engine is pending: the programs stay, one warning; the lens
     * chosen again before the pool was written: given back at once, nothing unpacked */
    CHECK(lens_look(5, 0, 0) == 0 && lens_now_set == 0);
    host_pool_rc = DRV_POOL_ENGINE;
    lens_service();
    wait_ms(600);
    lens_service();
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_NONE && host_pool_last == DRV_POOL_LENS);
    t = strstr(host_logtext(), "lens: a request of the image engine pending: the optics pool keeps the lens's programs");
    CHECK(t && !strstr(t + 1, "lens: a request of the image engine pending"));
    g0 = host_pool_gives;
    n = (u32)strlen(host_logtext());
    CHECK(lens_look(5, 0, 3) == 0);
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LENS && host_pool_gives == g0 + 1 && lens_now_set == 3 &&
          !strstr(host_logtext() + n, "unpacked again"));
    /* to none again with a job listed that never ends: after POOL_ROWS_MS the release waits for the worker alone */
    CHECK(lens_look(5, 0, 0) == 0);
    host_pool_rc = DRV_POOL_BUSY;
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_rows == 1);
    wait_ms(10000);
    lens_service();
    CHECK(host_pool_rows == 0 && strstr(host_logtext(), "lens: the optics pool: jobs listed with the lens not ended "
                                                        "after 10 s; waited for the worker alone now"));
    host_pool_rc = DRV_POOL_FREE;
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LAYER);
    /* the look not active: the pool follows the choice all the same (ready before the look's first still); the stills
     * get no lens while the look is off */
    look_on = 0;
    CHECK(lens_look(5, 0, 1) == 0 && lens_now_set == 0);
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LENS && lens_now_set == 0 && !lens_active());
    look_on = 1;
    lens_service();
    CHECK(lens_now_set == 1 && lens_active());
    /* to Bloom and Halation, then a packed copy written over in the arena: no lens until a restart, the pool the
     * layer's */
    CHECK(lens_look(5, 0, 0) == 0);
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LAYER);
    z = zcopy("LENSC");
    CHECK(z != 0);
    if (z)
        z[64 + 4 + 10] ^= 0x10;             /* a byte of its first chunk */
    CHECK(lens_look(5, 0, 1) == 0);
    lens_service();
    wait_ms(600);
    lens_service();
    CHECK(host_pool_holds == DRV_POOL_LAYER && lens_now_set == 0 &&
          strstr(host_logtext(), "lens: LENSC.DSP: its packed copy in the arena is not as at the start (written over?): "
                                 "no lens until a restart"));
    for (i = 0; i < 3; i++) {               /* it stays so */
        wait_ms(600);
        lens_service();
    }
    CHECK(host_pool_holds == DRV_POOL_LAYER && lens_now_set == 0 && !lens_active());
}

/* Spare memory given up at run time (w1 run, after test_start): no lens until a restart, the line said once */
static void test_w1_lost(void)
{
    CHECK(lens_look(5, 0, 1) == 0 && lens_now_set == 1);
    lens_service();
    ((u32 *)host_w1)[3] ^= 1;                /* a word of W1's front mark */
    CHECK(mem_spare_check() == -1);
    lens_service();
    CHECK(lens_now_set == 0 && !lens_active());
    CHECK(strstr(host_logtext(), "lens: spare memory given up: its containers and tables there are not trusted any more "
                                 "- no lens until a restart"));
    CHECK(strstr(host_logtext(), "lens: monocle f/5.6 chosen, the stills go without it: spare memory, where its "
                                 "containers live, given up"));
    CHECK(lens_look(5, 0, 2) == 0 && lens_now_set == 0);
}

int main(int argc, char **argv)
{
    host_dir = argc > 1 ? argv[1] : ".";
    pool = argc > 2 && !strcmp(argv[2], "pool");
    w1 = argc > 2 && !strcmp(argv[2], "spare");
    test_table();
    test_container();
    test_grain();
    test_blend_y();
    test_tone();
    mem_init();
    {
        char path[512];
        FILE *f;

        snprintf(path, sizeof(path), "%s/OMKIT.INI", host_dir);
        f = fopen(path, "w");
        CHECK(f && fputs("[optics]\nlens_jobs = 14\nlens_y_signed = off\n", f) >= 0 && fclose(f) == 0);
    }
    cfg_load();
    omk_dir(LOG_DIR);
    log_setup(1, OMK_LOG_DEBUG);
    if (w1)
        CHECK(mem_spare_add() == 1);
    test_start();
    if (pool)
        test_pool();
    if (w1)
        test_w1_lost();
    if (!failed)
        puts("ok");
    return failed != 0;
}
