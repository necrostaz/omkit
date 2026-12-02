/* The lens's image container (OMKC, docs/formats/dsp.md): the image engine's programs of one group of the lens (the
 * cells L1, the kernel, the grain, the layer L2) and its jobs in their order, each a program and its parameter block's
 * template with the fixups core applies (buffer addresses, fields of the variant's record, the tone, the preset's
 * words). Plain C, little-endian whatever the CPU: core checks a container once at start (lc_check; the CRC and the
 * programs' format 1 heads are the caller's), the optics worker reads its jobs (lc_job_at; lensjob.h fills the blocks,
 * lenstab.h the tables). The includer defines u8, u16, u32, s32.
 *
 * The file: a head of 64 bytes, the geometry (64 bytes at 0x40), the directory at 0x80 (the programs, 16 bytes each,
 * then the jobs, 48 each), the fixups (4 bytes each), the templates, the tables' recipe (12 bytes a section, at a 64-byte
 * boundary), the static sections' data (64), the programs (each a whole .DSP image of format 1 at a 64-byte boundary). */
#ifndef OMK_LENSC_H
#define OMK_LENSC_H

#define LC_MAGIC 0x434b4d4fu                /* "OMKC" */
#define LC_FORMAT 1
#define LC_HEAD 64
#define LC_DIR 128                          /* the directory's place: after the head and the geometry */
#define LC_PROG 16
#define LC_JOB 48
#define LC_FIX 4
#define LC_TAB 12
#define LC_VEC 64                           /* a vector of the tables' block: 32 values of 16 bits */
#define LC_PARAM_VERSION 2
#define LC_PAR_HEAD 128                     /* a block's head: words 0..31, core's (the programs do not read them) */
#define LC_PAR_LOCAL 0x0800u                /* the block's place in the engine's local memory */
#define LC_PAR_END 0x1700u                  /* the end of what the service's setter writes (DSP_IMG_WIN_WRITE) */
#define LC_EST_NONE 0xffffffffu

/* The head's fields (byte offsets) */
#define LC_H_PROGRAMS 0x08
#define LC_H_JOBS 0x0a
#define LC_H_DIR 0x0c
#define LC_H_FIXUPS 0x10
#define LC_H_TEMPLATES 0x14
#define LC_H_TABLES 0x18
#define LC_H_SIZE 0x1c
#define LC_H_FLAGS 0x20
#define LC_H_CRC 0x24
#define LC_H_NAME 0x28
#define LC_H_PARAM_VERSION 0x3a
#define LC_H_NTABLES 0x3c
#define LC_H_TVECTORS 0x3e

/* A fixup: u16 the block's word, u8 its kind, u8 an argument. The template's word is the offset or the index */
enum {
    LC_FIX_FRAME = 1,                       /* + the picture's bus address (row 0) */
    LC_FIX_LAYER,                           /* + the layer's (0x1060) */
    LC_FIX_WORK,                            /* + the work area's (the job's buffer 0x10A0) */
    LC_FIX_TABLES,                          /* + the tables' block's */
    LC_FIX_REC16,                           /* = the u16 of the variant's record at the template's byte */
    LC_FIX_TONE,                            /* = the tone's value: argument 0 - the inverse table's slope shift */
    LC_FIX_PRESET,                          /* = the preset's word number (the template's), made with the tables */
    LC_FIX_GRAIN,                           /* the look's grain (the grain's group): argument 0 - + the bus address of the
                                               texture's row that falls on the picture's row 0; 1 = the tile's gain; 2 = 4
                                               x the tile's mean */
    LC_FIX_END
};

/* A section of the tables' recipe: u8 kind, u8 argument (the channel), u16 first vector, u16 vectors, u16 extra (a
 * band's first row), u32 the data's offset (LC_TAB_STATIC) */
enum {
    LC_TAB_STATIC = 1,                      /* the container's data, copied */
    LC_TAB_LIN,                             /* 4: the tone's code -> linear light, nodes and differences */
    LC_TAB_LOSS,                            /* 2: the record's loss[17] */
    LC_TAB_INV,                             /* 11: the tone's inverse, by a binary search */
    LC_TAB_HCA,                             /* 12 a ribbon: the lateral colour along the rows of a channel; a preset word a
                                               ribbon (its window's start) */
    LC_TAB_PWL,                             /* 6: the kernel's blurred share and what is kept of the picture, by h^2 */
    LC_TAB_VW,                              /* the lateral colour along the columns of a band (16 rows a vector); preset
                                               words: the first row's source, then the rows' steps, a byte each */
    LC_TAB_GMASK,                           /* 4: the grain's weight by the picture's Y (core's mask curve), its nodes every
                                               8 codes and their differences */
    LC_TAB_END
};

enum { LC_OK = 0, LC_E_SHORT, LC_E_MAGIC, LC_E_DIR, LC_E_PROG, LC_E_JOB, LC_E_FIX, LC_E_TAB };

typedef struct {
    u32 programs, jobs, n_tables, tables_vectors, flags;
    u32 dir, fixups, templates, tables;     /* offsets */
    u32 frame_w, frame_h, layer_w, layer_h, cell, levels, frame_pitch, layer_pitch, work_bytes;
    u32 presets;                            /* the preset words its recipe makes */
    u32 rec_need;                           /* bytes of a record its LC_FIX_REC16 read */
    u32 par_max;                            /* its largest block, bytes */
    u32 words;                              /* its programs' words */
    u32 est_us;                             /* its jobs' estimates summed; LC_EST_NONE - one has none */
} lc_info;

typedef struct {
    u32 program;                            /* its number in the directory */
    u32 prog;                               /* the program's .DSP image: its offset in the container */
    u32 est_us;                             /* LC_EST_NONE - none */
    u32 par_local, par_bytes;
    u32 templ;                              /* the template's offset in the container */
    u32 fix, nfix;                          /* the first fixup's offset, their count */
    u32 name;                               /* the name's offset (16 bytes, ends with the field or a zero) */
} lc_job;

static inline u32 lc_rd16(const volatile u8 *p)
{
    return p[0] | (u32)p[1] << 8;
}

static inline u32 lc_rd32(const volatile u8 *p)
{
    return lc_rd16(p) | lc_rd16(p + 2) << 16;
}

/* Job k of a checked container */
static inline void lc_job_at(const volatile u8 *b, u32 k, lc_job *j)
{
    const volatile u8 *e = b + lc_rd32(b + LC_H_DIR) + LC_PROG * lc_rd16(b + LC_H_PROGRAMS) + LC_JOB * k;

    j->program = lc_rd16(e + 16);
    j->prog = lc_rd32(b + lc_rd32(b + LC_H_DIR) + LC_PROG * j->program);
    j->est_us = lc_rd32(e + 20);
    j->par_local = lc_rd16(e + 24);
    j->par_bytes = lc_rd16(e + 26);
    j->templ = lc_rd32(b + LC_H_TEMPLATES) + lc_rd32(e + 28);
    j->fix = lc_rd32(b + LC_H_FIXUPS) + LC_FIX * lc_rd16(e + 32);
    j->nfix = lc_rd16(e + 34);
    j->name = (u32)(e - b);
}

/* The preset words of a recipe's section (LC_TAB_HCA: a ribbon of 12 vectors each; LC_TAB_VW: 1 + 4 a vector) */
static inline u32 lc_tab_presets(u32 kind, u32 vectors)
{
    return kind == LC_TAB_HCA ? vectors / 12 : kind == LC_TAB_VW ? 1 + 4 * vectors : 0;
}

/* Vectors a computed section has (0 - any: LC_TAB_STATIC, LC_TAB_HCA by 12, LC_TAB_VW) */
static inline u32 lc_tab_vectors(u32 kind)
{
    static const u8 n[LC_TAB_END] = {0, 0, 4, 2, 11, 0, 6, 0, 4};

    return n[kind];
}

/* The bytes of the buffer a fixup of kind adds the address of (LC_FIX_FRAME..LC_FIX_TABLES), as the container's geometry
 * gives it; lj_fits holds the planes and the work area to that geometry. 0 - the container does not say (no layer, no
 * work area): such a fixup has nothing to point into. An offset past it would make the engine address memory outside the
 * buffer: the arena or the firmware's own */
static inline u32 lc_fix_span(const lc_info *c, u32 kind)
{
    if (kind == LC_FIX_FRAME)
        return c->frame_pitch * c->frame_h;
    if (kind == LC_FIX_LAYER)
        return c->layer_w ? (c->layer_pitch ? c->layer_pitch : 4 * c->layer_w) * c->layer_h : 0;
    if (kind == LC_FIX_WORK)
        return c->work_bytes;
    return LC_VEC * c->tables_vectors;
}

/* Check a container of len bytes (its CRC already checked): LC_OK and *c, or LC_E_* - the directory, the programs'
 * places, every job's block (in the window, past its head), every fixup (a word of its block past the head, a kind
 * known, its template in range: a buffer's offset inside the buffer as the geometry gives it, a record's u16, a preset
 * word; a tone's or the grain's value known), the recipe (sections in the block, their sizes, the static data in the
 * file) */
static inline int lc_check(const u8 *b, u32 len, lc_info *c)
{
    u32 i, k, n, at, prog_end, t, e;

    if (len < LC_DIR || lc_rd32(b + LC_H_SIZE) != len)
        return LC_E_SHORT;
    if (lc_rd32(b) != LC_MAGIC || lc_rd16(b + 4) != LC_FORMAT || lc_rd16(b + 6) != LC_HEAD ||
        lc_rd16(b + LC_H_PARAM_VERSION) != LC_PARAM_VERSION)
        return LC_E_MAGIC;
    c->programs = lc_rd16(b + LC_H_PROGRAMS);
    c->jobs = lc_rd16(b + LC_H_JOBS);
    c->dir = lc_rd32(b + LC_H_DIR);
    c->fixups = lc_rd32(b + LC_H_FIXUPS);
    c->templates = lc_rd32(b + LC_H_TEMPLATES);
    c->tables = lc_rd32(b + LC_H_TABLES);
    c->flags = lc_rd32(b + LC_H_FLAGS);
    c->n_tables = lc_rd16(b + LC_H_NTABLES);
    c->tables_vectors = lc_rd16(b + LC_H_TVECTORS);
    c->frame_w = lc_rd16(b + 0x40);
    c->frame_h = lc_rd16(b + 0x42);
    c->layer_w = lc_rd16(b + 0x44);
    c->layer_h = lc_rd16(b + 0x46);
    c->cell = lc_rd16(b + 0x48);
    c->levels = lc_rd16(b + 0x4a);
    c->frame_pitch = lc_rd32(b + 0x4c);
    c->layer_pitch = lc_rd32(b + 0x50);
    c->work_bytes = lc_rd32(b + 0x54);
    c->presets = c->rec_need = c->par_max = c->words = 0;
    c->est_us = 0;
    if (!c->programs || !c->jobs || c->dir != LC_DIR || c->fixups != c->dir + LC_PROG * c->programs + LC_JOB * c->jobs ||
        c->templates < c->fixups || (c->templates - c->fixups) & 3 || c->tables < c->templates || (c->tables & 63) ||
        c->tables > len || c->n_tables > (len - c->tables) / LC_TAB)
        return LC_E_DIR;
    /* the programs: whole rows at 64-byte boundaries, after the recipe, inside the file */
    prog_end = c->tables + LC_TAB * c->n_tables;
    for (k = 0; k < c->programs; k++) {
        const u8 *p = b + c->dir + LC_PROG * k;

        at = lc_rd32(p);
        n = lc_rd32(p + 4);
        if ((at & 63) || at < prog_end || at > len || n > len - at || lc_rd32(p + 8) == 0 ||
            n < LC_HEAD + 64 * lc_rd32(p + 8))
            return LC_E_PROG;
        c->words += lc_rd32(p + 8);
    }
    /* the recipe first: the preset words' count bounds LC_FIX_PRESET */
    for (k = 0; k < c->n_tables; k++) {
        const u8 *s = b + c->tables + LC_TAB * k;
        u32 kind = s[0], first = lc_rd16(s + 2), nv = lc_rd16(s + 4);

        if (!kind || kind >= LC_TAB_END || !nv || first + nv > c->tables_vectors ||
            (lc_tab_vectors(kind) && nv != lc_tab_vectors(kind)) || (kind == LC_TAB_HCA && nv % 12) ||
            (kind >= LC_TAB_HCA && s[1] > 2))
            return LC_E_TAB;
        if (kind == LC_TAB_STATIC) {
            at = lc_rd32(s + 8);
            if (at < prog_end || at > len || LC_VEC * nv > len - at)
                return LC_E_TAB;
        }
        c->presets += lc_tab_presets(kind, nv);
    }
    for (k = 0; k < c->jobs; k++) {
        lc_job j;

        lc_job_at(b, k, &j);
        if (j.program >= c->programs)
            return LC_E_JOB;
        if ((j.par_local | j.par_bytes) & 3 || j.par_bytes <= LC_PAR_HEAD || j.par_local < LC_PAR_LOCAL ||
            j.par_local + j.par_bytes > LC_PAR_END || j.templ > c->tables || j.par_bytes > c->tables - j.templ ||
            j.templ < c->templates || j.fix < c->fixups || j.nfix > (c->templates - j.fix) / LC_FIX)
            return LC_E_JOB;
        if (j.par_bytes > c->par_max)
            c->par_max = j.par_bytes;
        if (c->est_us != LC_EST_NONE)
            c->est_us = j.est_us == LC_EST_NONE ? LC_EST_NONE : c->est_us + j.est_us;
        for (i = 0; i < j.nfix; i++) {
            const u8 *f = b + j.fix + LC_FIX * i;
            u32 w = lc_rd16(f), kind = f[2];

            if (w < LC_PAR_HEAD / 4 || w >= j.par_bytes / 4 || !kind || kind >= LC_FIX_END)
                return LC_E_FIX;
            t = lc_rd32(b + j.templ + 4 * w);
            if (kind == LC_FIX_REC16) {
                e = t + 2;
                if (t > 0xffff)
                    return LC_E_FIX;
                if (e > c->rec_need)
                    c->rec_need = e;
            } else if (kind <= LC_FIX_TABLES && t >= lc_fix_span(c, kind)) {
                return LC_E_FIX;            /* past its buffer (or a buffer the geometry has not) */
            } else if ((kind == LC_FIX_TONE && f[3]) || (kind == LC_FIX_PRESET && t >= c->presets) ||
                       (kind == LC_FIX_GRAIN && f[3] > 2)) {
                return LC_E_FIX;
            }
        }
    }
    return LC_OK;
}

#endif
