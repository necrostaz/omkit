/* Host test of FILMLOOK's start (src/modules/filmlook/filmlook.c, compiled into this program): module_init and the first
 * ticks against a stand-in for core's API that records what the module asks for and in which order.
 *
 *   test_filmlook <work dir> <presets dir> <scenario>
 *
 * The work dir keeps the module's store between two runs of the program (a run is a power-on: the module's state is
 * static). Scenarios:
 *   first      no store: every preset read once (its cassette picture handed over from that one read), the CRCs are
 *              those of the bit-wise CRC-32, nothing given to the ISP service; then the user chooses the look and preset
 *              6 and moves the curve's shadows - the store is written;
 *   again      the look comes back: the stored preset's file is read first, the look is on and the tables (with the
 *              stored edit) are in force before any other preset is read; the first tick gives the same tables without
 *              reading the file again and publishes the entry, the editors and the "on" line;
 *   leftlook   as again, but the user left the look while the presets were read: off, the camera's tables back;
 *   notnatural as again, but core refuses to turn the look on (the stored picture mode changed): asked once, no tables;
 *   gone       as again, but the stored preset's file is not on the card: no early tables, the first preset instead;
 *   notlisted  as again, with `presets =` naming other files: no early tables, the list's first preset;
 *   format2    as again, the stored record made one of format 2 (FILMLOOK 1.5..1.12: no optics strengths, its last two
 *              bytes padding - set to garbage here; a filter of the earlier meaning): read with the optics rows at 0
 *              and no filter, the other edits kept;
 *   edits      (its own empty work dir) every preset chosen in turn and its curve edited: each block given to the ISP
 *              service is, byte for byte, the file's ISPB block with the edits applied (built here apart from the
 *              module's cached copies); an edit sooner than 41 ms after the last tables waits first and is built and
 *              given once; the editors' values without Color/Vivid differ from those with it in the colours only; the
 *              Color + Level row of the black-and-white presets (look_flags, the group, the filter's equal rows). */
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filmlook.c"                       /* the module itself: its statics are checked below */

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* ---- what the module did, in order ---- */
enum { T_OPEN, T_LOOK_SET, T_OVERRIDE, T_STOCK, T_LIST, T_ART, T_EDITS, T_ENABLE, T_SCOPE, T_OPTICS };
static struct {
    int what;
    u32 arg;
    char name[OMK_NAME_MAX];
} trace[512];
static u32 ntrace;

static void note(int what, u32 arg, const char *name)
{
    if (ntrace == sizeof(trace) / sizeof(trace[0])) {
        failed++;
        return;
    }
    trace[ntrace].what = what;
    trace[ntrace].arg = arg;
    snprintf(trace[ntrace].name, sizeof(trace[ntrace].name), "%s", name ? name : "");
    ntrace++;
}

static u32 count_of(int what)
{
    u32 i, n = 0;

    for (i = 0; i < ntrace; i++)
        n += trace[i].what == what;
    return n;
}

static int first_of(int what)               /* its place in the trace, -1 none */
{
    u32 i;

    for (i = 0; i < ntrace; i++)
        if (trace[i].what == what)
            return (int)i;
    return -1;
}

static u32 opens_of(const char *name)
{
    u32 i, n = 0;

    for (i = 0; i < ntrace; i++)
        n += trace[i].what == T_OPEN && !strcmp(trace[i].name, name);
    return n;
}

/* ---- the stand-in for core ---- */
static const char *work_dir, *presets_dir, *hidden = "", *cfg_presets = "";
static char logtext[65536];
static int look_set_rc, look_active, look_leaves;   /* look_leaves: the user leaves the look before look_list */
static u8 blocks[4][ISPB_SIZE];             /* the blocks given to the ISP service, in order */
static u8 last_block[ISPB_SIZE];            /* the last one, whatever their number */
static u32 nblocks, now_ms = 1000;
static u32 pace, last_ok_ms, refused, slept_ms;   /* pace: the ISP service refuses tables sooner than 40 ms after the last */
static omk_look_edits last_edits;
static u8 last_optics[OMK_OPTICS_ROWS];     /* the last strengths given to core (look_optics) */
static u8 optics_of[OMK_LOOK_MAX][OMK_OPTICS_ROWS];    /* ... the last ones of each entry, and how often given */
static u32 optics_n[OMK_LOOK_MAX];
static void (*tick_fn)(void *);
static u32 lens_types;                      /* the lens types the stand-in's lens_list gives (0 - none: core before it) */
static const char *cfg_lens_default = "";
static u32 lens_n, lens_entry, lens_type, lens_variant;    /* look_lens: calls, the last one's values */

static void f_log(omk_mod *m, int level, const char *fmt, ...)
{
    size_t n = strlen(logtext);
    va_list ap;

    (void)m;
    (void)level;
    va_start(ap, fmt);
    vsnprintf(logtext + n, sizeof(logtext) - n - 1, fmt, ap);
    va_end(ap);
    strcat(logtext, "\n");
}

static const char *f_cfg_str(omk_mod *m, const char *key, const char *def)
{
    (void)m;
    return !strcmp(key, "presets") ? cfg_presets : !strcmp(key, "lens_default") ? cfg_lens_default : def;
}

static int cfg_favs = -1;                  /* [FILMLOOK] favorites; -1 - not in the INI */

static int f_cfg_int(omk_mod *m, const char *key, int def)
{
    (void)m;
    return !strcmp(key, "favorites") && cfg_favs >= 0 ? cfg_favs : def;
}

static int f_cfg_bool(omk_mod *m, const char *key, int def)
{
    (void)m;
    (void)key;
    return def;
}

static void *f_alloc(omk_mod *m, u32 size)
{
    (void)m;
    return malloc(size);
}

static void f_free(omk_mod *m, void *p)
{
    (void)m;
    free(p);
}

/* The store: records {key, length, bytes} in memory, the whole of it in <work dir>/store.bin */
static struct {
    u16 key;
    u16 len;
    u8 data[FAVS_SIZE(OMK_FAV_MAX)];       /* the largest: the favourites' record */
} recs[80];
static u32 nrecs;

static void store_path(char *p, size_t n)
{
    snprintf(p, n, "%s/store.bin", work_dir);
}

static omk_store *f_store_open(omk_mod *m, u32 size)
{
    char p[600];
    FILE *f;

    (void)m;
    (void)size;
    store_path(p, sizeof(p));
    f = fopen(p, "rb");
    if (f) {
        if (fread(&nrecs, sizeof(nrecs), 1, f) != 1 || fread(recs, sizeof(recs[0]), nrecs, f) != nrecs)
            nrecs = 0;
        fclose(f);
    }
    return (omk_store *)recs;
}

static void store_write(void)
{
    char p[600];
    FILE *f;

    store_path(p, sizeof(p));
    f = fopen(p, "wb");
    fwrite(&nrecs, sizeof(nrecs), 1, f);
    fwrite(recs, sizeof(recs[0]), nrecs, f);
    fclose(f);
}

static int f_store_get(omk_store *s, u16 key, void *out, u32 max)
{
    u32 i;

    (void)s;
    for (i = 0; i < nrecs; i++)
        if (recs[i].key == key) {
            memcpy(out, recs[i].data, recs[i].len < max ? recs[i].len : max);
            return recs[i].len;
        }
    return -1;
}

static int f_store_set(omk_store *s, u16 key, const void *data, u32 len, u32 flags)
{
    u32 i;

    (void)s;
    (void)flags;
    for (i = 0; i < nrecs && recs[i].key != key; i++)
        ;
    if (i == sizeof(recs) / sizeof(recs[0]) || len > sizeof(recs[0].data))
        return -1;
    recs[i].key = key;
    recs[i].len = (u16)len;
    memcpy(recs[i].data, data, len);
    if (i == nrecs)
        nrecs++;
    return 0;
}

static int f_store_del(omk_store *s, u16 key)
{
    u32 i;

    (void)s;
    for (i = 0; i < nrecs; i++)
        if (recs[i].key == key) {
            recs[i] = recs[--nrecs];
            return 0;
        }
    return -1;
}

static omk_file *f_file_open(omk_mod *m, const char *name, const char *mode)
{
    char p[600];

    (void)m;
    (void)mode;
    note(T_OPEN, 0, name);
    if (!strcmp(name, hidden))
        return 0;
    snprintf(p, sizeof(p), "%s/%s", presets_dir, name);
    return (omk_file *)fopen(p, "rb");
}

static u32 f_file_read(omk_file *f, void *out, u32 len)
{
    return (u32)fread(out, 1, len, (FILE *)f);
}

static void f_file_close(omk_file *f)
{
    fclose((FILE *)f);
}

static u32 f_file_list_long(omk_mod *m, const char *pattern, char (*names)[OMK_NAME_MAX], u32 max)
{
    DIR *d = opendir(presets_dir);
    struct dirent *e;
    u32 n = 0;
    size_t l;

    (void)m;
    (void)pattern;
    while (d && (e = readdir(d)) != 0) {
        l = strlen(e->d_name);
        if (l > 4 && l < OMK_NAME_MAX && !strcmp(e->d_name + l - 4, ".ISP") && strcmp(e->d_name, hidden) && n < max)
            strcpy(names[n++], e->d_name);
    }
    if (d)
        closedir(d);
    return n;
}

static const void *f_res(omk_mod *m, u32 type, u32 id, u32 *size)
{
    (void)m;
    (void)type;
    (void)id;
    *size = 0;                              /* no pictures in this "module file" */
    return 0;
}

static void f_sleep(u32 ms)
{
    now_ms += ms;
    slept_ms += ms;
}

static u32 f_ms(void)
{
    return now_ms;
}

static int f_isp_override(omk_mod *m, const void *block, u32 size)
{
    (void)m;
    if (!block) {
        note(T_STOCK, 0, 0);
        return 0;
    }
    if (pace && last_ok_ms && now_ms - last_ok_ms < 40) {
        refused++;
        return -2;                          /* too soon, as core's fast class */
    }
    last_ok_ms = now_ms;
    note(T_OVERRIDE, size, 0);
    if (nblocks < 4 && size == ISPB_SIZE)
        memcpy(blocks[nblocks], block, size);
    if (size == ISPB_SIZE)
        memcpy(last_block, block, size);
    nblocks++;
    return 0;
}

static int f_isp_scope(omk_mod *m, u32 scope)
{
    (void)m;
    note(T_SCOPE, scope, 0);
    return 0;
}

static int f_look_enable(omk_mod *m, const char *slot, omk_look_fn fn, void *ctx)
{
    (void)m;
    (void)fn;
    (void)ctx;
    note(T_ENABLE, 0, slot);
    return 0;
}

static int f_look_list(omk_mod *m, const char *const *n, u32 cnt, u32 cur)
{
    (void)m;
    (void)n;
    note(T_LIST, cnt << 8 | cur, 0);
    return 0;
}

static int f_look_set(omk_mod *m, int on)
{
    (void)m;
    note(T_LOOK_SET, (u32)on, 0);
    if (on && look_set_rc)
        return look_set_rc;
    look_active = on;
    return 0;
}

static int f_look_get(void)
{
    return look_active && !look_leaves;
}

static int f_look_picture_size(u32 pic, u32 *w, u32 *h)
{
    (void)pic;
    *w = 66;
    *h = 50;
    return 0;
}

static int f_every(omk_mod *m, u32 ms, void (*fn)(void *ctx), void *ctx)
{
    (void)m;
    (void)ms;
    (void)ctx;
    tick_fn = fn;
    return 0;
}

static int f_exif(omk_mod *m, const char *text)
{
    (void)m;
    (void)text;
    return 0;
}

static int f_look_name(omk_mod *m, const char *text)
{
    (void)m;
    (void)text;
    return 0;
}

static int f_look_art(omk_mod *m, u32 index, const void *data, u32 size)
{
    (void)m;
    (void)data;
    note(T_ART, index, 0);
    return size ? 0 : -1;
}

static int f_look_edits(omk_mod *m, const omk_look_edits *e)
{
    (void)m;
    note(T_EDITS, e->entry, 0);
    last_edits = *e;
    return 0;
}

/* The optics strengths at the module's start (FILMLOOK 1.13): every preset's given once - the rows show a preset's at
 * once when a dial chooses it, before its apply - and the chosen one's last (core keeps the last as the chosen's) */
static int optics_all_given(u32 chosen)
{
    int i, last = -1;
    u32 k;

    for (i = 0; i < (int)ntrace; i++)
        if (trace[i].what == T_OPTICS)
            last = i;
    for (k = 0; k < count; k++)
        if (optics_n[k] != 1)
            return 0;
    return count_of(T_OPTICS) == count && last >= 0 && trace[last].arg == chosen && first_of(T_OPTICS) > first_of(T_LIST);
}

static int f_look_optics(omk_mod *m, u32 entry, const u8 *strength, u32 n)
{
    (void)m;
    if (n != OMK_OPTICS_ROWS)
        return -1;
    note(T_OPTICS, entry, 0);
    memcpy(last_optics, strength, OMK_OPTICS_ROWS);
    if (entry < OMK_LOOK_MAX) {
        memcpy(optics_of[entry], strength, OMK_OPTICS_ROWS);
        optics_n[entry]++;
    }
    return 0;
}

static u32 f_grain_list(omk_mod *m, char (*files)[13], u32 max)
{
    (void)m;
    (void)files;
    (void)max;
    return 0;
}

static u32 f_lens_list(omk_mod *m, char (*names)[OMK_LENS_NAME], u32 max)
{
    static const char *const t[2] = {"monocle", "kolosov"};
    u32 i;

    (void)m;
    for (i = 0; i < lens_types && i < max; i++)
        strcpy(names[i], t[i]);
    return lens_types < max ? lens_types : max;
}

static u32 f_lens_codes(omk_mod *m, char (*codes)[OMK_LENS_CODE], u32 max)
{
    static const char *const c[2] = {"M", "K"};
    u32 i;

    (void)m;
    for (i = 0; i < lens_types && i < max; i++)
        strcpy(codes[i], c[i]);
    return i;
}

static int f_look_lens(omk_mod *m, u32 entry, u32 type, u32 variant)
{
    (void)m;
    lens_n++;
    lens_entry = entry;
    lens_type = type;
    lens_variant = variant;
    return type < lens_types && variant <= OMK_LENS_VARIANTS ? 0 : -1;
}

static u8 flags_got[OMK_LOOK_MAX];          /* look_flags: the last flags, how many, calls */
static u32 flags_n, flags_calls;

static int f_look_flags(omk_mod *m, const u8 *flags, u32 count)
{
    (void)m;
    if (count > OMK_LOOK_MAX)
        return -1;
    memcpy(flags_got, flags, count);
    flags_n = count;
    flags_calls++;
    return 0;
}

static omk_look_favs favs_got;              /* look_favs: the last one given, calls; favs_rc - the answer */
static u32 favs_calls;
static int favs_rc;

static int f_look_favs(omk_mod *m, const omk_look_favs *f)
{
    (void)m;
    favs_calls++;
    if (favs_rc)
        return favs_rc;
    favs_got = *f;
    return 0;
}

static omk_api fake;

static void fake_init(void)
{
    memset(&fake, 0, sizeof(fake));         /* anything FILMLOOK should not call stays 0: a crash is a finding */
    fake.version = OMK_API_VERSION;
    fake.size = sizeof(fake);
    fake.log = f_log;
    fake.cfg_str = f_cfg_str;
    fake.cfg_bool = f_cfg_bool;
    fake.alloc = f_alloc;
    fake.free = f_free;
    fake.store_open = f_store_open;
    fake.store_get = f_store_get;
    fake.store_set = f_store_set;
    fake.store_del = f_store_del;
    fake.file_open = f_file_open;
    fake.file_read = f_file_read;
    fake.file_close = f_file_close;
    fake.file_list_long = f_file_list_long;
    fake.res = f_res;
    fake.sleep = f_sleep;
    fake.ms = f_ms;
    fake.isp_override = f_isp_override;
    fake.isp_scope = f_isp_scope;
    fake.look_enable = f_look_enable;
    fake.look_list = f_look_list;
    fake.look_set = f_look_set;
    fake.look_get = f_look_get;
    fake.look_picture_size = f_look_picture_size;
    fake.every = f_every;
    fake.exif_comment = f_exif;
    fake.look_name = f_look_name;
    fake.look_art = f_look_art;
    fake.look_edits = f_look_edits;
    fake.grain_list = f_grain_list;
    fake.look_optics = f_look_optics;
    fake.lens_list = f_lens_list;
    fake.look_lens = f_look_lens;
    fake.look_flags = f_look_flags;
    fake.look_favs = f_look_favs;
    fake.lens_codes = f_lens_codes;
    fake.cfg_int = f_cfg_int;
}

/* ---- the reference: the bit-wise CRC-32 FILMLOOK had ---- */
static u32 crc_bitwise(const u8 *p, u32 n)
{
    u32 crc = ~0u, k;

    while (n--) {
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = crc & 1 ? crc >> 1 ^ 0xedb88320u : crc >> 1;
    }
    return ~crc;
}

static u32 file_crc(const char *name)
{
    static u8 b[MAX_FILE];
    char p[600];
    FILE *f;
    u32 n;

    snprintf(p, sizeof(p), "%s/%s", presets_dir, name);
    f = fopen(p, "rb");
    if (!f)
        return 0;
    n = (u32)fread(b, 1, sizeof(b), f);
    fclose(f);
    return crc_bitwise(b, n);
}

#define CHOSEN 5                            /* the preset the first run leaves chosen (the sixth by name) */

static void run_first(void)
{
    u32 i, k;

    CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
    CHECK(count >= 8 && count == count_of(T_OPEN));     /* every file read once, and no other read */
    CHECK(arts == count && count_of(T_ART) == count);   /* the bundled presets all have a cassette picture */
    for (i = 0; i < count; i++) {
        CHECK(opens_of(presets[i].file) == 1);
        CHECK(presets[i].crc == file_crc(presets[i].file));
        CHECK(i == 0 || cmp(presets[i - 1].file, presets[i].file) < 0);
    }
    for (i = 0, k = 0; i < ntrace; i++)     /* the pictures in the order of the list: entry 0, 1, ... */
        if (trace[i].what == T_ART)
            CHECK(trace[i].arg == k++);
    CHECK(first_of(T_ENABLE) >= 0 && first_of(T_ENABLE) < first_of(T_OPEN));   /* the services before the files */
    CHECK(!count_of(T_OVERRIDE) && !count_of(T_LOOK_SET) && !count_of(T_STOCK));
    CHECK(count_of(T_LIST) == 1 && trace[first_of(T_LIST)].arg == (count << 8 | 0));
    CHECK(pending == NOTHING && tick_fn == tick);
    CHECK(optics_all_given(0));             /* no store: the first preset chosen */
    CHECK(strstr(logtext, " presets in OMKIT\\FILMLOOK\\") && strstr(logtext, " cassette pictures, 0 presets without one"));

    /* the user chooses the look with preset CHOSEN + 1 and moves the shadows of its curve */
    look_active = 1;
    on_look(OMK_LOOK_ON, CHOSEN, 0);
    CHECK(count_of(T_OVERRIDE) == 1 && opens_of(presets[CHOSEN].file) == 2 && base_of == CHOSEN);
    now_ms += 100;
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 0, 3), 0);
    tick(0);
    CHECK(count_of(T_OVERRIDE) == 2 && presets[CHOSEN].e.tone[0] == 3 && presets[CHOSEN].key);
    CHECK(memcmp(blocks[0], blocks[1], ISPB_SIZE) != 0);       /* the edit changes the tables */
    /* the optics rows: shown (their group with the editors), the chosen preset's strengths given to core at its apply;
     * Bloom 3 - kept with the preset's edits and given to core at once, the tables not touched; a strength past the top
     * or a row past the last is not taken */
    CHECK(optics_on && last_edits.groups >> OMK_EDIT_OPTICS & 1 && count_of(T_OPTICS) == count + 2);   /* start, on, edit */
    CHECK(!last_optics[0] && !last_optics[1]);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_OPTICS, OMK_OPTICS_BLOOM, 3), 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_OPTICS, OMK_OPTICS_HALATION, 6), 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_OPTICS, 2, 1), 0);
    tick(0);
    CHECK(presets[CHOSEN].e.optics[OMK_OPTICS_BLOOM] == 3 && !presets[CHOSEN].e.optics[OMK_OPTICS_HALATION]);
    CHECK(count_of(T_OPTICS) == count + 3 && last_optics[OMK_OPTICS_BLOOM] == 3 && !last_optics[OMK_OPTICS_HALATION]);
    CHECK(count_of(T_OVERRIDE) == 2 && pending == NOTHING);
    CHECK(strstr(logtext, "preset 6: bloom 3") && !strstr(logtext, "halation 6"));
    store_write();
}

/* The block the ISP service must have got for preset i: its file's ISPB section with the preset's edits, built here
 * from the file - not from the module's base and work copies */
static void check_block(u32 i)
{
    static u8 file[MAX_FILE], ref[ISPB_SIZE];
    const u8 *ispb, *cani;
    char p[600];
    FILE *f;
    u32 n, ispb_n = 0, cani_n;

    snprintf(p, sizeof(p), "%s/%s", presets_dir, presets[i].file);
    f = fopen(p, "rb");
    CHECK(f != 0);
    if (!f)
        return;
    n = (u32)fread(file, 1, sizeof(file), f);
    fclose(f);
    CHECK(!isp_check(file, n, &ispb, &ispb_n, &cani, &cani_n) && ispb_n == ISPB_SIZE);
    if (ispb_n != ISPB_SIZE)
        return;
    memcpy(ref, ispb, ISPB_SIZE);
    edits_apply(ref, &presets[i].e);
    if (memcmp(ref, last_block, ISPB_SIZE)) {
        fprintf(stderr, "preset %u (%s): the block given differs from the file's with the edits\n", i + 1, presets[i].file);
        failed++;
    }
}

static void run_edits(void)
{
    static const signed char steps[][3] = {{3, 0, 0}, {3, -2, 0}, {3, -2, 7}, {-7, 5, -1}, {0, 0, 0}};
    omk_look_edits with, without;
    u32 i, k, j, n, t;

    CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
    CHECK(count >= 8);
    CHECK(!((uptr)base & 3) && !((uptr)work & 3) && !(ISPB_SIZE & 3));   /* the blocks are copied by words */
    look_active = 1;
    on_look(OMK_LOOK_ON, 0, 0);
    CHECK(count_of(T_OVERRIDE) == 1);
    check_block(0);
    for (i = 0; i < count; i++) {
        ntrace = 0;                         /* the trace holds 512 notes: counted from here */
        now_ms += 2000;
        on_look(OMK_LOOK_ENTRY, i, 0);      /* the dial: the tables at once */
        CHECK(count_of(T_OVERRIDE) == 1 && base_of == i && pending == NOTHING);
        check_block(i);
        for (k = 0; k < sizeof(steps) / sizeof(steps[0]); k++) {
            for (j = 0; j < 3; j++) {       /* a click of each point, then one tick: applied once */
                now_ms += 100;
                on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, j, steps[k][j]), 0);
            }
            n = count_of(T_OVERRIDE);
            tick_fn(0);
            CHECK(presets[i].e.tone[0] == steps[k][0] && presets[i].e.tone[1] == steps[k][1] && presets[i].e.tone[2] == steps[k][2]);
            CHECK(count_of(T_OVERRIDE) == n + 1 && pending == NOTHING);
            check_block(i);
            CHECK(last_edits.entry == i && last_edits.tone[0] == steps[k][0]);
        }
        /* API 25: the Color + Level row of a black-and-white preset (core told by look_flags): the rear dial's filter,
         * the front dial's level, a long OK - one row of weights in all three rows; a colour preset takes none */
        CHECK(flags_n == count && (flags_got[i] & OMK_LOOK_FLAG_MONO) == presets[i].mono);
        CHECK(!(last_edits.groups >> OMK_EDIT_LEVEL & 1) == !presets[i].mono);
        n = count_of(T_OVERRIDE);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LEVEL, 0, 3), 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LEVEL, 1, 3), 0);
        tick_fn(0);
        if (presets[i].mono) {
            CHECK(presets[i].e.filter == 3 && presets[i].e.level == 3 && count_of(T_OVERRIDE) == n + 1);
            check_block(i);
            CHECK(omk_ispb_mono(last_block));
            for (j = 0; j < 6; j++)
                CHECK(last_block[OMK_ISPB_MATRIX + j] == last_block[OMK_ISPB_MATRIX + 6 + j] &&
                      last_block[OMK_ISPB_MATRIX + j] == last_block[OMK_ISPB_MATRIX + 12 + j]);
            CHECK(last_edits.filter == 3 && last_edits.level == 3);
            on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LEVEL | OMK_EDIT_RESET, 0, 0), 0);
            tick_fn(0);
            CHECK(!presets[i].e.filter && !presets[i].e.level);
            check_block(i);
        } else {
            CHECK(!presets[i].e.filter && count_of(T_OVERRIDE) == n);
        }
    }
    CHECK(flags_calls == 1);
    for (i = 0, n = 0; i < count; i++)
        n += presets[i].mono;
    CHECK(n >= 4 && n < count);             /* the bundled presets: both kinds */
    /* The pace: the service takes tables 40 ms apart. An edit 10 ms after the last tables: the module waits out the
     * rest of its 41 ms first, then builds and gives the block once - never refused, never built twice */
    ntrace = 0;
    pace = 1;
    last_ok_ms = now_ms;
    applied_ms = now_ms;
    for (k = 0; k < 5; k++) {
        now_ms += 10;
        t = now_ms;
        n = count_of(T_OVERRIDE);
        slept_ms = 0;
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 1, (int)k - 2), 0);
        CHECK(pending == APPLY && edit_only);
        tick_fn(0);
        CHECK(pending == NOTHING && !refused && count_of(T_OVERRIDE) == n + 1);
        CHECK(slept_ms == 31 && now_ms == t + 31);
        check_block(count - 1);
    }
    now_ms += 500;                          /* a late edit: no wait */
    slept_ms = 0;
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 2, 4), 0);
    tick_fn(0);
    CHECK(!slept_ms && !refused && pending == NOTHING);
    check_block(count - 1);

    /* The editors' values: without Color/Vivid among the groups only the vertices' colours are left out */
    edits_show(base, work, &presets[count - 1].e, 1u << OMK_EDIT_TONE | 1u << OMK_EDIT_VIVID, &with);
    edits_show(base, work, &presets[count - 1].e, 1u << OMK_EDIT_TONE, &without);
    CHECK(!memcmp(with.curve, without.curve, sizeof(with.curve)) && !memcmp(with.tone, without.tone, sizeof(with.tone)));
    CHECK(with.vivid_mask == without.vivid_mask && !memcmp(with.vivid_hue, without.vivid_hue, sizeof(with.vivid_hue)));
    CHECK(!memcmp(with.vivid_base, without.vivid_base, sizeof(with.vivid_base)));
    CHECK(!memcmp(with.vivid, without.vivid, sizeof(with.vivid)) && with.filter == without.filter && with.level == without.level);
    for (i = 0, n = 0, t = 0; i < 12; i++)
        for (j = 0; j < 3; j++) {
            n += with.vivid_rgb[i][j] != 0;
            t += without.vivid_rgb[i][j] != 0;
        }
    CHECK(n > 0 && t == 0);
}

/* A later power-on with the look on in the store */
static void run_again(const char *what)
{
    int notnatural = !strcmp(what, "notnatural"), gone = !strcmp(what, "gone");
    int notlisted = !strcmp(what, "notlisted"), format2 = !strcmp(what, "format2");
    int early_want = !notnatural && !gone && !notlisted;
    char saved[OMK_NAME_MAX] = "";
    u32 i, opens;
    int at;

    f_store_open(0, 0);
    CHECK(f_store_get(0, KEY_PRESET, saved, sizeof(saved)) > 0);
    if (notnatural)
        look_set_rc = -4;
    if (gone)
        hidden = saved;
    if (notlisted)
        cfg_presets = "TRIX, GOLD";
    if (format2) {                          /* the record as FILMLOOK 1.5..1.12 wrote it, its padding not zero */
        for (i = 0; i < nrecs && recs[i].key < KEY_EDIT; i++)
            ;
        CHECK(i < nrecs && recs[i].len == sizeof(edit_rec));
        if (i < nrecs) {
            edit_rec *r = (edit_rec *)(void *)recs[i].data;

            CHECK(r->e.format == EDITS_FORMAT && r->e.optics[OMK_OPTICS_BLOOM] == 3);
            r->e.format = 2;
            r->e.optics[0] = 7;
            r->e.optics[1] = 9;
            r->e.filter = 3;                /* a filter of the earlier meaning (formats before 5): taken as none */
            r->e.level = 2;
        }
        store_write();
    }
    CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
    CHECK(count_of(T_LIST) == 1);
    if (early_want) {
        /* the stored preset's file is the first one opened; the look and its tables come before any other file */
        CHECK(trace[first_of(T_OPEN)].what == T_OPEN && !strcmp(trace[first_of(T_OPEN)].name, saved));
        at = first_of(T_OVERRIDE);
        CHECK(at > 0 && first_of(T_LOOK_SET) < at && first_of(T_LOOK_SET) > first_of(T_OPEN));
        for (i = 0, opens = 0; (int)i < at; i++)
            opens += trace[i].what == T_OPEN;
        CHECK(opens == 1);
        CHECK(count_of(T_LOOK_SET) == 1 && count_of(T_OVERRIDE) == 1);
        CHECK(count == count_of(T_OPEN) - 1 && opens_of(saved) == 2);
        CHECK(current == CHOSEN && !strcmp(presets[current].file, saved) && base_of == current);
        CHECK(presets[current].e.tone[0] == 3);            /* the stored edit is back, by the file's name and CRC */
        CHECK(!presets[current].e.filter && !presets[current].e.level);
        CHECK(presets[current].e.optics[OMK_OPTICS_BLOOM] == (format2 ? 0 : 3) && !presets[current].e.optics[1]);
        CHECK(trace[first_of(T_LIST)].arg == (count << 8 | CHOSEN));
        CHECK(optics_all_given(CHOSEN));    /* the stored strengths: the chosen preset's, the others 0 */
        for (i = 0; i < count; i++)
            CHECK(optics_of[i][OMK_OPTICS_BLOOM] == (i == CHOSEN && !format2 ? 3 : 0) && !optics_of[i][OMK_OPTICS_HALATION]);
        CHECK(active == 1 && pending == APPLY);
        CHECK(strstr(logtext, "its tables are on, before the presets are read"));
        CHECK(strstr(logtext, "edits of 1 presets restored") && strstr(logtext, "look restored, preset 6 '"));
        CHECK(!strstr(logtext, ") on, "));                 /* the preset's "on" line comes with the first tick */
        opens = count_of(T_OPEN);
        tick_fn(0);
        CHECK(pending == NOTHING && count_of(T_OPEN) == opens);    /* no file read for the first apply */
        CHECK(count_of(T_OVERRIDE) == 2 && !memcmp(blocks[0], blocks[1], ISPB_SIZE));   /* the same tables, edited */
        CHECK(count_of(T_EDITS) == 1 && last_edits.entry == CHOSEN && last_edits.tone[0] == 3);
        CHECK(count_of(T_OPTICS) == count + 1 && optics_n[CHOSEN] == 2 &&   /* at the start and the first tick */
              last_optics[OMK_OPTICS_BLOOM] == (format2 ? 0 : 3) && !last_optics[OMK_OPTICS_HALATION]);
        CHECK(strstr(logtext, "preset 6 '") && strstr(logtext, ") on, edited"));
        return;
    }
    CHECK(!strstr(logtext, "its tables are on, before the presets are read"));
    if (notnatural) {                       /* the file was read, core said no: asked once, nothing given */
        CHECK(count_of(T_LOOK_SET) == 1 && !count_of(T_OVERRIDE) && !count_of(T_STOCK));
        CHECK(active == 0 && pending == NOTHING && strstr(logtext, "look not restored, code -4"));
        CHECK(f_store_get(0, KEY_ACTIVE, &i, 4) == 4 && i == 0);
        return;
    }
    /* gone, notlisted: nothing before the list; the look comes back with the first preset of the list */
    CHECK(first_of(T_OVERRIDE) < 0 && count_of(T_LOOK_SET) == 1 && first_of(T_LOOK_SET) > first_of(T_LIST));
    CHECK(current == 0 && active == 1 && pending == APPLY && base_of != current);
    CHECK(notlisted ? count == 2 && !opens_of(saved) : opens_of(saved) == 1);
    tick_fn(0);
    CHECK(count_of(T_OVERRIDE) == 1 && base_of == 0 && opens_of(presets[0].file) == 2);
}

/* The favourites (API 25), an empty "card" at "favs", the same store at the later power-ons. favorites = 3: slot 1 the
 * chosen preset as it is, slot 2 with a curve edit, slot 3 the first preset; the same snapshot and a fourth refused;
 * a slot in force from another preset - an overlay: the working preset and every preset's edits untouched, the working
 * set back when the cursor leaves the row; slot 1 removed (the others a place up). "favsover": a power-on with a slot in
 * force (the cursor on its row at power-off) */
/* match_of as core got it last: for every preset the slot equal byte for byte to its record now (compared here without
 * the hashes), 0 past the presets; match that of the chosen preset */
static u8 recs_favs[FAVS_SIZE(OMK_FAV_MAX)];

static int match_ok(void)
{
    edit_rec r;
    u32 k, i, want;

    for (k = 0; k < OMK_LOOK_MAX; k++) {
        want = 0;
        if (favs && k < count) {
            favs_rec(&r, presets[k].file, presets[k].crc, &presets[k].e);
            for (i = 0; i < favs->count && !want; i++)
                if (!memcmp(&favs->slot[i], &r, sizeof(r)))
                    want = i + 1;
        }
        if (favs_got.match_of[k] != want) {
            fprintf(stderr, "    match_of[%u] %u, want %u\n", k, favs_got.match_of[k], want);
            return 0;
        }
    }
    return favs_got.match == (fav_on ? fav_on : current < count ? favs_got.match_of[current] : 0);
}

static void run_favs(const char *what)
{
    u32 n, i;

    cfg_favs = 3;
    if (!strcmp(what, "favsgone")) {        /* the store of "favsagain": slot 1's file changed, slot 2's not listed */
        f_store_open(0, 0);
        for (i = 0; i < nrecs && recs[i].key != KEY_FAVS; i++)
            ;
        CHECK(i < nrecs && recs[i].len == FAVS_SIZE(2));
        if (i < nrecs) {
            favs_t *f = (favs_t *)(void *)recs[i].data;

            f->slot[0].crc ^= 1;
            strcpy(f->slot[1].file, "NOSUCH.ISP");
        }
        store_write();
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(favs && favs->count == 0 && favs_got.count == 0 && favs_got.max == 3);
        CHECK(strstr(logtext, "changed, removed") && strstr(logtext, "favourite 2: NOSUCH.ISP not among the presets, removed"));
        CHECK(strstr(logtext, "favourites: 0 of 3 restored") && f_store_get(0, KEY_FAVS, &n, 4) < 0);
        return;
    }
    if (!strcmp(what, "favsover")) {        /* a copy of the "favsagain" card with slot 2 (the first preset, no edits) in
                                               force at power-off: its tables from the start (the early restore), the
                                               working set (the chosen preset, curve +3) untouched; the cursor leaves the
                                               row - the working set; slot 2 in force removed - none in force, the tables
                                               wait for core's next event; a record no slot has - the working set */
        edit_rec r;

        f_store_open(0, 0);
        CHECK(f_store_get(0, KEY_FAVS, recs_favs, sizeof(recs_favs)) == (int)FAVS_SIZE(2));
        memcpy(&r, recs_favs + FAVS_HEAD + sizeof(edit_rec), sizeof(r));
        f_store_set(0, KEY_FAVON, &r, sizeof(r), OMK_STORE_PERSIST);
        store_write();
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(strstr(logtext, r.file) && strstr(logtext, "its tables are on, before the presets are read"));
        CHECK(fav_on == 2 && fav_last == 2 && favs_got.on == 2 && favs_got.match == 2 && favs_got.last == 2 &&
              current == CHOSEN && base_of == 0 && strstr(logtext, "favourite 2 in force: "));
        look_active = 1;
        tick_fn(0);
        CHECK(last_edits.entry == 0 && last_edits.tone[1] == 0 && presets[CHOSEN].e.tone[1] == 3);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0), 0);
        CHECK(fav_on == 0 && last_edits.entry == CHOSEN && last_edits.tone[1] == 3 && base_of == CHOSEN &&
              f_store_get(0, KEY_FAVON, &r, sizeof(r)) < 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 2), 0);
        n = count_of(T_OVERRIDE);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_REMOVE, 2), 0);
        CHECK(fav_on == 0 && fav_gone && favs->count == 1 && favs_got.on == 0 && count_of(T_OVERRIDE) == n &&
              f_store_get(0, KEY_FAVON, &r, sizeof(r)) < 0);
        logtext[0] = 0;
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0), 0);   /* the slot in force gone: logged */
        CHECK(count_of(T_OVERRIDE) == n + 1 && last_edits.entry == CHOSEN && !fav_gone &&
              strstr(logtext, "working set back: preset "));
        return;
    }
    if (!strcmp(what, "favsagain")) {       /* the power-on after "favs": the two slots back, in their order, "-" */
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(favs && favs->count == 2 && favs_got.count == 2 && favs_got.last == 0 && favs_got.max == 3);
        CHECK(favs->slot[0].e.tone[1] == 3 && favs_got.slot[0].entry == CHOSEN && !strcmp(favs_got.slot[0].sum, "C"));
        CHECK(favs_got.slot[1].entry == 0 && favs_got.slot[1].sum[0] == 0);
        CHECK(strstr(logtext, "favourites: 2 of 3 restored"));
        /* match_of from the load: the chosen preset (its curve stored) slot 1, the first preset (its curve -2 stored) none */
        CHECK(match_ok() && favs_got.match_of[CHOSEN] == 1 && favs_got.match_of[0] == 0);
        return;
    }
    if (!strcmp(what, "favscut")) {         /* a copy of the "favsagain" card, favorites = 1: slot 2 removed, stored */
        cfg_favs = 1;
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(favs && favs->count == 1 && favs_got.count == 1 && favs_got.max == 1 && favs->slot[0].e.tone[1] == 3);
        CHECK(favs_got.slot[0].entry == CHOSEN && favs->slot[1].file[0] == 0);
        CHECK(strstr(logtext, "favourites: 1 beyond favorites = 1, removed") && strstr(logtext, "favourites: 1 of 1 restored"));
        CHECK(f_store_get(0, KEY_FAVS, &n, 4) == (int)FAVS_SIZE(1));
        return;
    }
    if (!strcmp(what, "favsoff")) {         /* favorites = 0: none, nothing asked of core */
        cfg_favs = 0;
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(!favs && !favs_calls && strstr(logtext, "favourites: off (favorites = 0)"));
        look_active = 1;
        on_look(OMK_LOOK_ON, CHOSEN, 0);
        tick_fn(0);
        CHECK(!(last_edits.groups >> OMK_EDIT_FAV & 1));
        return;
    }
    if (!strcmp(what, "favsnorow")) {       /* core without the row: favourites off, the store not touched */
        favs_rc = -2;
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(!favs && favs_calls == 1 && strstr(logtext, "favourites not available, code -2"));
        return;
    }
    CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
    CHECK(favs && fav_max == 3 && favs_calls == 1 && favs_got.count == 0 && favs_got.max == 3);
    CHECK(strstr(logtext, "favourites: 0 of 3 restored"));
    look_active = 1;
    on_look(OMK_LOOK_ON, CHOSEN, 0);
    tick_fn(0);
    CHECK(last_edits.groups >> OMK_EDIT_FAV & 1 && favs_got.match == 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_ADD, CHOSEN), 0);
    CHECK(favs->count == 1 && favs_got.count == 1 && favs_got.match == 1 && favs_got.slot[0].entry == CHOSEN);
    CHECK(strstr(logtext, "favourite 1 added: ") && strstr(logtext, " (no edits)"));
    CHECK(match_ok() && favs_got.match_of[CHOSEN] == 1 && favs_got.match_of[0] == 0);
    n = favs_calls;
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_ADD, CHOSEN), 0);
    CHECK(favs->count == 1 && strstr(logtext, "already favourite 1") && favs_calls == n);   /* nothing new for core */
    /* an edit without apply() (optics) tells core the match at once: Bloom 3 is no slot (Add), back to 0 slot 1 again */
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_OPTICS, OMK_OPTICS_BLOOM, 3), 0);
    CHECK(favs_got.match == 0 && favs_calls == n + 1 && match_ok() && favs_got.match_of[CHOSEN] == 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_OPTICS, OMK_OPTICS_BLOOM, 0), 0);
    CHECK(favs_got.match == 1 && favs_calls == n + 2 && match_ok());
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 1, 3), 0);
    tick_fn(0);
    CHECK(favs_got.match == 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_ADD, CHOSEN), 0);
    CHECK(favs->count == 2 && favs_got.match == 2 && !strcmp(favs_got.slot[1].sum, "C"));
    CHECK(strstr(logtext, "favourite 2 added: ") && strstr(logtext, " (C)"));
    on_look(OMK_LOOK_ENTRY, 0, 0);          /* the first preset, then INFO: its value names the entry the UI shows */
    tick_fn(0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_ADD, 0), 0);
    CHECK(favs->count == 3 && favs_got.slot[2].entry == 0 && favs_got.match == 3);
    CHECK(match_ok() && favs_got.match_of[0] == 3 && favs_got.match_of[CHOSEN] == 2);  /* the other preset's kept */
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 0, -2), 0);
    tick_fn(0);
    CHECK(match_ok() && favs_got.match_of[0] == 0 && favs_got.match_of[CHOSEN] == 2);  /* an edit: its own cell */
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_ADD, 0), 0);
    CHECK(favs->count == 3 && strstr(logtext, "favourites full (3), not added"));
    CHECK(f_store_get(0, KEY_FAVS, &n, 4) == (int)FAVS_SIZE(3));
    /* a slot is an overlay (the owner, 2026-12-14). The working set: the first preset with its curve -2; the chosen
       preset keeps its own curve +3. Slot 1 (the chosen preset, no edits) in force: its tables and its state in the
       editors (its entry), the working preset and every preset's edits untouched, the slot's record stored */
    {
        edit_rec r;
        u32 keys = presets[0].key;

        n = count_of(T_OVERRIDE);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 1), 0);
        CHECK(current == 0 && fav_on == 1 && fav_last == 1 && count_of(T_OVERRIDE) == n + 1 && base_of == CHOSEN);
        CHECK(presets[0].e.tone[0] == -2 && presets[CHOSEN].e.tone[1] == 3 && presets[0].key == keys);
        CHECK(favs_got.last == 1 && favs_got.match == 1 && favs_got.on == 1 && last_edits.entry == CHOSEN &&
              last_edits.tone[1] == 0 && strstr(logtext, "favourite 1 in force: "));
        CHECK(f_store_get(0, KEY_FAVON, &r, sizeof(r)) == (int)sizeof(r) && !memcmp(&r, &favs->slot[0], sizeof(r)));
        CHECK(match_ok() && favs_got.match_of[0] == 0 && favs_got.match_of[CHOSEN] == 2);
        for (i = 0; i < favs->count; i++)   /* the slots' optics strengths: the rows show them at a dial's step (A8) */
            CHECK(!memcmp(favs_got.slot[i].optics, favs->slot[i].e.optics, OMK_OPTICS_ROWS));
        /* the dial stopped on slot 2: the same preset with the slot's curve +3; a slot that is not there: nothing */
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 2), 0);
        CHECK(fav_on == 2 && favs_got.on == 2 && favs_got.match == 2 && last_edits.tone[1] == 3 &&
              count_of(T_OVERRIDE) == n + 2 && current == 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 7), 0);
        CHECK(fav_on == 2 && fav_last == 2 && count_of(T_OVERRIDE) == n + 2);
        /* the cursor leaves the row: the working set back as it was, the record gone, the slot's preset given its own
           optics strengths again (core's rows keep each preset's) */
        optics_n[CHOSEN] = 0;
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0), 0);
        CHECK(fav_on == 0 && favs_got.on == 0 && favs_got.match == 0 && count_of(T_OVERRIDE) == n + 3 && base_of == 0);
        CHECK(last_edits.entry == 0 && last_edits.tone[0] == -2 && presets[CHOSEN].e.tone[1] == 3);
        CHECK(f_store_get(0, KEY_FAVON, &r, sizeof(r)) < 0 && strstr(logtext, "working set back: preset 1 "));
        CHECK(optics_n[CHOSEN] == 1 && !memcmp(optics_of[CHOSEN], presets[CHOSEN].e.optics, OMK_OPTICS_ROWS));
        CHECK(match_ok());
        /* an edit of the working set with a slot in force (its OMK_FAV_LEAVE lost): the working set back first, the edit
           is the working preset's */
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 2), 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 2, 1), 0);
        tick_fn(0);
        CHECK(fav_on == 0 && presets[0].e.tone[2] == 1 && presets[CHOSEN].e.tone[2] == 0 && last_edits.entry == 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 2, 0), 0);
        tick_fn(0);
        /* slot 1 removed with slot 2 in force: the slot in force and the last chosen shifted (now 1) */
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 2), 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_REMOVE, 1), 0);
        CHECK(favs->count == 2 && fav_on == 1 && fav_last == 1 && favs_got.last == 1 && favs_got.on == 1 &&
              favs_got.match == 1 && favs_got.slot[0].entry == CHOSEN && favs_got.slot[1].entry == 0 &&
              strstr(logtext, "favourite 1 removed, 2 left"));
        CHECK(match_ok() && favs_got.match_of[CHOSEN] == 1 && favs_got.match_of[0] == 0);   /* the table again, renumbered */
        CHECK(f_store_get(0, KEY_FAVS, &n, 4) == (int)FAVS_SIZE(2));
        CHECK(f_store_get(0, KEY_FAVON, &r, sizeof(r)) == (int)sizeof(r) && !memcmp(&r, &favs->slot[0], sizeof(r)));
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0), 0);
        CHECK(fav_on == 0 && current == 0 && presets[CHOSEN].key && presets[CHOSEN].e.tone[1] == 3);   /* its own, stored */
        /* the look off with a slot in force, the cursor's leaving told after it: the working set is the state and the
           record is gone, no tables with the look off; at "on" the working set's tables, never the slot's */
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 1), 0);
        CHECK(fav_on == 1 && base_of == CHOSEN);
        look_active = 0;
        on_look(OMK_LOOK_OFF, 0, 0);
        tick_fn(0);
        n = count_of(T_OVERRIDE);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0), 0);
        tick_fn(0);
        CHECK(fav_on == 0 && count_of(T_OVERRIDE) == n && f_store_get(0, KEY_FAVON, &r, sizeof(r)) < 0);
        look_active = 1;
        on_look(OMK_LOOK_ON, 0, 0);
        tick_fn(0);
        CHECK(count_of(T_OVERRIDE) == n + 1 && base_of == 0 && last_edits.entry == 0 && last_edits.tone[0] == -2);
    }
    on_look(OMK_LOOK_ENTRY, CHOSEN, 0);     /* the chosen preset the working one again: the card of the next power-ons */
    tick_fn(0);
    store_write();                          /* the "card" of the next power-on */
    /* edits not kept (save_preset_edits = off): a step resets the preset left - its cell follows (no slot now); the first
     * preset's curve back to 0 makes it slot 2's snapshot */
    edits_save = 0;
    on_look(OMK_LOOK_ENTRY, 0, 0);
    tick_fn(0);
    CHECK(presets[CHOSEN].e.tone[1] == 0 && match_ok() && favs_got.match_of[CHOSEN] == 0 && favs_got.match == 0);
    on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_TONE, 0, 0), 0);
    tick_fn(0);
    CHECK(match_ok() && favs_got.match_of[0] == 2 && favs_got.match == 2);
    /* review B5: a name once longer leaves no tail - the lens or the tile long then short is the record of short at once;
       a record with a tail stored by an earlier build comes back clean */
    {
        edit_rec a, b;
        edits_t e = presets[0].e, g = presets[0].e;

        copy(e.lens, "LONGLENSNAME", LENS_TYPE);
        copy(e.tile, "LONGTILE.GRN", GRAIN_FILE);
        copy(e.lens, "K8", LENS_TYPE);
        copy(e.tile, "A.GRN", GRAIN_FILE);
        memset(g.lens, 0x55, LENS_TYPE);
        memset(g.tile, 0x55, GRAIN_FILE);
        copy(g.lens, "K8", LENS_TYPE);
        copy(g.tile, "A.GRN", GRAIN_FILE);
        favs_rec(&a, presets[0].file, presets[0].crc, &e);
        favs_rec(&b, presets[0].file, presets[0].crc, &g);
        CHECK(!memcmp(&a, &b, sizeof(a)) && favs_hash(&a) == favs_hash(&b));
        strcpy(g.lens, "K8");               /* a tail behind the terminator, as a record of an earlier build */
        g.lens[4] = 'X';
        g.tile[7] = 'Y';
        rec_clean(&g);
        favs_rec(&b, presets[0].file, presets[0].crc, &g);
        CHECK(!memcmp(&a, &b, sizeof(a)) && !g.lens[4] && !g.tile[7]);
    }
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: test_filmlook <work dir> <presets dir> <scenario>\n");
        return 2;
    }
    work_dir = argv[1];
    presets_dir = argv[2];
    fake_init();
    if (!strcmp(argv[3], "first")) {
        run_first();
    } else if (!strncmp(argv[3], "favs", 4)) {
        run_favs(argv[3]);
    } else if (!strcmp(argv[3], "edits")) {
        run_edits();
    } else if (!strcmp(argv[3], "lens")) {
        /* API 21: two lens types from core; a preset not edited takes lens_default (kolosov f/7); the rear dial's step
         * names the type (the variant kept), the front dial's the variant, a long OK Off; kept with the preset's edits */
        lens_types = 2;
        cfg_lens_default = "kolosov,3";
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(nltypes == 2 && ldef_type == 1 && ldef_v == 3 && strstr(logtext, "lens: 2 types (the first monocle)"));
        {   /* API 25: the types' codes from core; the summary names the lens by its code (kolosov f/7: "LK3") */
            char s[OMK_FAV_SUM];

            CHECK(!strcmp(lcodes[0], "M") && !strcmp(lcodes[1], "K"));
            fav_sum(0, &presets[0].e, s);
            CHECK(!strncmp(s, "LK3", 3) && (s[3] == 0 || s[3] == ' '));
        }
        look_active = 1;
        on_look(OMK_LOOK_ON, CHOSEN, 0);
        CHECK(lens_n >= 1 && lens_entry == CHOSEN && lens_type == 1 && lens_variant == 3);
        CHECK(last_edits.groups >> OMK_EDIT_LENS & 1 && !(edits_changed(&presets[CHOSEN].e) >> OMK_EDIT_LENS & 1));
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 0, 0), 0);
        CHECK(lens_type == 0 && lens_variant == 3 && !strcmp(presets[CHOSEN].e.lens, "monocle") &&
              presets[CHOSEN].e.lens_v == 3 && presets[CHOSEN].key);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 1, 4), 0);
        CHECK(lens_type == 0 && lens_variant == 4);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 1, 5), 0);    /* past the last variant: not taken */
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 0, 2), 0);    /* past the last type: not taken */
        CHECK(lens_type == 0 && lens_variant == 4 && strstr(logtext, "preset 6: lens monocle, variant 4"));
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 1, 0), 0);    /* the long OK: Off, the type kept */
        CHECK(lens_type == 0 && lens_variant == 0 && edits_changed(&presets[CHOSEN].e) >> OMK_EDIT_LENS & 1);
        {
            edit_rec r;

            CHECK(rec_get(presets[CHOSEN].key - KEY_EDIT, &r) && r.e.format == EDITS_FORMAT &&
                  !strcmp(r.e.lens, "monocle") && r.e.lens_v == 0);
        }
        /* a type core does not have (its table gone from the card): asked for all the same - core refuses it at the
         * stills; Off asks for nothing */
        copy(presets[CHOSEN].e.lens, "pinhole", LENS_TYPE);
        presets[CHOSEN].e.lens_v = 2;
        CHECK(lens_of(&presets[CHOSEN], &lens_variant) == -2 && lens_variant == 0);
        lens_publish();
        CHECK(lens_type == OMK_LENS_ABSENT && lens_variant == 2 &&
              strstr(logtext, "preset 6: lens pinhole not on the card: the stills without it"));
        presets[CHOSEN].e.lens_v = 0;
        CHECK(lens_of(&presets[CHOSEN], &lens_variant) == -1);
        lens_publish();
        CHECK(lens_type == 0 && lens_variant == 0);
        edits_reset(&presets[CHOSEN].e, OMK_EDIT_LENS);     /* back to the default */
        CHECK(lens_of(&presets[CHOSEN], &lens_variant) == 1 && lens_variant == 3);
    } else if (!strcmp(argv[3], "nolens")) {
        /* no lens types from core: no lens item, no call; a default set anyway is not used */
        cfg_lens_default = "monocle,2";
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        look_active = 1;
        on_look(OMK_LOOK_ON, CHOSEN, 0);
        on_look(OMK_LOOK_EDIT, OMK_EDIT_EVENT(OMK_EDIT_LENS, 1, 2), 0);
        CHECK(!nltypes && !lens_n && !(last_edits.groups >> OMK_EDIT_LENS & 1) && !presets[CHOSEN].e.lens[0]);
        CHECK(strstr(logtext, "lens: no lens types from core"));
    } else if (!strcmp(argv[3], "leftlook")) {
        /* the user leaves the look while the presets are read: the stand-in's look_get says so from the start (the
         * module asks only at the end of module_init) */
        look_leaves = 1;
        CHECK(module_init(&fake, (omk_mod *)&fake) == 0);
        CHECK(count_of(T_LOOK_SET) == 1 && count_of(T_OVERRIDE) == 1);     /* the early restore happened ... */
        CHECK(active == 0 && pending == STOCK);                            /* ... and is taken back */
        CHECK(strstr(logtext, "look turned off while the presets were read") && !strstr(logtext, "look restored"));
        tick_fn(0);
        CHECK(count_of(T_STOCK) == 1 && count_of(T_OVERRIDE) == 1 && pending == NOTHING);
    } else {
        run_again(argv[3]);
    }
    if (failed)
        fprintf(stderr, "---- the module's log ----\n%s", logtext);
    else
        printf("ok\n");
    return failed != 0;
}
