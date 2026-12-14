/* The lens of the look's stills: a lens type (monocle, kolosov, soft, pinhole, zone plate, sieve) and one of its variants,
 * made on the mosaic by the phase `raw` (core/fxphase.c, platform fxraw.c) through the image engine's programs.
 *
 *   [optics]
 *   lens = on                 ; the lens types for the look's owner (API 21), with the effects in RAW (effects = on)
 *
 * What is on the card (core reads it once, at start):
 *   OMKIT\LENS\<TYPE>.LNS     a type's table (OLNS, omk_lens.h): its variants' records, one f-number at one width each;
 *                             a type is listed when its table is there, passes the checks and has a record of mode raw
 *                             (omk_fxlens.h) at the small picture's width FXLENS_WIDTH for a variant
 * Each record of mode raw is checked (its tables in colour and in black and white, omk_fxlens.h) and kept in the arena
 * for good (lens_raw_read); the types are listed to the look's owner and its choice (API 21) goes to the phase's driver
 * (lens_raw_now, fxphase_look). A variant without such a record is listed but its stills go without the lens (said at
 * start). A type the owner asks for that is not listed (its table gone from the card: OMK_LENS_ABSENT) gives
 * DRV_LENS_ABSENT: its stills go without the lens, refused (the EXIF flag). The lens's programs are the phase's
 * (OMKIT\DSP, fxphase.c). */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_lens.h"
#include "omk_look.h"
#include "omk_mod.h"
#include "omk_drv.h"
#include "omk_fxlens.h"

#define LENS_DIR "LENS"
/* The types: the name (lens_list), the table's file, the variants' f-numbers x 10 and their names. The variants of
 * monocle and kolosov: f/5.6, 6, 7, 8 with the edge strength +1, +1.25, +1.5, +2 in their records; soft (a portrait
 * soft-focus lens): f/5 to f/4, its glow growing; pinhole: the hole's diameter, 0.3, 0.2, 0.4, 0.5 mm (f/167, f/250,
 * f/125, f/100; the 0.2 mm hole's diffraction makes it softer than the 0.3 mm one, so the softness grows with the
 * variant), the record's f-number its own; zone plate: the plate's f-number, from f/107 (the mildest) to f/38 (the
 * haziest); sieve (a soft-focus lens with a sieve stop): f/4 to f/11, its ring around the lights. Monocle and kolosov
 * are the softest at variant 1, the others at 4. A variant's record is found by its f-number, not by its place in the
 * table */
typedef struct {
    const char *name, *file;
    u16 n10[OMK_LENS_VARIANTS];
    const char *vname[OMK_LENS_VARIANTS];
} lens_type;

static const lens_type types[] = {
    {"monocle", "MONOCLE.LNS", {56, 60, 70, 80}, {"f/5.6", "f/6", "f/7", "f/8"}},
    {"kolosov", "KOLOSOV.LNS", {56, 60, 70, 80}, {"f/5.6", "f/6", "f/7", "f/8"}},
    {"soft", "SOFT.LNS", {50, 46, 43, 40}, {"f/5", "f/4.6", "f/4.3", "f/4"}},
    {"pinhole", "PINHOLE.LNS", {1667, 2500, 1250, 1000}, {"0.3 mm", "0.2 mm", "0.4 mm", "0.5 mm"}},
    {"zone plate", "ZONEPL.LNS", {1066, 754, 533, 377}, {"f/107", "f/75", "f/53", "f/38"}},
    {"sieve", "SIEVE.LNS", {40, 56, 80, 110}, {"f/4", "f/5.6", "f/8", "f/11"}},
};
#define TYPES (sizeof(types) / sizeof(types[0]))
typedef char lens_sets_fit[TYPES * OMK_LENS_VARIANTS <= DRV_LENS_SETS && TYPES <= OMK_LENS_TYPES ? 1 : -1];

static struct {
    int on;                                 /* the records read: lens_list gives the types */
    u32 n;                                  /* types listed */
    u8 type[TYPES];                         /* the listed one's index in types[] */
    u8 sets[TYPES];                         /* bit v - 1: variant v's record read */
    omk_mod *owner;
    int known;                              /* the owner gave a choice */
    u32 entry, ltype, variant;              /* ... its entry, the listed type (OMK_LENS_ABSENT - one not listed), the
                                               variant 0..4 */
#ifdef OMK_DEBUG
    u32 forced;                             /* the set by [debug] fx_lens_set, whatever the choice (0 - none) */
#endif
} ls;

/* ---- the table (plain C) ---- */

static u32 rd16(const u8 *p)
{
    return p[0] | (u32)p[1] << 8;
}

static u32 rd32(const u8 *p)
{
    return rd16(p) | rd16(p + 2) << 16;
}

/* Bytes a record of these fields needs at least (tables.py's pack_entry; mode raw: omk_fxlens.h's fxlens_rec_need) */
static u32 rec_need(u32 mode, u32 levels, u32 bases, u32 flags)
{
    u32 n = LENS_REC_HEAD;

    if (mode == LENS_MODE_RAW)
        return n + 16 + 2 * (3 * levels * LENS_NODES + 4 * LENS_NODES + 15);
    if (bases)
        n += 2 * 3 * bases * (levels + 1) + 2 * 3 * bases;
    n += 2 * LENS_NODES + 2 * 3 * LENS_NODES + 2 * 3 * 5;
    if (mode == 2)
        n += 2 * 3 * 9 * 9;
    if (flags & 8)
        n += 4 + 2 * 3 * LENS_NODES;        /* the tile bank's head; its kernels are checked by the length alone */
    return n;
}

int lens_table_parse(const u8 *b, u32 len, lens_table *t)
{
    u32 i, off, sz, n;
    lens_rec *r;

    if (len < LENS_HEAD)
        return LENS_E_SHORT;
    if (b[0] != 'O' || b[1] != 'L' || b[2] != 'N' || b[3] != 'S' || rd16(b + 4) != 1)
        return LENS_E_MAGIC;
    n = rd16(b + 6);
    if (!n || n > LENS_RECS)
        return LENS_E_COUNT;
    if (crc32_update(0, b + LENS_HEAD, len - LENS_HEAD) != rd32(b + 28))
        return LENS_E_CRC;
    for (i = 0; i < 16; i++)
        t->name[i] = b[8 + i] >= 32 && b[8 + i] < 127 ? (char)b[8 + i] : 0;
    t->name[16] = 0;
    t->n0 = rd16(b + 24);
    for (i = 0, off = LENS_HEAD; i < n; i++, off += sz) {
        if (len - off < LENS_REC_HEAD)
            return LENS_E_SHORT;
        sz = rd16(b + off);
        r = &t->rec[i];
        r->off = off;
        r->bytes = sz;
        r->n10 = rd16(b + off + 2);
        r->width = rd16(b + off + 4);
        r->mode = b[off + 6];
        r->levels = b[off + 7];
        r->bases = b[off + 8];
        r->flags = b[off + 9];
        if (sz < LENS_REC_HEAD || sz & 15 || sz > len - off || r->mode > LENS_MODE_RAW || !r->width || !r->n10 ||
            (r->mode >= 2) != !r->bases || r->levels > (r->mode == LENS_MODE_RAW ? 3u : 16u) || r->bases > 8 ||
            sz < rec_need(r->mode, r->levels, r->bases, r->flags))
            return sz > len - off ? LENS_E_SHORT : LENS_E_REC;
    }
    if (off != len)
        return LENS_E_SHORT;                /* bytes past the records would be under the CRC but no record's */
    t->n = n;
    return LENS_OK;
}

const char *lens_table_error(int e)
{
    switch (e) {
    case LENS_OK: return "ok";
    case LENS_E_SHORT: return "not the length its records say";
    case LENS_E_MAGIC: return "not a lens table of version 1";
    case LENS_E_COUNT: return "no records or too many";
    case LENS_E_CRC: return "CRC";
    case LENS_E_REC: return "a record's fields or length";
    }
    return "?";
}

int lens_table_find(const lens_table *t, u32 n10, u32 width)
{
    u32 i;

    for (i = 0; i < t->n; i++)
        if (t->rec[i].n10 == n10 && t->rec[i].width == width)
            return (int)i;
    return -1;
}

/* ---- start ---- */

static u32 set_of(u32 ti, u32 v)
{
    return 1 + ti * OMK_LENS_VARIANTS + (v - 1);
}

/* A file of the OMKit folder into b (max bytes): its length, 0 - not there or empty, max + 1 - longer */
static u32 read_file(const char *dir, const char *name, u8 *b, u32 max)
{
    char path[OMK_PATH_MAX];
    void *fp;
    u32 n = 0, got;

    if (omk_path(path, dir, name) || !(fp = drv_fopen(path, "r")))
        return 0;
    while (n <= max && (got = drv_fread(b + n, 1, max + 1 - n, fp)) != 0)
        n += got;
    drv_fclose(fp);
    return n;
}

/* ---- the owner's choice ---- */

/* The lens item of the look's column (the first call): the types' names to the driver. A module that has not taken the
 * look yet gets the types all the same - the item then never shows (logged) */
static void lens_item(void)
{
    const char *names[OMK_LENS_TYPES];
    u32 i;
    int rc;

    for (i = 0; i < ls.n && i < OMK_LENS_TYPES; i++)
        names[i] = types[ls.type[i]].name;
    rc = drv_look_lens_types(names, i);
    if (rc)
        log_printf(OMK_LOG_WARN, "lens: the look's column has no lens item, code %d (the stills keep the owner's choice)",
                   rc);
}

u32 lens_list(omk_mod *m, char (*names)[OMK_LENS_NAME], u32 max)
{
    u32 i, k;

    if (!m || !ls.on || (ls.owner && ls.owner != m) || (!ls.owner && m->state != MOD_LOADING))
        return 0;
    if (!ls.owner && ls.n)
        lens_item();
    ls.owner = m;
    for (i = 0; i < ls.n && i < max && names; i++) {
        for (k = 0; types[ls.type[i]].name[k] && k < OMK_LENS_NAME - 1; k++)
            names[i][k] = types[ls.type[i]].name[k];
        names[i][k] = 0;
    }
    return ls.n;
}

/* ---- the types' short codes (plain C) ---- */

/* The letters of s (a..z, A..Z; the rest skipped), lower case, at most n of them, into l: how many */
static u32 letters(const char *s, char *l, u32 n)
{
    u32 k = 0;
    char c;

    for (; *s && k < n; s++) {
        c = *s;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c >= 'a' && c <= 'z')
            l[k++] = c;
    }
    return k;
}

/* Whether another name of names[0..n) than i starts with the k letters a */
static int shared_start(const char *const *names, u32 n, u32 i, const char *a, u32 k)
{
    char b[OMK_LENS_CODE - 1];
    u32 j, m;

    for (j = 0; j < n; j++) {
        if (j == i || letters(names[j], b, k) != k)
            continue;
        for (m = 0; m < k && a[m] == b[m]; m++)
            ;
        if (m == k)
            return 1;
    }
    return 0;
}

u32 lens_code_of(const char *const *names, u32 n, u32 i, char *code)
{
    char a[OMK_LENS_CODE - 1];
    u32 len = i < n ? letters(names[i], a, sizeof(a)) : 0, k;

    for (k = 1; k < len && shared_start(names, n, i, a, k); k++)
        ;
    if (!len)
        k = 0;
    for (len = 0; len < k; len++)
        code[len] = len ? a[len] : (char)(a[len] - 'a' + 'A');
    code[k] = 0;
    return k;
}

u32 lens_codes_all(char (*codes)[OMK_LENS_CODE], u32 max)
{
    const char *names[TYPES];
    u32 i;

    for (i = 0; i < TYPES; i++)
        names[i] = types[i].name;
    for (i = 0; i < TYPES && i < max; i++)
        lens_code_of(names, TYPES, i, codes[i]);
    return i;
}

u32 lens_codes(omk_mod *m, char (*codes)[OMK_LENS_CODE], u32 max)
{
    char all[TYPES][OMK_LENS_CODE];
    u32 i, k;

    if (!m || !ls.on || ls.owner != m || !codes)
        return 0;
    lens_codes_all(all, TYPES);              /* over the whole table: a type's code does not depend on the card */
    for (i = 0; i < ls.n && i < max; i++)
        for (k = 0; k < OMK_LENS_CODE; k++)
            codes[i][k] = all[ls.type[i]][k];
    return i;
}

/* The set of the owner's choice, 0 none (no variant, or no record of mode raw of it), DRV_LENS_ABSENT - a type not
 * listed */
static u32 lens_set_chosen(void)
{
    if (!ls.on || !ls.known || !ls.variant)
        return 0;
    if (ls.ltype == OMK_LENS_ABSENT)
        return DRV_LENS_ABSENT;
    if (ls.ltype >= ls.n)
        return 0;
    return ls.sets[ls.type[ls.ltype]] >> (ls.variant - 1) & 1 ? set_of(ls.type[ls.ltype], ls.variant) : 0;
}

int lens_look(u32 entry, u32 type, u32 variant)
{
    if (!ls.on)
        return -2;
    if ((type >= ls.n && type != OMK_LENS_ABSENT) || variant > OMK_LENS_VARIANTS)
        return -1;
    ls.entry = entry;
    ls.ltype = type;
    ls.variant = variant;
    ls.known = 1;
    return 0;
}

/* ---- the lens on the mosaic (the phase `raw`, core/fxphase.c) ---- */

/* The type's variant's record of mode raw in the table t read into buf: checked (its tables in colour and in black and
 * white, omk_fxlens.h), copied into an arena block. Its address, 0 - none (said) */
static u8 *raw_take(u32 ti, u32 v, const u8 *buf, const lens_table *t, fxlens_rec *fr, fxlens_tab *tab)
{
    const lens_type *ty = &types[ti];
    int i = lens_table_find(t, ty->n10[v - 1], FXLENS_WIDTH), rc;
    u8 *rec;

    if (i < 0)
        return 0;
    if (t->rec[i].mode != LENS_MODE_RAW) {
        log_printf(OMK_LOG_WARN, "lens: %s %s: its record at the width %u is not of mode raw", ty->name, ty->vname[v - 1],
                   FXLENS_WIDTH);
        return 0;
    }
    rc = fxlens_parse(buf + t->rec[i].off, t->rec[i].bytes, fr);
    if (!rc)
        rc = fxlens_tables(fr, 0, tab);
    if (!rc)
        rc = fxlens_tables(fr, 1, tab);
    if (rc) {
        log_printf(OMK_LOG_WARN, "lens: %s %s: its record of mode raw refused: %s", ty->name, ty->vname[v - 1],
                   fxlens_why(rc));
        return 0;
    }
    rec = mem_alloc(t->rec[i].bytes);
    if (!rec) {
        log_printf(OMK_LOG_WARN, "lens: %s %s: no memory for its record", ty->name, ty->vname[v - 1]);
        return 0;
    }
    mem_copy(rec, buf + t->rec[i].off, t->rec[i].bytes);
    return rec;
}

u32 lens_raw_read(u32 *rec, u32 *crc, u32 n)
{
    lens_table *t;
    fxlens_rec *fr;
    fxlens_tab *tab;
    u8 *buf, *r;
    u32 ti, v, k, len, got = 0, made;
    int e;

    for (k = 0; k < n; k++)
        rec[k] = crc[k] = 0;
    buf = mem_alloc(LENS_FILE_MAX + 1);
    t = mem_alloc(sizeof(*t));
    fr = mem_alloc(sizeof(*fr));
    tab = mem_alloc(sizeof(*tab));
    if (!buf || !t || !fr || !tab) {
        log_printf(OMK_LOG_WARN, "lens: no memory to read the tables: no lens on the mosaic");
        got = 0;
        goto out;
    }
    for (ti = 0; ti < TYPES; ti++) {
        len = read_file(LENS_DIR, types[ti].file, buf, LENS_FILE_MAX);
        if (!len)
            continue;
        e = len > LENS_FILE_MAX ? LENS_E_SHORT : lens_table_parse(buf, len, t);
        if (e) {
            log_printf(OMK_LOG_WARN, "lens: %s\\%s: %s: %s not offered", LENS_DIR, types[ti].file, lens_table_error(e),
                       types[ti].name);
            continue;
        }
        for (v = 1, made = 0; v <= OMK_LENS_VARIANTS; v++) {
            k = set_of(ti, v);
            if (k > n || !(r = raw_take(ti, v, buf, t, fr, tab)))
                continue;
            rec[k - 1] = (u32)(uptr)r;
            crc[k - 1] = crc32_update(0, r, fxlens_rd16(r));
            ls.sets[ti] |= (u8)(1u << (v - 1));
            made++;
        }
        if (made)
            ls.type[ls.n++] = (u8)ti;
        got += made;
        log_printf(made == OMK_LENS_VARIANTS ? OMK_LOG_INFO : OMK_LOG_WARN, "lens: %s: %u of %u variants on the mosaic "
                   "(records of mode raw, '%s')%s", types[ti].name, made, OMK_LENS_VARIANTS, t->name,
                   made < OMK_LENS_VARIANTS ? " - the others' stills go without the lens" : "");
    }
    if (got)
        ls.on = 1;
out:
    mem_free(buf);
    mem_free(t);
    mem_free(fr);
    mem_free(tab);
    return got;
}

u32 lens_raw_find(const char *type, u32 variant)
{
    u32 i;

    for (i = 0; i < ls.n; i++)
        if (str_ieq(type, types[ls.type[i]].name) && variant >= 1 && variant <= OMK_LENS_VARIANTS &&
            (ls.sets[ls.type[i]] >> (variant - 1) & 1))
            return set_of(ls.type[i], variant);
    return 0;
}

#ifdef OMK_DEBUG
void lens_raw_force(u32 set)
{
    ls.forced = set;
}
#endif

u32 lens_raw_now(void)
{
    if (!ls.on)
        return 0;
#ifdef OMK_DEBUG
    if (ls.forced)
        return ls.forced;
#endif
    return drv_look_active() ? lens_set_chosen() : 0;   /* the owner's choice while the look is active */
}

void lens_set_name(u32 set, char *s, u32 n)
{
    const lens_type *ty;
    const char *v;
    u32 k = 0;

    if (!n)
        return;
    if (set && set <= TYPES * OMK_LENS_VARIANTS) {
        ty = &types[(set - 1) / OMK_LENS_VARIANTS];
        v = ty->vname[(set - 1) % OMK_LENS_VARIANTS];
        for (; ty->name[k] && k + 1 < n; k++)
            s[k] = ty->name[k];
        if (k + 1 < n)
            s[k++] = ' ';
        for (; *v && k + 1 < n; v++)
            s[k++] = *v;
    }
    s[k] = 0;
}
