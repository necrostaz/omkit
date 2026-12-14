/* Host test of the lens (both builds): the lens table's check (src/core/lens.c, lens_table_parse, lens_table_find) and
 * the lens's start and choice (lens_raw_read, lens_list, lens_codes, lens_look, lens_raw_now) with the tables on a "card" and a
 * stand-in for the driver. The tables are built here field by field as the computer's tool writes them (OLNS: the head
 * of 32 bytes, records of 16); the records of mode raw are the PC model's (test_fxlens_vec.h, checked against the
 * model by test_fxlens). The tables' values against the tools' are checked byte for byte elsewhere, with the tools
 * themselves; here: their shapes, the edges and the choice.
 * Run as test_lens <dir standing for the card>; prints "ok", or what failed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "omk_types.h"
#include "omk_core.h"
#include "omk_lens.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_drv.h"
#include "omk_fxlens.h"
#include "host_drv.h"
#include "test_fxlens_vt.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"   /* the vectors' cases: test_fxlens's */
#include "test_fxlens_vec.h"
#pragma GCC diagnostic pop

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


/* ---- the start and the choice, with the tables on the "card" ---- */

/* A table of the given records as they are (OLNS, the records of mode raw the PC model's); its bytes */
static u32 raw_table(u8 *b, const char *name, const u8 *const *rec, const u32 *bytes, u32 n)
{
    u32 off = LENS_HEAD, i;

    memset(b, 0, LENS_HEAD);
    memcpy(b, "OLNS", 4);
    put16(b + 4, 1);
    put16(b + 6, n);
    strncpy((char *)b + 8, name, 16);
    put16(b + 24, 56);
    for (i = 0; i < n; i++) {
        memcpy(b + off, rec[i], bytes[i]);
        off += bytes[i];
    }
    recrc(b, off);
    return off;
}

/* On the card: KOLOSOV.LNS - its 4 variants of mode raw; MONOCLE.LNS - f/5.6 of mode raw, f/6 at the width of mode raw
 * but of mode attenuate, f/7 at another width alone; SOFT.LNS - its CRC wrong; the others none. Then the owner's choice:
 *   - before the records are read: no types, no choice taken;
 *   - read: 5 variants, their CRC-32s; kolosov and monocle listed to the owner (the item given once), none to another;
 *   - the choice: the set of a type and variant with a record, 0 for one without (or the look not active), refusals;
 *   - a debug build: [debug] fx_lens_set's set over the choice */
static void test_raw(void)
{
    static u8 b[LENS_FILE_MAX];
    static u8 att[512];
    const u8 *kr[4] = {rec_0, rec_1, rec_2, rec_4}, *mr[3];
    u32 kb[4] = {sizeof(rec_0), sizeof(rec_1), sizeof(rec_2), sizeof(rec_4)}, mb[3];
    u32 rec[DRV_LENS_SETS], crc[DRV_LENS_SETS], len, k;
    char names[OMK_LENS_TYPES][OMK_LENS_NAME], name[24];
    omk_mod m, other;
    const char *t;

    memset(&m, 0, sizeof(m));
    memset(&other, 0, sizeof(other));
    m.state = other.state = MOD_LOADING;
    CHECK(lens_list(&m, names, OMK_LENS_TYPES) == 0 && host_lens_item_calls == 0);
    CHECK(lens_look(5, 0, 1) == -2 && lens_raw_now() == 0);

    len = raw_table(b, "kolosov", kr, kb, 4);
    CHECK(put_file("LENS", "KOLOSOV.LNS", b, len) == 0);
    mr[0] = rec_0;
    mb[0] = sizeof(rec_0);
    mb[1] = make_rec(att, 60, FXLENS_WIDTH, 1, 7, 2);
    mr[1] = att;
    mr[2] = att;                            /* (patched below: f/7 at 648) */
    mb[2] = mb[1];
    len = raw_table(b, "monocle", mr, mb, 3);
    put16(b + LENS_HEAD + mb[0] + mb[1] + 2, 70);
    put16(b + LENS_HEAD + mb[0] + mb[1] + 4, 648);
    recrc(b, len);
    CHECK(put_file("LENS", "MONOCLE.LNS", b, len) == 0);
    len = raw_table(b, "soft", kr, kb, 1);
    b[LENS_HEAD + 40] ^= 1;
    CHECK(put_file("LENS", "SOFT.LNS", b, len) == 0);

    CHECK(lens_raw_read(rec, crc, DRV_LENS_SETS) == 5);
    for (k = 0; k < DRV_LENS_SETS; k++)     /* monocle 1..4, kolosov 5..8 (lens.c's order of the types) */
        CHECK(!rec[k] == !(k == 0 || (k >= 4 && k < 8)));
    for (k = 4; k < 8; k++)
        CHECK(rec[k] && crc[k] == crc32_update(0, kr[k - 4], kb[k - 4]));   /* (the address: 32 bits of the host's) */
    t = host_logtext();
    CHECK(strstr(t, "I lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')"));
    CHECK(strstr(t, "W lens: monocle: 1 of 4 variants on the mosaic (records of mode raw, 'monocle') - the others' stills "
                    "go without the lens"));
    CHECK(strstr(t, "W lens: monocle f/6: its record at the width 1312 is not of mode raw"));
    CHECK(strstr(t, "W lens: LENS\\SOFT.LNS: ") && strstr(t, ": soft not offered"));

    CHECK(lens_list(&m, names, OMK_LENS_TYPES) == 2 && !strcmp(names[0], "monocle") && !strcmp(names[1], "kolosov"));
    CHECK(host_lens_item_calls == 1 && host_lens_items == 2 && !strcmp(host_lens_item[1], "kolosov"));
    CHECK(lens_list(&m, names, OMK_LENS_TYPES) == 2 && host_lens_item_calls == 1);
    CHECK(lens_list(&other, names, OMK_LENS_TYPES) == 0);
    {   /* API 22: the listed types' codes, in lens_list's order; only for the module that took the types */
        char codes[OMK_LENS_TYPES][OMK_LENS_CODE];

        CHECK(lens_codes(&m, codes, OMK_LENS_TYPES) == 2 && !strcmp(codes[0], "M") && !strcmp(codes[1], "K"));
        CHECK(lens_codes(&m, codes, 1) == 1 && lens_codes(&other, codes, OMK_LENS_TYPES) == 0);
    }

    host_look_active = 1;
    CHECK(lens_raw_now() == 0);             /* no choice yet */
    CHECK(lens_look(5, 1, 3) == 0 && lens_raw_now() == 7);
    host_look_active = 0;
    CHECK(lens_raw_now() == 0);             /* the look not active: no lens */
    host_look_active = 1;
    CHECK(lens_look(5, 0, 1) == 0 && lens_raw_now() == 1);
    CHECK(lens_look(5, 0, 2) == 0 && lens_raw_now() == 0);      /* monocle f/6: no record of mode raw */
    CHECK(lens_look(5, 1, 0) == 0 && lens_raw_now() == 0);      /* variant 0: none */
    CHECK(lens_look(5, 2, 1) == -1 && lens_look(5, 0, OMK_LENS_VARIANTS + 1) == -1);
    CHECK(lens_raw_now() == 0);             /* a refused choice changes nothing */
    /* a type not on the card asked for: refused at the stills; its Off asks for nothing */
    CHECK(lens_look(5, OMK_LENS_ABSENT, 2) == 0 && lens_raw_now() == DRV_LENS_ABSENT);
    CHECK(lens_look(5, OMK_LENS_ABSENT, OMK_LENS_VARIANTS + 1) == -1 && lens_raw_now() == DRV_LENS_ABSENT);
    CHECK(lens_look(5, OMK_LENS_ABSENT, 0) == 0 && lens_raw_now() == 0);
    lens_set_name(DRV_LENS_ABSENT, name, sizeof(name));
    CHECK(!name[0]);
    CHECK(lens_raw_find("kolosov", 4) == 8 && lens_raw_find("monocle", 1) == 1 && !lens_raw_find("monocle", 2) &&
          !lens_raw_find("soft", 1) && !lens_raw_find("kolosov", 0));
    lens_set_name(7, name, sizeof(name));
    CHECK(!strcmp(name, "kolosov f/7"));
    lens_set_name(0, name, sizeof(name));
    CHECK(!name[0]);
#ifdef OMK_DEBUG
    lens_raw_force(6);
    CHECK(lens_raw_now() == 6);
    host_look_active = 0;
    CHECK(lens_raw_now() == 6);             /* forced: whatever the look */
    lens_raw_force(0);
    CHECK(lens_raw_now() == 0);
    host_look_active = 1;
#endif
}

/* The types' codes (lens_codes): core's whole table - every code 1..OMK_LENS_CODE - 1 letters, the first upper case, the
 * others lower case, no two alike (a new type that breaks this fails here); the rule on made-up tables */
static void test_codes(void)
{
    static const char *const want[] = {"M", "K", "So", "P", "Z", "Si"};
    static const char *const two[] = {"monocle", "macro"};
    static const char *const near[] = {"zone plate", "zoom", "soft", "softer", ""};
    char codes[OMK_LENS_TYPES + 1][OMK_LENS_CODE], c[OMK_LENS_CODE];
    u32 n = lens_codes_all(codes, OMK_LENS_TYPES + 1), i, j, k;

    CHECK(n >= 1 && n <= OMK_LENS_TYPES);
    for (i = 0; i < n; i++) {
        k = (u32)strlen(codes[i]);
        CHECK(k >= 1 && k <= OMK_LENS_CODE - 1 && codes[i][0] >= 'A' && codes[i][0] <= 'Z');
        for (j = 1; j < k; j++)
            CHECK(codes[i][j] >= 'a' && codes[i][j] <= 'z');
        for (j = 0; j < i; j++)
            CHECK(strcmp(codes[i], codes[j]) != 0);
        if (i < sizeof(want) / sizeof(want[0]))
            CHECK(!strcmp(codes[i], want[i]));
    }
    CHECK(n >= sizeof(want) / sizeof(want[0]));
    CHECK(lens_code_of(two, 2, 0, c) == 2 && !strcmp(c, "Mo") && lens_code_of(two, 2, 1, c) == 2 && !strcmp(c, "Ma"));
    CHECK(lens_code_of(two, 1, 0, c) == 1 && !strcmp(c, "M"));      /* alone: one letter */
    CHECK(lens_code_of(near, 5, 0, c) == 3 && !strcmp(c, "Zon"));   /* the space left out */
    CHECK(lens_code_of(near, 5, 1, c) == 3 && !strcmp(c, "Zoo"));
    CHECK(lens_code_of(near, 5, 2, c) == 3 && !strcmp(c, "Sof"));   /* no unique start within 3 letters: 3 of them */
    CHECK(lens_code_of(near, 5, 4, c) == 0 && !c[0] && lens_code_of(near, 5, 5, c) == 0 && !c[0]);
}

int main(int argc, char **argv)
{
    host_dir = argc > 1 ? argv[1] : ".";
    test_table();
    test_codes();
    mem_init();
    cfg_load();
    omk_dir(LOG_DIR);
    log_setup(1, OMK_LOG_DEBUG);
    test_raw();
    if (!failed)
        puts("ok");
    return failed != 0;
}
