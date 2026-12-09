/* The lens's requests to the image engine, as plain C: the parameter block of each job of the lens's containers
 * (omk_lensc.h), which the optics worker (opticsdrv.c) fills and posts through the DSP service, one request at a time,
 * slot 0. The host test (tests/host/test_lens.c) runs the very code. The includer defines u8, u16, u32, s32 and
 * includes omk_lensc.h.
 *
 * The groups in a still, after the development's pass and the reduction that makes the small frame (the layer, 0x1060),
 * each a container of jobs run in its order:
 *   LJ_CELLS  (LENSC) the picture's cells into the layer's words (F_l) and the layer's lowpass in the work area;
 *   LJ_KERNEL (LENSK) the kernel on the picture in place, band by band from the top (the lateral colour, the blurred
 *                   share, the attenuation from the lowpass); it reads the lowpass the cells left in the work area;
 *   LJ_GRAIN  (LENSG) the look's grain on the picture (the still's route blends none when the lens has its grain);
 *   LJ_LAYER  (LENSL) the layer's words over F_l (the halo, the field, the colour), its pyramid over the work area.
 * Every check comes before the first job of LJ_CELLS (a refusal there: the picture as without the lens). After the
 * kernel's first job that writes the picture it is changed: a failure then leaves it as it is, with a warning.
 *
 * A job's block, copied by the service's setter into the engine's local memory at the job's par_local (0x0800), is its
 * template with the head below and the fixups applied. Words, little-endian. The programs do not read the head (words
 * 0..31; the service checks the container instead): it is there for a dump of the window.
 *   0 magic (LJ_MAGIC + kind)   1 version 2
 *   2 the picture's bus address (row 0; format 0x302: Y0 Cb Y1 Cr, 8 bits)   3 its width | height << 16   4 its row, bytes
 *   5 the layer's bus address (4 bytes a pixel: Y, Cb, Cr, 0)   6 its width | height << 16   7 its row, bytes
 *   8 the work area's bus address (the job's buffer 0x10A0)   9 its bytes   10 0 | the picture's rows << 16
 *   11 0 | 1 << 16   12 flags: bit 0 the colour tables in force black and white; bits 8..15 the look's white (a code,
 *      0 - not known); bits 16..21 the bytes of Y, Cb, Cr in a layer word (Y | Cb << 2 | Cr << 4)
 *   13 the grain (LJ_GRAIN): its gain | its strength 1..3 << 16   14 the bus address of the grain texture's row that
 *      falls on the picture's row 0 (lj_texture)
 *   15 the record's bytes (0 for the grain)   16 the tables' block's bus address   17 0x80 | the template's words << 16
 *   18 the job's number | the group's jobs << 16   19 the grain: the tile's mean   20..31 0
 *   32.. the template's words with the fixups
 *
 * The grain (LJ_GRAIN, R22): the still's route blends no grain; the program adds the texture the firmware built for the
 * job (the grain film's texture node: the tile repeated over 1536 x 1536 and copied over the whole texture) to the Y of
 * the picture, weighted by the tables' section LC_TAB_GMASK, after the kernel. The texture's descriptor (the record's,
 * rec+8) is checked against the picture here (lj_texture): its format, its rows those of the picture, the picture's
 * centre on its centre and the picture inside it, the row the picture's row 0 falls on at a multiple of 64. */
#ifndef OMK_LENSJOB_H
#define OMK_LENSJOB_H

#define LJ_MAGIC 0x4c534e00u                /* "\0NSL": the kind in the low byte - "1NSL", "KNSL", "LNSL", "GNSL" */
#define LJ_VERSION 2
#define LJ_IMG_HEAD 64                      /* a program's .DSP image (format 1): its rows after its head */

/* The kinds, in their order in a still; their byte in the magic */
enum { LJ_CELLS, LJ_KERNEL, LJ_GRAIN, LJ_LAYER, LJ_KINDS };
static const char lj_kind_char[LJ_KINDS] = {'1', 'K', 'G', 'L'};

/* Why a block was not made; why a grain texture is not taken */
enum { LJ_OK, LJ_E_SIZE, LJ_E_SHAPE, LJ_E_FIX };
enum { LJ_T_OK, LJ_T_NONE, LJ_T_FORMAT, LJ_T_ROWS, LJ_T_CENTRE, LJ_T_COVER, LJ_T_ALIGN, LJ_T_GAIN, LJ_T_N };

#define LJ_TEX_FORMAT 0x302                 /* 2 bytes a pixel: the tile's value 0..63 in byte 0, a byte not read */
#define LJ_GAIN_MAX 2047                    /* the tile's gain the program takes (K = w g / 64 in 16 bits) */
#define LJ_MEAN_MAX 63                      /* the tile's values: 0..63 */

typedef struct {
    u32 bus;                                /* the plane's first row as the engine addresses it */
    u32 w, h;                               /* pixels */
    u32 row;                                /* bytes from a row to the next */
} lj_plane;

/* What a group's jobs are given: the planes, the buffers and the sources of the fixups */
typedef struct {
    u32 kind;                               /* LJ_* */
    lj_plane frame, layer;                  /* the picture (2 bytes a pixel), the layer (4) */
    u32 work, work_bytes;                   /* the work area (0x10A0) */
    u32 tables;                             /* the tables' block (lenstab.h) */
    u32 flags;
    u32 grain, texture;                     /* LJ_GRAIN: gain | strength << 16, the texture's row on the picture's row 0
                                               (lj_texture); 0 - none */
    u32 mean;                               /* LJ_GRAIN: the tile's mean */
    const volatile u8 *rec;                 /* the variant's record (LC_FIX_REC16) */
    u32 rec_bytes;
    const volatile u32 *preset;             /* the group's preset words (LC_FIX_PRESET) */
    u32 presets;
    u32 tone_shift;                         /* LC_FIX_TONE 0 */
} lj_job;

/* A plane the engine can be given: bpp bytes a pixel, its row at least its width, all below 64K */
static inline int lj_plane_ok(const lj_plane *p, u32 bpp)
{
    return p->bus && !(p->bus & 3) && p->w && p->h && p->w < 0x10000 && p->h < 0x10000 && p->row >= p->w * bpp &&
           !(p->row & 3);
}

/* The grain texture of a still (graindrv.c's drv_grain_texture): the record's descriptor, the job's gain and chroma */
typedef struct {
    u32 bus;                                /* its first row: the descriptor's word 0 + (h+14216 & rec+92) */
    u32 format;                             /* +8 */
    u32 w, w2, h;                           /* +10, +12: its width (both); +14: its height (the picture's, up to 32) */
    u32 cx, cy;                             /* +24, +26: its centre, where the picture's centre falls */
    u32 gain, mean, chroma;                 /* the job's gain of the tile, the tile's mean, the chroma's gain */
} lj_tex;

/* The texture d for the picture f: LJ_T_OK and *row0 - the bus address of its row that falls on the picture's row 0 (the
 * column 0 on the picture's column 0), or why not. The program reads it with the picture's row bytes and its own
 * 64-byte steps */
static inline u32 lj_texture(const lj_tex *d, const lj_plane *f, u32 *row0)
{
    u32 ox, oy;

    if (!d->bus)
        return LJ_T_NONE;
    if (d->format != LJ_TEX_FORMAT)
        return LJ_T_FORMAT;
    if (!f->row || d->w != d->w2 || 2 * d->w != f->row)
        return LJ_T_ROWS;                   /* the program steps the picture's and the texture's rows alike */
    if (2 * d->cx < f->w || 2 * d->cy < f->h)
        return LJ_T_CENTRE;
    ox = d->cx - f->w / 2;
    oy = d->cy - f->h / 2;
    if (d->w < f->w + ox || d->h < f->h + oy || d->h > 0xffffffffu / f->row)
        return LJ_T_COVER;
    *row0 = d->bus + oy * f->row + 2 * ox;
    if (*row0 & 63)
        return LJ_T_ALIGN;
    if (!d->gain || d->gain > LJ_GAIN_MAX || d->mean > LJ_MEAN_MAX)
        return LJ_T_GAIN;
    return LJ_T_OK;
}

/* The blend of a still's layer with the picture (the blend block's image, opticsdrv.c's drv_optics_blend): the lens's
 * layer word holds Y with an offset of 128, as it holds its chroma (the layer program's literal), so the layer's input
 * takes -128 in Y too: the low half of that input's offset word, a signed 16-bit value (the grain's own case writes
 * minus its tile's mean there, seen on the camera). The high half - the chroma's -128 - and every other word stay as the
 * image has them. layer_is_a: case 12 (the pass that enlarges and blends, 0x403), the layer the first input (+80); else
 * case 11, the layer the second input (+124) */
#define LJ_BL_OFFSET_A 80
#define LJ_BL_OFFSET_B 124
#define LJ_Y_OFFSET 0xff80u                 /* -128 */
static inline void lj_blend_y(volatile u8 *img, u32 layer_is_a)
{
    volatile u32 *w = (volatile u32 *)(img + (layer_is_a ? LJ_BL_OFFSET_A : LJ_BL_OFFSET_B));

    *w = (*w & 0xffff0000u) | LJ_Y_OFFSET;
}

/* The planes and the work area fit what a container was built for (its geometry; 0 - any): 1 - yes */
static inline int lj_fits(const lc_info *c, const lj_job *j)
{
    return lj_plane_ok(&j->frame, 2) && j->frame.w == c->frame_w && j->frame.h == c->frame_h &&
           j->frame.row == c->frame_pitch && (!c->layer_w || (lj_plane_ok(&j->layer, 4) && j->layer.w == c->layer_w &&
           j->layer.h == c->layer_h)) && (!c->layer_pitch || j->layer.row == c->layer_pitch) &&
           (!c->work_bytes || (j->work && !(j->work & 63) && c->work_bytes <= j->work_bytes));
}

/* Job k of the container cont into par (par_max bytes, words): LJ_OK and *o (the job: its program, block, estimate), or
 * LJ_E_SIZE (the block longer than par_max), LJ_E_FIX (a fixup's source missing: the record shorter than its field, a
 * preset word not made). The grain's fixups of a job without a texture (another group, or texture 0) give the picture's
 * row for the texture's and the gain 0: the program writes the picture back as it was. The fixups' targets and kinds
 * were checked with the container (lc_check). A refusal may leave a part written: the block is posted only after LJ_OK */
static inline u32 lj_block(volatile u32 *par, u32 par_max, const volatile u8 *cont, u32 k, const lj_job *j, lc_job *o)
{
    u32 i, w, t, v, n, tex = j->kind == LJ_GRAIN && j->texture;
    const volatile u8 *f;

    lc_job_at(cont, k, o);
    if (o->par_bytes > par_max || o->par_bytes < LC_PAR_HEAD || j->kind >= LJ_KINDS)
        return LJ_E_SIZE;
    n = (o->par_bytes - LC_PAR_HEAD) / 4;
    par[0] = LJ_MAGIC | (u8)lj_kind_char[j->kind];
    par[1] = LJ_VERSION;
    par[2] = j->frame.bus;
    par[3] = j->frame.w | j->frame.h << 16;
    par[4] = j->frame.row;
    par[5] = j->layer.bus;
    par[6] = j->layer.w | j->layer.h << 16;
    par[7] = j->layer.row;
    par[8] = j->work;
    par[9] = j->work ? j->work_bytes : 0;
    par[10] = j->frame.h << 16;
    par[11] = 1u << 16;
    par[12] = j->flags;
    par[13] = j->kind == LJ_GRAIN ? j->grain : 0;
    par[14] = j->kind == LJ_GRAIN ? j->texture : 0;
    par[15] = j->kind == LJ_GRAIN ? 0 : j->rec_bytes;
    par[16] = j->tables;
    par[17] = LC_PAR_HEAD | n << 16;
    par[18] = k | lc_rd16(cont + LC_H_JOBS) << 16;
    par[19] = j->kind == LJ_GRAIN ? j->mean : 0;
    for (i = 20; i < LC_PAR_HEAD / 4; i++)
        par[i] = 0;
    for (i = 0; i < n; i++)
        par[LC_PAR_HEAD / 4 + i] = lc_rd32(cont + o->templ + LC_PAR_HEAD + 4 * i);
    for (i = 0, f = cont + o->fix; i < o->nfix; i++, f += LC_FIX) {
        w = lc_rd16(f);
        t = par[w];
        switch (f[2]) {
        case LC_FIX_FRAME: v = j->frame.bus + t; break;
        case LC_FIX_LAYER: v = j->layer.bus + t; break;
        case LC_FIX_WORK: v = j->work + t; break;
        case LC_FIX_TABLES: v = j->tables + t; break;
        case LC_FIX_REC16:
            if (!j->rec || t + 2 > j->rec_bytes)
                return LJ_E_FIX;
            v = lc_rd16(j->rec + t);
            break;
        case LC_FIX_TONE: v = j->tone_shift; break;
        case LC_FIX_PRESET:
            if (!j->preset || t >= j->presets)
                return LJ_E_FIX;
            v = j->preset[t];
            break;
        case LC_FIX_GRAIN:
            v = f[3] == 0 ? (tex ? j->texture : j->frame.bus) + t : f[3] == 1 ? (tex ? j->grain & 0xffff : 0) :
                4 * (tex ? j->mean : 0);
            break;
        default: return LJ_E_FIX;
        }
        par[w] = v;
    }
    return LJ_OK;
}

#endif
