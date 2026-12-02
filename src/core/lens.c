/* The lens of the look's stills: a lens type (monocle, kolosov; later soft focus, pinhole) and one of its variants, made
 * by the image engine in the optics layer's worker (opticsdrv.c, lensjob.h) through the DSP service (dsp.c).
 *
 *   [optics]
 *   lens = on                 ; the lens types for the look's owner (API 21), with the optics layer (layer = on)
 *   ; a debug build's: lens_layer (the lens's layer width, 1296 or 648), lens_kernel, lens_grain (on: their
 *   ; containers used when on the card)
 *
 * What is on the card (core reads it once, at start):
 *   OMKIT\LENS\<TYPE>.LNS     a type's table (OLNS, omk_lens.h): its variants' records, one f-number at one layer width
 *                             each; a type is listed when its table is there and passes the checks
 *   OMKIT\DSP\LENSC.DSP       the cells: the picture's cells into the layer (F_l) } both needed: without either no
 *   OMKIT\DSP\LENSL.DSP       the layer's words over F_l                         } still gets the lens (said at start)
 *   OMKIT\DSP\LENSK.DSP       the kernel, band by band over the picture in place: without it the layer alone
 *   OMKIT\DSP\LENSG.DSP       the look's grain after the kernel: with it the look's stills with a lens take the route
 *                             without the stock grain (the kernel would soften it) and get the grain from here;
 *                             without it the stock grain stays (under the kernel)
 * Each .DSP of the lens is a container (OMKC, omk_lensc.h): its programs and its jobs in their order, each job a
 * program, its parameter block's template and the fixups the worker applies (lensjob.h); its tables' recipe, the block
 * the worker makes for a set (lenstab.h). The containers are built for one picture and layer size (their geometry):
 * the worker checks the still's planes against it. Core checks each container once: its CRC, its directory and
 * fixups, its programs' heads (format 1), the same picture and layer as the cells' container, recipes that do not
 * overlap; and each variant's record against what the containers read of it (levels, bases, the fields' bytes).
 * The lens's layer is LENS_WIDTH wide (the height by the picture's aspect); a variant is the record of its f-number at
 * that width; a variant without one is listed but its stills go without the lens (said at start). The edge strength of a
 * variant (+1 .. +2) is in its record: the tables are fitted with it.
 *
 * Memory: the variants' records and the jobs' blocks are the DSP service's blocks of the arena (uncached), given to the
 * driver once and never freed or changed - a request of the engine given up may still read them. The containers live in
 * the optics pool (omk_drv.h): the CPU layer's work buffer made large enough for them (lens_pool_bytes, at the optics
 * setup), each at the place given to the driver once. The pool holds either the containers or the layer's planes: a
 * still with a lens gets no Bloom and Halation, one without a lens no engine work, and the arena has no room for both
 * next to the grain's tile slot (the camera: 1.26 + 0.83 MB of 2.84). The core loop gives the pool to what the owner's
 * choice needs (pool_service): to the layer as soon as no job with the lens is under way and no request of the engine
 * is pending; to the lens by reading the containers again into their places, each checked against its CRC of the
 * start (~1 s on the camera: until then the look's stills get neither). The choice must hold POOL_DELAY_MS first. Without
 * a pool (no layer's buffer) the containers are DSP blocks as before. The choice is a set number (type x variant), which
 * the jobs take when they are listed. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_dsp.h"
#include "omk_lens.h"
#include "omk_lensc.h"
#include "omk_isp.h"
#include "omk_look.h"
#include "omk_mod.h"
#include "omk_power.h"

#define LENS_DIR "LENS"
#define LENS_WIDTH 1296                     /* the lens's layer (R21): 1296 x 972, a cell of 4 pixels; 648 the spare */
#define LENS_CONT_MAX 0x100000u             /* the largest container read: the kernel's at 1296 is 0.45 MB, the layer's 0.54 */
#define LENS_LEVELS 7                       /* the pyramid's levels L and the halo's bases J the containers are built for */
#define LENS_BASES 2
#define POOL_DELAY_MS 500                   /* the owner's choice held this long before the pool is switched (the dial may
                                               still be turning; reading the containers takes ~1 s) */
#define POOL_ROWS_MS 10000                  /* the switch waits for the jobs listed with what the pool holds at most this
                                               long (a job that never ended keeps its row), then for the worker and the
                                               engine alone */
#define POOL_CHUNK 0x10000u                 /* the containers read again a piece at a time: the power-off gate between */

/* The programs, by kind (omk_drv.h's DRV_LENS_*: L1, the kernel, the grain, L2) */
static const char *const prog_file[DRV_LENS_PROGS] = {"LENSC.DSP", "LENSK.DSP", "LENSG.DSP", "LENSL.DSP"};

/* The types: the name (lens_list), the table's file, the variants' f-numbers x 10 and their names. The variants of
 * monocle and kolosov: f/5.6, 6, 7, 8 with the edge strength +1, +1.25, +1.5, +2 in their records */
typedef struct {
    const char *name, *file;
    u16 n10[OMK_LENS_VARIANTS];
    const char *vname[OMK_LENS_VARIANTS];
} lens_type;

static const lens_type types[] = {
    {"monocle", "MONOCLE.LNS", {56, 60, 70, 80}, {"f/5.6", "f/6", "f/7", "f/8"}},
    {"kolosov", "KOLOSOV.LNS", {56, 60, 70, 80}, {"f/5.6", "f/6", "f/7", "f/8"}},
};
#define TYPES (sizeof(types) / sizeof(types[0]))
typedef char lens_sets_fit[TYPES * OMK_LENS_VARIANTS <= DRV_LENS_SETS && TYPES <= OMK_LENS_TYPES ? 1 : -1];

static struct {
    int on;                                 /* the types read: lens_list gives them */
    u32 width;                              /* the optics layer's width */
    u32 n;                                  /* types listed */
    u8 type[TYPES];                         /* the listed one's index in types[] */
    u8 sets[TYPES];                         /* bit v - 1: variant v's set given to the driver */
    u32 progs;                              /* bit k: the container of kind k (DRV_LENS_*) */
    u8 *rec[TYPES][OMK_LENS_VARIANTS];      /* the variants' records read (the arena), given as sets after the containers */
    omk_mod *owner;
    int known;                              /* the owner gave a choice */
    u32 entry, ltype, variant;              /* ... its entry, the listed type, the variant 0..4 */
    u32 pushed;                             /* the set given to the driver: 0 none, ~0 not yet */
    u32 told;                               /* the set logged, ~0 not yet */
    u32 tone_told;                          /* the lens's tone logged: its kind | white << 8 | black << 16, ~0 not yet */
    /* The optics pool: the containers' places and sizes (lens_pool_bytes) and CRCs (as read at start) */
    u32 pool;                               /* 1 - the containers live in the pool */
    u8 *pool_base;
    u32 pool_need;
    u32 at[DRV_LENS_PROGS], size[DRV_LENS_PROGS], crc[DRV_LENS_PROGS];
    u32 holds;                              /* what is whole in it (DRV_POOL_*; NONE - neither) */
    u32 out;                                /* 1 - given up in the driver, not given to anyone again yet */
    u32 goal, goal_ms;                      /* what it should hold for the owner's choice, since when */
    u32 rel_ms;                             /* the release asked first at (while out) */
    u32 waited;                             /* a line said: 1 the rows not waited for any more, 2 the engine pending */
    int dead;                               /* the containers not as at the start: no lens until a restart */
} ls = {.pushed = ~0u, .told = ~0u, .tone_told = ~0u};

/* ---- the table (plain C) ---- */

static u32 rd16(const u8 *p)
{
    return p[0] | (u32)p[1] << 8;
}

static u32 rd32(const u8 *p)
{
    return rd16(p) | rd16(p + 2) << 16;
}

/* Bytes a record of these fields needs at least (tables.py's pack_entry) */
static u32 rec_need(u32 mode, u32 levels, u32 bases, u32 flags)
{
    u32 n = LENS_REC_HEAD;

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
        if (sz < LENS_REC_HEAD || sz & 15 || sz > len - off || r->mode > 2 || !r->width || !r->n10 ||
            (r->mode == 2) != !r->bases || r->levels > 16 || r->bases > 8 ||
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

/* L1 and L2 are there: the stills can get the lens */
static int lens_progs_ok(void)
{
    return (ls.progs >> DRV_LENS_CELLS & 1) && (ls.progs >> DRV_LENS_LAYER & 1);
}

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

/* Type ti's table: the variants' records at the layer's width into the arena (ls.rec; their sets are given after the
 * containers, give_sets). 1 - listed */
static int load_type(u32 ti, u8 *buf, lens_table *t)
{
    const lens_type *ty = &types[ti];
    u32 n, v;
    int e, i;
    u8 *rec;

    n = read_file(LENS_DIR, ty->file, buf, LENS_FILE_MAX);
    if (!n)
        return 0;                           /* not on the card: the type is not offered */
    e = n > LENS_FILE_MAX ? LENS_E_SHORT : lens_table_parse(buf, n, t);
    if (e) {
        log_printf(OMK_LOG_WARN, "lens: %s\\%s: %s: %s not offered", LENS_DIR, ty->file, lens_table_error(e), ty->name);
        return 0;
    }
    for (v = 1; v <= OMK_LENS_VARIANTS; v++) {
        i = lens_table_find(t, ty->n10[v - 1], ls.width);
        if (i < 0)
            continue;
        if (t->rec[i].levels != LENS_LEVELS || t->rec[i].bases != LENS_BASES) {
            log_printf(OMK_LOG_WARN, "lens: %s %s: its record has %u levels and %u bases, the programs %u and %u",
                       ty->name, ty->vname[v - 1], t->rec[i].levels, t->rec[i].bases, LENS_LEVELS, LENS_BASES);
            continue;
        }
        rec = dsp_block(t->rec[i].bytes);
        if (!rec) {
            log_printf(OMK_LOG_WARN, "lens: %s %s: no memory for its record", ty->name, ty->vname[v - 1]);
            continue;
        }
        mem_copy(rec, buf + t->rec[i].off, t->rec[i].bytes);
        ls.rec[ti][v - 1] = rec;
    }
    log_printf(OMK_LOG_INFO, "lens: %s (%s, '%s', %u records) read", ty->name, ty->file, t->name, t->n);
    return 1;
}

/* The variants' records read as the driver's sets: each record must hold what the containers read of it (rec_need) */
static void give_sets(u32 rec_need)
{
    const lens_type *ty;
    drv_lens_set s;
    u32 i, ti, v, k, n, bytes, made;

    for (i = 0; i < ls.n; i++) {
        ti = ls.type[i];
        ty = &types[ti];
        for (v = 1, made = 0; v <= OMK_LENS_VARIANTS; v++) {
            if (!ls.rec[ti][v - 1])
                continue;
            bytes = ls.rec[ti][v - 1][0] | (u32)ls.rec[ti][v - 1][1] << 8;
            if (bytes < rec_need) {
                log_printf(OMK_LOG_WARN, "lens: %s %s: its record has %u bytes, the programs read %u", ty->name,
                           ty->vname[v - 1], bytes, rec_need);
                continue;
            }
            mem_set(&s, 0, sizeof(s));
            s.rec = (u32)(uptr)ls.rec[ti][v - 1];
            s.rec_bytes = bytes;
            for (k = 0; ty->name[k] && k < DRV_LENS_NAME - 7; k++)
                s.name[k] = ty->name[k];
            s.name[k++] = ' ';
            for (n = 0; ty->vname[v - 1][n] && k < DRV_LENS_NAME - 1; n++)
                s.name[k++] = ty->vname[v - 1][n];
            if (drv_optics_lens_set(set_of(ti, v), &s))
                continue;
            ls.sets[ti] |= (u8)(1u << (v - 1));
            made++;
        }
        log_printf(made == OMK_LENS_VARIANTS ? OMK_LOG_INFO : OMK_LOG_WARN, "lens: %s: %u of %u variants at the "
                   "layer's width %u%s", ty->name, made, OMK_LENS_VARIANTS, ls.width,
                   made < OMK_LENS_VARIANTS ? " - the others' stills go without the lens" : "");
    }
}

static const char *const lc_error[] = {"ok", "not the length its head says", "not a container of format 1 with blocks "
                                       "of version 2", "its directory", "a program's place", "a job's block",
                                       "a fixup", "a section of its tables"};

/* The CRC-32 of a container with zero in its field */
static u32 cont_crc(const u8 *b, u32 n)
{
    static const u8 zero[4];
    u32 c = crc32_update(0, b, LC_H_CRC);

    c = crc32_update(c, zero, 4);
    return crc32_update(c, b + LC_H_CRC + 4, n - LC_H_CRC - 4);
}

/* The block of container k: its place in the pool, or a DSP block without the pool; cont_free - only a DSP block */
static u8 *cont_block(u32 k, u32 size)
{
    return !ls.pool ? dsp_block(size) : size == ls.size[k] ? ls.pool_base + ls.at[k] : 0;
}

static void cont_free(u8 *b)
{
    if (!ls.pool)
        mem_free(b);
}

/* Container of kind k: read into the arena and checked (its head, CRC, directory, programs), its geometry against the
 * cells' container (c0, 0 for the cells' own). Its block - 0 none; *g for the driver */
static u8 *load_cont(u32 k, const lc_info *c0, drv_lens_prog *g)
{
    char path[OMK_PATH_MAX];
    u8 head[LC_DIR], *b = 0;
    void *fp;
    u32 size, n = 0, got, i;
    dsp_image im;
    const char *why = 0;
    int e;

    mem_set(g, 0, sizeof(*g));
    if (omk_path(path, "DSP", prog_file[k]) || !(fp = drv_fopen(path, "r"))) {
        log_printf(OMK_LOG_INFO, "lens: no %s on the card", prog_file[k]);
        return 0;
    }
    /* the head first: the size it says, then one block of that size for the whole file */
    while (n < LC_DIR && (got = drv_fread(head + n, 1, LC_DIR - n, fp)) != 0)
        n += got;
    size = n == LC_DIR ? lc_rd32(head + LC_H_SIZE) : 0;
    if (n < LC_DIR || lc_rd32(head) != LC_MAGIC)
        why = "not a container of the lens (OMKC)";
    else if (size < LC_DIR || size > LENS_CONT_MAX)
        why = "its size";
    else if (ls.pool && size != ls.size[k])
        why = "its size changed since the start";
    else if (!(b = cont_block(k, size)))
        why = "no memory";
    if (!why) {
        mem_copy(b, head, LC_DIR);
        while (n < size && (got = drv_fread(b + n, 1, size - n, fp)) != 0)
            n += got;
        if (n != size)
            why = "shorter than its head says";
        else if (cont_crc(b, size) != lc_rd32(b + LC_H_CRC))
            why = "CRC";
    }
    drv_fclose(fp);
    if (!why && (e = lc_check(b, size, &g->info)) != LC_OK)
        why = lc_error[e];
    for (i = 0; !why && i < g->info.programs; i++) {
        const u8 *p = b + g->info.dir + LC_PROG * i;

        if (dsp_image_parse(b + lc_rd32(p), lc_rd32(p + 4), &im) || im.h.words != lc_rd32(p + 8) || im.h.const_bytes)
            why = "a program's image";
    }
    if (!why && !(g->info.flags & 1))
        why = "its programs not all checked by lint";
    else if (!why && g->info.layer_w && g->info.layer_w != ls.width)
        why = "built for another layer width";
    else if (!why && g->info.levels && g->info.levels != LENS_LEVELS)
        why = "built for other levels";
    else if (!why && c0 && (g->info.frame_w != c0->frame_w || g->info.frame_h != c0->frame_h ||
                            g->info.frame_pitch != c0->frame_pitch))
        why = "built for another picture than the cells' container";
    if (why) {
        log_printf(OMK_LOG_WARN, "lens: %s: %s: not used", prog_file[k], why);
        cont_free(b);
        return 0;
    }
    g->cont = (u32)(uptr)b;                 /* (the camera's addresses are 32 bits) */
    g->cont_bytes = size;
    ls.crc[k] = lc_rd32(b + LC_H_CRC);      /* the pool's reads later are checked against it */
    log_printf(OMK_LOG_INFO, "lens: %s: %u programs (%u words), %u jobs, estimate %u us, blocks up to %u bytes, tables "
               "%u vectors, picture %ux%u, layer %ux%u, work %u bytes", prog_file[k], g->info.programs, g->info.words,
               g->info.jobs, g->info.est_us, g->info.par_max, g->info.tables_vectors, g->info.frame_w,
               g->info.frame_h, g->info.layer_w, g->info.layer_h, g->info.work_bytes);
    return b;
}

/* Recipes a and b the same: their sections and the static sections' data */
static int recipe_same(const u8 *a, const lc_info *ia, const u8 *b, const lc_info *ib)
{
    u32 i, n;
    const u8 *sa, *sb;

    if (ia->n_tables != ib->n_tables || ia->tables_vectors != ib->tables_vectors)
        return 0;
    for (i = 0; i < ia->n_tables; i++) {
        sa = a + ia->tables + LC_TAB * i;
        sb = b + ib->tables + LC_TAB * i;
        for (n = 0; n < 8; n++)
            if (sa[n] != sb[n])
                return 0;
        if (sa[0] == LC_TAB_STATIC)
            for (n = 0; n < LC_VEC * lc_rd16(sa + 4); n++)
                if (a[lc_rd32(sa + 8) + n] != b[lc_rd32(sb + 8) + n])
                    return 0;
    }
    return 1;
}

/* A section of recipe a overlapping one of recipe b: 1 */
static int recipe_overlap(const u8 *a, const lc_info *ia, const u8 *b, const lc_info *ib)
{
    u32 i, j, fa, na, fb, nb;

    for (i = 0; i < ia->n_tables; i++) {
        fa = lc_rd16(a + ia->tables + LC_TAB * i + 2);
        na = lc_rd16(a + ia->tables + LC_TAB * i + 4);
        for (j = 0; j < ib->n_tables; j++) {
            fb = lc_rd16(b + ib->tables + LC_TAB * j + 2);
            nb = lc_rd16(b + ib->tables + LC_TAB * j + 4);
            if (fa < fb + nb && fb < fa + na)
                return 1;
        }
    }
    return 0;
}

/* The containers: read and checked, their recipes made once each (a recipe the same as an earlier group's is not made
 * again; one overlapping another is refused), the blocks the worker writes. 0 - given to the driver */
static int load_conts(u32 off, drv_lens_progs *p)
{
    u8 *cb[DRV_LENS_PROGS];
    u32 k, i, rec_need = 0, par = 0;
    drv_lens_prog *g;

    for (k = 0; k < DRV_LENS_PROGS; k++) {
        g = &p->g[k];
        cb[k] = off >> k & 1 ? 0 : load_cont(k, k == DRV_LENS_CELLS || !cb[DRV_LENS_CELLS] ? 0 :
                                             &p->g[DRV_LENS_CELLS].info, g);
        if (!cb[k])
            continue;
        g->recipe = g->info.n_tables != 0;
        for (i = 0; i < k && g->recipe; i++) {
            const drv_lens_prog *h = &p->g[i];

            if (!cb[i] || !h->recipe)
                continue;
            if (recipe_same(cb[k], &g->info, cb[i], &h->info)) {
                g->recipe = 0;              /* the same tables as h's: made once, its preset words are h's */
                g->preset_at = h->preset_at;
            } else if (recipe_overlap(cb[k], &g->info, cb[i], &h->info)) {
                log_printf(OMK_LOG_WARN, "lens: %s: its tables overlap those of %s: not used", prog_file[k],
                           prog_file[i]);
                cont_free(cb[k]);
                cb[k] = 0;
                mem_set(g, 0, sizeof(*g));
                break;
            }
        }
        if (!cb[k])
            continue;
        ls.progs |= 1u << k;
        if (g->recipe) {
            g->preset_at = p->presets;
            p->presets += g->info.presets;
        }
        if (g->info.tables_vectors > p->tables_vectors)
            p->tables_vectors = g->info.tables_vectors;
        if (g->info.par_max > par)
            par = g->info.par_max;
        if (g->info.rec_need > rec_need)
            rec_need = g->info.rec_need;
    }
    give_sets(rec_need);
    if (!par)
        return 0;
    p->par = (u32)(uptr)dsp_block(par);
    p->par_bytes = par;
    p->tables = p->tables_vectors ? (u32)(uptr)dsp_block(LC_VEC * p->tables_vectors) : 0;
    p->preset = p->presets ? (u32)(uptr)dsp_block(4 * p->presets) : 0;
    if (!p->par || (p->tables_vectors && !p->tables) || (p->presets && !p->preset)) {
        log_printf(OMK_LOG_WARN, "lens: no memory for the jobs' blocks (%u bytes) and tables (%u vectors)", par,
                   p->tables_vectors);
        return -1;
    }
    return 0;
}

/* The containers left out by a debug build's keys (bit k: kind k) */
static u32 lens_off(void)
{
#ifdef OMK_DEBUG
    return (cfg_bool("optics", "lens_kernel", 1) ? 0 : 1u << DRV_LENS_KERNEL) |
           (cfg_bool("optics", "lens_grain", 1) ? 0 : 1u << DRV_LENS_GRAIN);
#else
    return 0;
#endif
}

/* The optics setup, before the layer's buffer is made (optics.c): the bytes the lens's containers on the card take in
 * the optics pool, each at a 64-byte place (their heads read alone; lens_setup checks them whole); 0 - no lens can be
 * made ([optics] lens off, no table, no container of the cells or of the layer): the buffer as without the lens */
u32 lens_pool_bytes(void)
{
    char path[OMK_PATH_MAX];
    u8 head[LC_DIR];
    void *fp;
    u32 k, n, got, size, sum = 0, ti, off = lens_off(), tables = 0;

    if (!cfg_bool("optics", "lens", 1))
        return 0;
    for (ti = 0; ti < TYPES && !tables; ti++)
        if (!omk_path(path, LENS_DIR, types[ti].file) && (fp = drv_fopen(path, "r")) != 0) {
            drv_fclose(fp);
            tables = 1;
        }
    for (k = 0; tables && k < DRV_LENS_PROGS; k++) {
        ls.at[k] = ls.size[k] = 0;
        if (off >> k & 1 || omk_path(path, "DSP", prog_file[k]) || !(fp = drv_fopen(path, "r")))
            continue;
        for (n = 0; n < LC_DIR && (got = drv_fread(head + n, 1, LC_DIR - n, fp)) != 0; n += got)
            ;
        drv_fclose(fp);
        size = n == LC_DIR && lc_rd32(head) == LC_MAGIC ? lc_rd32(head + LC_H_SIZE) : 0;
        if (size < LC_DIR || size > LENS_CONT_MAX)
            continue;                       /* not counted: lens_setup says why */
        ls.at[k] = sum;
        ls.size[k] = size;
        sum += (size + 63) & ~63u;
    }
    ls.pool_need = tables && ls.size[DRV_LENS_CELLS] && ls.size[DRV_LENS_LAYER] ? sum : 0;
    return ls.pool_need;
}

/* lens_setup: the pool for the containers - given up by the layer (no job yet: free at once) */
static void pool_open(void)
{
    u32 bytes, was;
    u8 *a;

    if (!ls.pool_need || !(a = drv_optics_pool(&bytes)))
        return;                             /* no pool: the containers as DSP blocks */
    if (bytes < ls.pool_need || drv_optics_pool_release(1, &was) != DRV_POOL_FREE) {
        log_printf(OMK_LOG_WARN, "lens: the optics pool (%u bytes) not taken for the containers (%u bytes)", bytes,
                   ls.pool_need);
        return;
    }
    ls.pool = 1;
    ls.pool_base = a;
    ls.out = 1;
    ls.holds = DRV_POOL_NONE;
}

/* The pool given to what (DRV_POOL_LAYER, _LENS): what is whole in it from now on */
static void pool_give(u32 what)
{
    drv_optics_pool_give(what);
    ls.holds = what;
    ls.out = 0;
    ls.rel_ms = 0;
    ls.waited = 0;
}

void lens_setup(void)
{
    static drv_lens_progs pg;               /* copied by the driver: static only to keep it off the stack */
    lens_table *t;
    u8 *buf;
    u32 ti, off = lens_off(), stop = 0, y_flat = 0;

    if (!cfg_bool("optics", "lens", 1)) {
        log_printf(OMK_LOG_INFO, "lens: off ([optics] lens)");
        return;
    }
    if (!optics_layer_width()) {
        log_printf(OMK_LOG_INFO, "lens: no optics layer ([optics] layer): no lenses");
        return;
    }
    ls.width = LENS_WIDTH;
#ifdef OMK_DEBUG
    ls.width = (u32)cfg_int("optics", "lens_layer", LENS_WIDTH) == 648 ? 648 : LENS_WIDTH;
    {
        int n = cfg_int("optics", "lens_jobs", 0);  /* the steps of a session on the camera: N jobs, then the layer out */

        stop = n > 0 ? (u32)n : 0;
        if (stop)
            log_printf(OMK_LOG_WARN, "lens: [optics] lens_jobs = %u: a still's lens stops after its first %u jobs of the "
                       "engine, the layer left out (a test)", stop, stop);
    }
    y_flat = !cfg_bool("optics", "lens_y_signed", 1);
    if (y_flat)
        log_printf(OMK_LOG_WARN, "lens: [optics] lens_y_signed = off: the lens's layer Y is blended without its offset "
                   "-128 (for a layer program that writes Y without it)");
#endif
    buf = mem_alloc(LENS_FILE_MAX + 1);
    t = mem_alloc(sizeof(*t));
    if (!buf || !t) {
        mem_free(buf);
        mem_free(t);
        log_printf(OMK_LOG_WARN, "lens: no memory to read the tables: no lenses");
        return;
    }
    for (ti = 0; ti < TYPES; ti++)
        if (load_type(ti, buf, t))
            ls.type[ls.n++] = (u8)ti;
    mem_free(buf);
    mem_free(t);
    if (!ls.n) {
        log_printf(OMK_LOG_INFO, "lens: no lens tables in OMKIT\\%s: no lenses", LENS_DIR);
        return;
    }
    if (!dsp_ready())
        dsp_start();                        /* a release build: the service starts with the lens, when there are tables */
    if (!dsp_ready()) {
        log_printf(OMK_LOG_WARN, "lens: the DSP service is not running: no lenses");
        ls.n = 0;
        return;
    }
    mem_set(&pg, 0, sizeof(pg));
    pg.width = ls.width;
    pg.stop = stop;
    pg.y_flat = y_flat;
    pool_open();
    if (load_conts(off, &pg) || drv_optics_lens_progs(&pg)) {
        log_printf(OMK_LOG_WARN, "lens: the programs not taken by the driver: no lenses");
        ls.n = 0;
        if (ls.pool)
            pool_give(DRV_POOL_LAYER);      /* Bloom and Halation keep the whole pool */
        ls.pool = 0;
        return;
    }
    ls.on = 1;
    if (ls.pool) {
        pool_give(DRV_POOL_LENS);
        ls.goal = DRV_POOL_LENS;
        ls.goal_ms = omk_ms();
        log_printf(OMK_LOG_INFO, "lens: the containers (%u bytes) in the optics pool; it goes to Bloom and Halation "
                   "while the look's entry has no lens", ls.pool_need);
    }
    if (!lens_progs_ok())
        log_printf(OMK_LOG_WARN, "lens: %u types; no %s on the card: the stills go without the lens", ls.n,
                   ls.progs >> DRV_LENS_CELLS & 1 ? prog_file[DRV_LENS_LAYER] : prog_file[DRV_LENS_CELLS]);
    else
        log_printf(OMK_LOG_INFO, "lens: %u types, layer %u wide; the kernel %s, the grain %s", ls.n, ls.width,
                   ls.progs >> DRV_LENS_KERNEL & 1 ? "on" : "off (no program: the layer alone)",
                   ls.progs >> DRV_LENS_GRAIN & 1 ? "by the engine after the kernel" : "the stock one (under the kernel)");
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

/* The set of the owner's choice, 0 none (no variant, or no record of it at the layer's width) */
static u32 lens_set_chosen(void)
{
    if (!ls.on || !lens_progs_ok() || !ls.known || !ls.variant || ls.ltype >= ls.n)
        return 0;
    return ls.sets[ls.type[ls.ltype]] >> (ls.variant - 1) & 1 ? set_of(ls.type[ls.ltype], ls.variant) : 0;
}

/* The set the look's stills get now: the owner's choice while the look is active, the layer's program is there and the
 * pool holds the containers (not given up), 0 none (the stills are listed as without a lens: nothing of the lens's
 * path runs) */
static u32 lens_set_now(void)
{
    if (!drv_look_active() || (ls.pool && (ls.holds != DRV_POOL_LENS || ls.out)))
        return 0;
    return lens_set_chosen();
}

void lens_now(void)
{
    u32 k = lens_set_now();

    if (k != ls.pushed) {
        ls.pushed = k;
        drv_optics_lens(k);
        grain_lens_changed();               /* the look's grain: the engine's or the stock one, with the lens */
    }
}

int lens_grain(void)
{
    return ls.pushed && ls.pushed != ~0u && (ls.progs >> DRV_LENS_GRAIN & 1);
}

int lens_look(u32 entry, u32 type, u32 variant)
{
    if (!ls.on)
        return -2;
    if (type >= ls.n || variant > OMK_LENS_VARIANTS)
        return -1;
    ls.entry = entry;
    ls.ltype = type;
    ls.variant = variant;
    ls.known = 1;
    lens_now();                             /* the next still takes it, not only after core's next pass */
    return 0;
}

int lens_active(void)
{
    return lens_set_now() != 0;
}

/* The lens's tone (isp.c took it from the colour tables in force at their change, drv_optics_lens_tone): its line when
 * what it took changed - the kind, the white or the black by a code */
static void lens_tone_line(void)
{
    u32 w, b, d, key;
    int e = isp_lens_tone(&w, &b, &d);

    key = (u32)e | ((w + 8) >> 4) << 8 | ((b + 8) >> 4) << 16;
    if (key == ls.tone_told)
        return;
    ls.tone_told = key;
    if (e == DRV_LENS_TONE_LOOK && d > 16)  /* a fall of more than a code: taken flat (lenstab.h's hull) */
        log_printf(OMK_LOG_INFO, "lens: the look's tone for its tables: white %u, black %u, a fall of %u/16 of a code taken "
                   "flat", (w + 8) >> 4, (b + 8) >> 4, d);
    else if (e == DRV_LENS_TONE_LOOK)
        log_printf(OMK_LOG_INFO, "lens: the look's tone for its tables: white %u, black %u", (w + 8) >> 4, (b + 8) >> 4);
    else if (e == DRV_LENS_TONE_NONE)
        log_printf(OMK_LOG_INFO, "lens: the tables in force set no gamma and tone: the lens's tables take the sRGB tone");
    else if (e == DRV_LENS_TONE_DIP)
        log_printf(OMK_LOG_WARN, "lens: the look's curve falls by %u/16 of a code below what it reached, not a tone: the "
                   "lens's tables take the sRGB tone", d);
    else
        log_printf(OMK_LOG_WARN, "lens: the look's curve ends at white %u with black %u, not a tone: the lens's tables take "
                   "the sRGB tone", (w + 8) >> 4, (b + 8) >> 4);
}

/* The switch to the lens: the containers read again into their places of the pool, each checked against its CRC of the
 * start. 0; 1 - a power-off or a sleep began (read again later); -1 - not as at the start (logged) */
static int pool_reload(u32 *bytes)
{
    char path[OMK_PATH_MAX];
    void *fp;
    u32 k, n, got, i;
    u8 *b;
    const char *why;

    *bytes = 0;
    for (k = 0; k < DRV_LENS_PROGS; k++) {
        if (!(ls.progs >> k & 1))
            continue;
        b = ls.pool_base + ls.at[k];
        why = 0;
        if (omk_path(path, "DSP", prog_file[k]) || !(fp = drv_fopen(path, "r"))) {
            why = "not on the card";
        } else {
            for (n = 0; n < ls.size[k]; n += got) {
                if (!power_running()) {
                    drv_fclose(fp);
                    return 1;
                }
                i = ls.size[k] - n < POOL_CHUNK ? ls.size[k] - n : POOL_CHUNK;
                got = drv_fread(b + n, 1, i, fp);
                if (!got)
                    break;
            }
            drv_fclose(fp);
            if (n != ls.size[k])
                why = "shorter than at the start";
            else if (lc_rd32(b + LC_H_SIZE) != n || lc_rd32(b + LC_H_CRC) != ls.crc[k] || cont_crc(b, n) != ls.crc[k])
                why = "changed since the start";
        }
        if (why) {
            log_printf(OMK_LOG_WARN, "lens: %s: %s: no lens until a restart (the optics pool stays Bloom and "
                       "Halation's)", prog_file[k], why);
            return -1;
        }
        *bytes += n;
    }
    return 0;
}

/* What the pool should hold: the containers for the owner's choice of a lens with its set, else the layer's buffer;
 * while the look is not active - what it holds (nothing to switch for) */
static u32 pool_want(void)
{
    if (!drv_look_active())
        return ls.holds != DRV_POOL_NONE ? ls.holds : ls.goal;
    return !ls.dead && lens_set_chosen() ? DRV_POOL_LENS : DRV_POOL_LAYER;
}

/* The core loop: the pool to what the owner's choice needs. Away from the lens: the lens off for the stills listed from
 * now on (and the look's grain back to the route), the pool given up, then given to the layer as soon as no job with
 * the lens is under way and no request of the engine is pending. To the lens: given up by the layer (no job with Bloom
 * and Halation under way), the containers read again, then given to the lens. Back to what it held before anything was
 * written: given at once */
static void pool_service(void)
{
    u32 now = omk_ms(), want = pool_want(), rc, was, bytes, t0;
    int e;

    if (!ls.pool)
        return;
    if (want != ls.goal) {
        ls.goal = want;
        ls.goal_ms = now;
    }
    if (ls.holds == ls.goal) {
        if (ls.out) {
            pool_give(ls.holds);            /* back before anything was written: as it was */
            log_printf(OMK_LOG_DEBUG, "lens: the optics pool back to %s", ls.holds == DRV_POOL_LENS ? "the lens" :
                       "Bloom and Halation");
        }
        return;
    }
    if (now - ls.goal_ms < POOL_DELAY_MS)
        return;
    if (!ls.out) {
        ls.out = 1;                         /* lens_set_now gives 0 from now on */
        ls.rel_ms = now;
        lens_now();
        log_printf(OMK_LOG_DEBUG, "lens: the optics pool goes to %s", ls.goal == DRV_POOL_LENS ? "the lens (its "
                   "containers read again)" : "Bloom and Halation");
    }
    rc = drv_optics_pool_release(now - ls.rel_ms < POOL_ROWS_MS, &was);
    if (rc == DRV_POOL_BUSY) {
        if (now - ls.rel_ms >= POOL_ROWS_MS && !(ls.waited & 1)) {
            ls.waited |= 1;
            log_printf(OMK_LOG_INFO, "lens: the optics pool: jobs listed with %s not ended after %u s; waited for the "
                       "worker alone now", ls.holds == DRV_POOL_LENS ? "the lens" : "Bloom and Halation",
                       POOL_ROWS_MS / 1000);
        }
        return;
    }
    if (rc == DRV_POOL_ENGINE) {
        if (!(ls.waited & 2)) {
            ls.waited |= 2;
            log_printf(OMK_LOG_WARN, "lens: a request of the image engine pending: the optics pool keeps the lens's "
                       "programs, no Bloom and Halation until it is answered");
        }
        return;
    }
    if (ls.goal == DRV_POOL_LAYER) {
        pool_give(DRV_POOL_LAYER);
        log_printf(OMK_LOG_INFO, "lens: the optics pool now Bloom and Halation's (the look's entry has no lens)");
        return;
    }
    ls.holds = DRV_POOL_NONE;               /* written over from here on */
    t0 = omk_ms();
    e = pool_reload(&bytes);
    if (e) {
        if (e < 0)
            ls.dead = 1;
        else
            log_printf(OMK_LOG_DEBUG, "lens: a power-off or a sleep began while the containers were read: read again "
                       "later");
        ls.goal = DRV_POOL_LAYER;           /* (a power-off: the owner's choice asks for the lens again after the delay) */
        ls.goal_ms = omk_ms();
        pool_give(DRV_POOL_LAYER);
        return;
    }
    pool_give(DRV_POOL_LENS);
    lens_now();
    log_printf(OMK_LOG_INFO, "lens: the optics pool now the lens's: its containers read again (%u bytes, %u ms)", bytes,
               omk_ms() - t0);
}

/* The core loop: the pool to what the choice needs, the choice to the driver (the look may have been left or chosen
 * again without the owner's call), and its line when it changed; the lens's tone's line */
void lens_service(void)
{
    u32 k, ti;

    if (!ls.on)
        return;
    if (lens_progs_ok())
        lens_tone_line();
    pool_service();
    lens_now();
    k = ls.pushed;
    if (!ls.known || k == ls.told)
        return;                             /* nothing chosen yet: no line */
    ls.told = k;
    if (k) {
        ti = (k - 1) / OMK_LENS_VARIANTS;
        log_printf(OMK_LOG_INFO, "lens: %s %s on the look's stills (entry %u)", types[ti].name,
                   types[ti].vname[(k - 1) % OMK_LENS_VARIANTS], ls.entry + 1);
    } else if (ls.variant && ls.ltype < ls.n && drv_look_active()) {
        ti = ls.type[ls.ltype];
        log_printf(OMK_LOG_WARN, "lens: %s %s chosen, the stills go without it: %s", types[ti].name,
                   types[ti].vname[ls.variant - 1], !lens_progs_ok() ? "no program of L1 or L2 on the card" :
                   ls.dead ? "its containers changed on the card" : "no record of it at the layer's width");
    } else {
        log_printf(OMK_LOG_INFO, "lens: none on the look's stills");
    }
}
