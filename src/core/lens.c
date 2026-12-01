/* The lens of the look's stills: a lens type (monocle, kolosov; later soft focus, pinhole) and one of its variants, made
 * by the image engine in the optics layer's worker (opticsdrv.c, lensjob.h) through the DSP service (dsp.c).
 *
 *   [optics]
 *   lens = on                 ; the lens types for the look's owner (API 21), with the optics layer (layer = on)
 *   ; a debug build's: lens_layer (the lens's layer width, 1296 or 648), lens_band (rows of a kernel's band, 389),
 *   ; lens_kernel, lens_grain (on: their programs used when on the card)
 *
 * What is on the card (core reads it once, at start):
 *   OMKIT\LENS\<TYPE>.LNS     a type's table (OLNS, omk_lens.h): its variants' records, one f-number at one layer width
 *                             each; a type is listed when its table is there and passes the checks
 *   OMKIT\DSP\LENSC.DSP       L1, the picture's cells into the layer (F_l)      } both needed: without either no still
 *   OMKIT\DSP\LENSL.DSP       L2, the layer's words over F_l                    } gets the lens (said once at start)
 *   OMKIT\DSP\LENSK.DSP       the kernel, band by band over the picture in place: without it the layer alone
 *   OMKIT\DSP\LENSG.DSP       the look's grain after the kernel: with it the look's stills with a lens take the route
 *                             without the stock grain (the kernel would soften it) and get the grain from here;
 *                             without it the stock grain stays (under the kernel)
 * The lens's layer is LENS_WIDTH wide (the height by the picture's aspect); a variant is the record of its f-number at
 * that width; a variant without one is listed but its stills go without the lens (said at start). The edge strength of a
 * variant (+1 .. +2) is in its record: the tables are fitted with it.
 *
 * Memory: the variants' records and the programs' blocks are the DSP service's blocks of the arena (uncached), given to
 * the driver once and never freed or changed - a request of the engine given up may still read them. The choice is a set
 * number (type x variant), which the jobs take when they are listed. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_dsp.h"
#include "omk_lens.h"
#include "omk_look.h"
#include "omk_mod.h"

#define LENS_DIR "LENS"
#define LENS_WIDTH 1296                     /* the lens's layer (R21): 1296 x 972, a cell of 4 pixels; 648 the spare */
#define LENS_WAIT_MS 1000                   /* a request without the image's estimate: job 13's 100 ms and the slot's queue */
#define LENS_WAIT_MORE 100                  /* our wait past the image's estimate: the engine's 100 ms (the queue before the
                                               start counted in it: K4b's posts waited up to 35 ms) */
#define LENS_BAND 389                       /* rows of a kernel's band: 10 requests over 3888 rows for the kernel RGB with the
                                               lateral colour (R23: 0.29..0.44 s, each <= 45 ms) */
#define LENS_BORDER 0x1a000u                /* the kernel's border area: 8 rows of 10368 bytes (83 KB) and 8 columns of a band
                                               (<= 21 KB), the arena's */
#define LENS_PAR_HEAD 128                   /* lensjob.h's LJ_HEAD: what a block needs besides the record */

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
    u32 progs;                              /* bit k: the program of kind k (DRV_LENS_*) */
    omk_mod *owner;
    int known;                              /* the owner gave a choice */
    u32 entry, ltype, variant;              /* ... its entry, the listed type, the variant 0..4 */
    u32 pushed;                             /* the set given to the driver: 0 none, ~0 not yet */
    u32 told;                               /* the set logged, ~0 not yet */
} ls = {.pushed = ~0u, .told = ~0u};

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

/* Type ti's table: the variants' records at the layer's width into the arena, their sets to the driver. 1 - listed */
static int load_type(u32 ti, u8 *buf, lens_table *t, u32 *rec_max)
{
    const lens_type *ty = &types[ti];
    drv_lens_set s;
    u32 n, v, k;
    int e, i, made = 0;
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
        rec = dsp_block(t->rec[i].bytes);
        if (!rec) {
            log_printf(OMK_LOG_WARN, "lens: %s %s: no memory for its record", ty->name, ty->vname[v - 1]);
            continue;
        }
        mem_copy(rec, buf + t->rec[i].off, t->rec[i].bytes);
        mem_set(&s, 0, sizeof(s));
        s.rec = (u32)(uptr)rec;
        s.rec_bytes = t->rec[i].bytes;
        for (k = 0; ty->name[k] && k < DRV_LENS_NAME - 7; k++)
            s.name[k] = ty->name[k];
        s.name[k++] = ' ';
        for (n = 0; ty->vname[v - 1][n] && k < DRV_LENS_NAME - 1; n++)
            s.name[k++] = ty->vname[v - 1][n];
        if (drv_optics_lens_set(set_of(ti, v), &s)) {
            mem_free(rec);
            continue;
        }
        ls.sets[ti] |= (u8)(1u << (v - 1));
        if (t->rec[i].bytes > *rec_max)
            *rec_max = t->rec[i].bytes;
        made++;
    }
    log_printf(made == OMK_LENS_VARIANTS ? OMK_LOG_INFO : OMK_LOG_WARN, "lens: %s (%s, '%s', %u records): %u of %u variants "
               "at the layer's width %u%s", ty->name, ty->file, t->name, t->n, made, OMK_LENS_VARIANTS, ls.width,
               made < OMK_LENS_VARIANTS ? " - the others' stills go without the lens" : "");
    return 1;
}

/* Program kind k: its image read and kept, its parameters' block (and the kernel's border area). 1 - given in *g */
static int load_prog(u32 k, u32 rec_max, drv_lens_prog *g)
{
    char path[OMK_PATH_MAX];
    dsp_image im;
    void *img, *par, *work = 0;
    void *fp;
    u32 need = LENS_PAR_HEAD + (k == DRV_LENS_GRAIN ? 0 : rec_max);

    mem_set(g, 0, sizeof(*g));
    if (omk_path(path, "DSP", prog_file[k]))
        return 0;
    fp = drv_fopen(path, "r");              /* not there: said once, not as the image's error */
    if (!fp) {
        log_printf(OMK_LOG_INFO, "lens: no %s on the card", prog_file[k]);
        return 0;
    }
    drv_fclose(fp);
    if (dsp_image_load(path, &im, &img))
        return 0;
    if (im.h.param_bytes < need) {
        log_printf(OMK_LOG_WARN, "lens: %s takes %u bytes of parameters, the lens needs %u: not used", prog_file[k],
                   im.h.param_bytes, need);
        mem_free(img);
        return 0;
    }
    par = dsp_block(im.h.param_bytes);
    if (k == DRV_LENS_KERNEL)
        work = dsp_block(LENS_BORDER);
    if (!par || (k == DRV_LENS_KERNEL && !work)) {
        log_printf(OMK_LOG_WARN, "lens: %s: no memory for its blocks: not used", prog_file[k]);
        mem_free(img);
        mem_free(par);
        mem_free(work);
        return 0;
    }
    g->prog = (u32)(uptr)im.rows;
    g->cst = (u32)(uptr)im.consts;
    g->cst_bytes = im.h.const_bytes;
    g->cst_local = im.h.const_local;
    g->par = (u32)(uptr)par;
    g->par_bytes = im.h.param_bytes;
    g->par_local = im.h.param_local;
    g->work = (u32)(uptr)work;
    g->work_bytes = work ? LENS_BORDER : 0;
    /* the image's estimate (the tools' upper bound) and the engine's 100 ms: the wait of one request */
    g->wait_ms = im.h.est_us == 0xffffffffu || !im.h.est_us ? LENS_WAIT_MS : im.h.est_us / 1000 + LENS_WAIT_MORE;
    g->band = LENS_BAND;
#ifdef OMK_DEBUG
    g->band = (u32)cfg_int("optics", "lens_band", LENS_BAND);
    if (g->band < 16 || g->band > 3888)
        g->band = LENS_BAND;
#endif
    return 1;
}

void lens_setup(void)
{
    static drv_lens_prog pg[DRV_LENS_PROGS];   /* copied by the driver: static only to keep them off the stack */
    lens_table *t;
    u8 *buf;
    u32 ti, k, rec_max = 0, off = 0;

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
    off = (cfg_bool("optics", "lens_kernel", 1) ? 0 : 1u << DRV_LENS_KERNEL) |
          (cfg_bool("optics", "lens_grain", 1) ? 0 : 1u << DRV_LENS_GRAIN);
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
        if (load_type(ti, buf, t, &rec_max))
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
    for (k = 0; k < DRV_LENS_PROGS; k++)
        if (!(off >> k & 1) && load_prog(k, rec_max, &pg[k]))
            ls.progs |= 1u << k;
    if (drv_optics_lens_progs(pg, ls.width)) {
        log_printf(OMK_LOG_WARN, "lens: the programs not taken by the driver: no lenses");
        ls.n = 0;
        return;
    }
    ls.on = 1;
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

/* The set the look's stills get now: the owner's choice while the look is active and the layer's program is there, 0 none
 * (without the program the stills are listed as without a lens: nothing of the lens's path runs) */
static u32 lens_set_now(void)
{
    if (!ls.on || !lens_progs_ok() || !ls.known || !ls.variant || ls.ltype >= ls.n || !drv_look_active())
        return 0;
    return ls.sets[ls.type[ls.ltype]] >> (ls.variant - 1) & 1 ? set_of(ls.type[ls.ltype], ls.variant) : 0;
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

/* The core loop: the choice to the driver (the look may have been left or chosen again without the owner's call), and
 * its line when it changed */
void lens_service(void)
{
    u32 k, ti;

    if (!ls.on)
        return;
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
                   "no record of it at the layer's width");
    } else {
        log_printf(OMK_LOG_INFO, "lens: none on the look's stills");
    }
}
