/* The lens's requests to the image engine, as plain C: the parameter block of each of its programs, which the optics
 * worker (opticsdrv.c) fills and posts through the DSP service, one request at a time, slot 0. The host test
 * (tests/host/test_lens.c) runs the very code. The includer defines u8 and u32.
 *
 * The order in the optics step of a still with a lens, after the development's pass and the reduction that makes the
 * small frame (the layer, 0x1060):
 *   LJ_CELLS  (L1)  the picture's cells summed into the layer's words (F_l): reads the picture, writes the layer;
 *   LJ_KERNEL (K1..Kn) the kernel on the picture in place, band by band from the top (each band all its strips), the
 *                   attenuation from F_l; the border area keeps the rows and columns a band needs as they were;
 *   LJ_GRAIN        the look's grain on the picture (the still's route blends none when the lens has its grain);
 *   LJ_LAYER  (L2)  the layer's words over F_l (the halo, the field, the colour): the blend adds them later.
 * Every check comes before L1 (a refusal there: the picture as without the lens). After K1 the picture is changed: a
 * failure then leaves it as it is, with a warning in the log.
 *
 * The programs are built on the computer; what they read is this block, copied by the service's setter into the engine's
 * local memory at the image's param_local (the .DSP head's param_bytes long: the head below and, for L1, K and L2, the
 * lens table's record of the variant). Words, little-endian. Version LJ_VERSION: a program checks the magic of its kind
 * and the version and stops at once otherwise (nothing written).
 *   0 magic (LJ_MAGIC + kind)   1 version
 *   2 the picture's bus address (row 0; format 0x302: Y0 Cb Y1 Cr, 8 bits)   3 its width | height << 16   4 its row, bytes
 *   5 the layer's bus address (4 bytes a pixel: Y, Cb, Cr, 0)   6 its width | height << 16   7 its row, bytes
 *   8 the work area's bus address (K: the border area in the arena; L2: the buffer 0x10A0 of the job; 0 - none)
 *   9 its bytes   10 the band: first row | rows << 16 (K; L1, L2: the whole picture)   11 the band's number | the bands << 16
 *   12 flags: bit 0 the colour tables in force black and white; bits 8..15 the look's white (a code, 0 - not known);
 *      bits 16..21 the bytes of Y, Cb, Cr in a layer word (Y | Cb << 2 | Cr << 4)
 *   13 the grain (LJ_GRAIN): its gain | its strength 1..3 << 16   14 the grain texture's bus address (0 - not known)
 *   15 the record's bytes (0 for the grain)   16..31 reserved, 0   32.. the record, then zeros to param_bytes */
#ifndef OMK_LENSJOB_H
#define OMK_LENSJOB_H

#define LJ_MAGIC 0x4c534e00u                /* "\0NSL": the kind in the low byte - "1NSL", "KNSL", "LNSL", "GNSL" */
#define LJ_VERSION 1
#define LJ_HEAD 128                         /* bytes before the record */
#define LJ_PAR_MAX 0x1700u                  /* what the service's setter writes into the window at most (dspwork.h) */
#define LJ_REC_MAX 4096u                    /* an OLNS record: 304 bytes for M1 (L 7, J 2), 688 for a pinhole; a tile bank
                                               (M2) does not go whole */

/* The kinds, in their order in a still; their byte in the magic */
enum { LJ_CELLS, LJ_KERNEL, LJ_GRAIN, LJ_LAYER, LJ_KINDS };
static const char lj_kind_char[LJ_KINDS] = {'1', 'K', 'G', 'L'};

/* Why a block was not made */
enum { LJ_OK, LJ_E_SIZE, LJ_E_SHAPE };

typedef struct {
    u32 bus;                                /* the plane's first row as the engine addresses it */
    u32 w, h;                               /* pixels */
    u32 row;                                /* bytes from a row to the next */
} lj_plane;

typedef struct {
    u32 kind;                               /* LJ_* */
    lj_plane frame, layer;                  /* the picture (2 bytes a pixel), the layer (4) */
    u32 work, work_bytes;                   /* the work area, 0 - none */
    u32 band;                               /* K: rows of a band */
    u32 k;                                  /* K: the band's number */
    u32 flags;
    u32 grain, texture;                     /* LJ_GRAIN: gain | strength << 16, the texture's bus address */
} lj_job;

static inline void lj_fill(volatile u32 *p, u32 n, u32 v)
{
    u32 i;

    for (i = 0; i < n; i++)
        p[i] = v;
}

/* The record's bytes into p by words (rec_bytes a multiple of 4: an OLNS record is one of 16), little-endian whatever
 * the CPU */
static inline void lj_rec(volatile u32 *p, const volatile u8 *rec, u32 rec_bytes)
{
    u32 i;

    for (i = 0; i < rec_bytes / 4; i++)
        p[i] = (u32)rec[4 * i] | (u32)rec[4 * i + 1] << 8 | (u32)rec[4 * i + 2] << 16 | (u32)rec[4 * i + 3] << 24;
}

/* A plane the engine can be given: bpp bytes a pixel, its row at least its width, all below 64K */
static inline int lj_plane_ok(const lj_plane *p, u32 bpp)
{
    return p->bus && !(p->bus & 3) && p->w && p->h && p->w < 0x10000 && p->h < 0x10000 && p->row >= p->w * bpp &&
           !(p->row & 3);
}

/* The number of bands of `band` rows over a picture h rows high (the last one shorter); 0 - no band */
static inline u32 lj_bands(u32 h, u32 band)
{
    return band ? (h + band - 1) / band : 0;
}

/* Band k of the picture: its first row and its rows; 0 - no such band */
static inline int lj_band(u32 h, u32 band, u32 k, u32 *y0, u32 *rows)
{
    if (k >= lj_bands(h, band))
        return 0;
    *y0 = k * band;
    *rows = h - *y0 < band ? h - *y0 : band;
    return 1;
}

/* Job j's block into par (par_bytes, the image's): LJ_OK, LJ_E_SIZE (the head and the record do not fit, the record not
 * in words or too long, or missing where the kind needs it), LJ_E_SHAPE (a plane or the band not one the program takes).
 * Nothing written on a refusal */
static inline u32 lj_block(volatile u32 *par, u32 par_bytes, const lj_job *j, const volatile u8 *rec, u32 rec_bytes)
{
    u32 y0 = 0, rows, n = 1, k = 0;

    if (j->kind >= LJ_KINDS)
        return LJ_E_SHAPE;
    if (j->kind == LJ_GRAIN)
        rec_bytes = 0;                      /* the grain takes no record */
    else if (!rec || !rec_bytes)
        return LJ_E_SIZE;
    if ((rec_bytes & 3) || rec_bytes > LJ_REC_MAX || (par_bytes & 3) || par_bytes > LJ_PAR_MAX ||
        par_bytes < LJ_HEAD + rec_bytes)
        return LJ_E_SIZE;
    if (!lj_plane_ok(&j->frame, 2) || (j->kind != LJ_GRAIN && !lj_plane_ok(&j->layer, 4)))
        return LJ_E_SHAPE;
    rows = j->frame.h;
    if (j->kind == LJ_KERNEL) {
        if (!lj_band(j->frame.h, j->band, j->k, &y0, &rows))
            return LJ_E_SHAPE;
        n = lj_bands(j->frame.h, j->band);
        k = j->k;
    }
    par[0] = LJ_MAGIC | (u8)lj_kind_char[j->kind];
    par[1] = LJ_VERSION;
    par[2] = j->frame.bus;
    par[3] = j->frame.w | j->frame.h << 16;
    par[4] = j->frame.row;
    par[5] = j->kind == LJ_GRAIN ? 0 : j->layer.bus;
    par[6] = j->kind == LJ_GRAIN ? 0 : j->layer.w | j->layer.h << 16;
    par[7] = j->kind == LJ_GRAIN ? 0 : j->layer.row;
    par[8] = j->work;
    par[9] = j->work ? j->work_bytes : 0;
    par[10] = y0 | rows << 16;
    par[11] = k | n << 16;
    par[12] = j->flags;
    par[13] = j->kind == LJ_GRAIN ? j->grain : 0;
    par[14] = j->kind == LJ_GRAIN ? j->texture : 0;
    par[15] = rec_bytes;
    lj_fill(par + 16, (LJ_HEAD - 64) / 4, 0);
    lj_rec(par + LJ_HEAD / 4, rec, rec_bytes);
    lj_fill(par + (LJ_HEAD + rec_bytes) / 4, (par_bytes - LJ_HEAD - rec_bytes) / 4, 0);
    return LJ_OK;
}

#endif
