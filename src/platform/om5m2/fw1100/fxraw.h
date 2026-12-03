/* The phase `raw` of the effects' pipeline on the camera (a debug build's, fxraw.c): its plain parts - the RAW's
 * descriptor read into the pipeline's geometry and checked, the engine's requests over the copy's rows, the debug mark
 * written into packed rows, the lease's guards and the dump file's header. Plain C, no firmware address or call: the host
 * test (tests/host/test_fxraw.c) runs the very code. The includer defines u8, u16, u32 (omk_types.h) and includes
 * omk_fx.h.
 *
 * The developments' input descriptor D = h+36, 64 bytes (firmware code: REC fills it before the job's steps run; the
 * development's node 0x6039f787 copies D+0..63 into the pass's request B+20 before each pass, the mask's 0x900 and the
 * picture's 0x901 alike, and no other reader of the address D+0 is known): +0 the RAW's bus address, +4 0, u16 +8 the
 * format (0x107: Bayer, 12 bits, 10 pixels to 16 bytes, the first pixel in the low bits), u16 +10 a row in pixels,
 * u16 +12 and +14 the frame's width and rows, u16 +16 and +18 the picture's area. The camera gave one shape in every
 * mode and aspect seen (5240 pixels a row = 8384 bytes, 5208 x 3912, the area 5184 x 3888); the phase runs only on it.
 * The area's corner is not in these words: it is taken centred in the frame (12, 12) - the pipeline's model takes the
 * same, and nothing but the debug mark uses it yet. */
#ifndef OMK_FXRAW_H
#define OMK_FXRAW_H

#define FXR_D_BUS 0
#define FXR_D_ZERO 4
#define FXR_D_FMT 8
#define FXR_D_PITCH 10
#define FXR_D_W 12
#define FXR_D_H 14
#define FXR_D_AW 16
#define FXR_D_AH 18
#define FXR_FMT 0x107u
#define FXR_PACK 10u                        /* pixels a 16-byte group */
#define FXR_PITCH_PX 5240u
#define FXR_W 5208u
#define FXR_H 3912u
#define FXR_AW 5184u
#define FXR_AH 3888u

static inline u32 fxr_u16(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8;
}

static inline u32 fxr_u32(const u8 *p)
{
    return fxr_u16(p) | fxr_u16(p + 2) << 16;
}

/* Why the descriptor is not the phase's */
enum { FXR_DESC_OK, FXR_DESC_FORMAT, FXR_DESC_SHAPE, FXR_DESC_ZERO, FXR_DESC_ADDR };

/* The descriptor d (64 bytes) into g; heap_lo..heap_hi the image work heap (the RAW must lie outside it: a lease is
 * never the development's input before the phase swaps it). FXR_DESC_OK or why not */
static inline u32 fxr_geom(const u8 *d, u32 heap_lo, u32 heap_hi, fx_geom *g)
{
    u32 bus = fxr_u32(d + FXR_D_BUS), pitch = fxr_u16(d + FXR_D_PITCH);

    if (fxr_u16(d + FXR_D_FMT) != FXR_FMT)
        return FXR_DESC_FORMAT;
    if (pitch != FXR_PITCH_PX || fxr_u16(d + FXR_D_W) != FXR_W || fxr_u16(d + FXR_D_H) != FXR_H ||
        fxr_u16(d + FXR_D_AW) != FXR_AW || fxr_u16(d + FXR_D_AH) != FXR_AH)
        return FXR_DESC_SHAPE;
    if (fxr_u32(d + FXR_D_ZERO))
        return FXR_DESC_ZERO;
    if (!bus || (bus & 63) || (bus < heap_hi && bus + pitch / FXR_PACK * 16u * FXR_H > heap_lo))
        return FXR_DESC_ADDR;
    g->pitch = pitch / FXR_PACK * 16u;
    g->width = pitch;
    g->rows = FXR_H;
    g->w = FXR_AW;
    g->h = FXR_AH;
    g->x = (FXR_W - FXR_AW) / 2u;
    g->y = (FXR_H - FXR_AH) / 2u;
    return FXR_DESC_OK;
}

/* The engine's requests over n rows, at most per rows each: request i's first row and its rows; 0 - past the end */
static inline u32 fxr_band(u32 n, u32 per, u32 i, u32 *first)
{
    u32 a;

    if (!per || i >= (n + per - 1) / per)
        return 0;
    a = i * per;
    *first = a;
    return n - a < per ? n - a : per;
}

/* The debug mark (the stage `mark`, the pipeline's model ref_mark): FXR_MARK_ROWS rows from the area's middle (an even
 * row, so the colours of the mosaic stay in place), FXR_MARK_ADD added to every pixel of the area's columns, clipped */
#define FXR_MARK_ROWS 16u
#define FXR_MARK_ADD 200u
#define FXR_MAX 4095u

static inline u32 fxr_mark_y(const fx_geom *g)
{
    return g->y + (g->h / 2u & ~1u);
}

/* A pixel of a packed group (w: its 4 words, the first pixel in the low bits of w[0]) */
static inline u32 fxr_px(const u32 *w, u32 k)
{
    u32 b = 12u * k, i = b >> 5, o = b & 31u, v = w[i] >> o;

    if (o > 20u)
        v |= w[i + 1] << (32u - o);
    return v & 0xfffu;
}

static inline void fxr_px_set(u32 *w, u32 k, u32 v)
{
    u32 b = 12u * k, i = b >> 5, o = b & 31u;

    w[i] = (w[i] & ~(0xfffu << o)) | v << o;
    if (o > 20u)
        w[i + 1] = (w[i + 1] & ~(0xfffu >> (32u - o))) | v >> (32u - o);
}

/* The mark on one packed row of `width` pixels (row: its words, read and written once each group that has pixels of the
 * columns x .. x + w - 1): add to them, clip. The bits past a group's tenth pixel (bits 120..127) stay as they were */
static inline void fxr_mark_row(volatile u32 *row, u32 width, u32 x, u32 w, u32 add)
{
    u32 g, k, p, v, q[4], end = x + w;

    if (end > width)
        end = width;
    for (g = x / FXR_PACK; g * FXR_PACK < end; g++) {
        for (k = 0; k < 4; k++)
            q[k] = row[4 * g + k];
        for (k = 0; k < FXR_PACK; k++) {
            p = g * FXR_PACK + k;
            if (p < x || p >= end)
                continue;
            v = fxr_px(q, k) + add;
            fxr_px_set(q, k, v > FXR_MAX ? FXR_MAX : v);
        }
        for (k = 0; k < 4; k++)
            row[4 * g + k] = q[k];
    }
}

/* The lease's guards: FX_GUARD bytes before the areas (fx_base) and after them, a pattern of the lease's address. The
 * number of words of a guard not as written (0 - whole) */
#define FXR_GUARD_WORDS (FX_GUARD / 4u)

static inline u32 fxr_guard_word(u32 lease, u32 i)
{
    return 0x47585246u ^ lease ^ (i * 0x9e3779b9u);   /* "FRXG" */
}

static inline void fxr_guard_put(volatile u32 *at, u32 lease)
{
    u32 i;

    for (i = 0; i < FXR_GUARD_WORDS; i++)
        at[i] = fxr_guard_word(lease, i);
}

static inline u32 fxr_guard_bad(const volatile u32 *at, u32 lease)
{
    u32 i, n = 0;

    for (i = 0; i < FXR_GUARD_WORDS; i++)
        n += at[i] != fxr_guard_word(lease, i);
    return n;
}

/* The dump file (a debug build's [debug] fx_dump): FXR_DUMP_HEAD bytes of header, then the copy as the development read
 * it - rows x pitch bytes from fx_base(lease). The header's words (little-endian) */
#define FXR_DUMP_MAGIC 0x52584d4fu          /* "OMXR" */
#define FXR_DUMP_VERSION 1u
#define FXR_DUMP_HEAD 128u
enum {
    FXR_H_MAGIC, FXR_H_VERSION, FXR_H_HEAD, FXR_H_BYTES, FXR_H_PITCH, FXR_H_ROWS, FXR_H_JOB, FXR_H_PLANNED, FXR_H_DONE,
    FXR_H_SWAPPED, FXR_H_LEASE, FXR_H_BASE, FXR_H_X, FXR_H_Y, FXR_H_W, FXR_H_H, FXR_H_DESC, FXR_H_WORDS = 32
};

static inline void fxr_dump_head(u32 *hd, const fx_geom *g, const u8 *d, u32 job, u32 planned, u32 done, u32 swapped,
                                 u32 lease, u32 base)
{
    u32 i;

    for (i = 0; i < FXR_H_WORDS; i++)
        hd[i] = 0;
    hd[FXR_H_MAGIC] = FXR_DUMP_MAGIC;
    hd[FXR_H_VERSION] = FXR_DUMP_VERSION;
    hd[FXR_H_HEAD] = FXR_DUMP_HEAD;
    hd[FXR_H_BYTES] = g->pitch * g->rows;
    hd[FXR_H_PITCH] = g->pitch;
    hd[FXR_H_ROWS] = g->rows;
    hd[FXR_H_JOB] = job;
    hd[FXR_H_PLANNED] = planned;
    hd[FXR_H_DONE] = done;
    hd[FXR_H_SWAPPED] = swapped;
    hd[FXR_H_LEASE] = lease;
    hd[FXR_H_BASE] = base;
    hd[FXR_H_X] = g->x;
    hd[FXR_H_Y] = g->y;
    hd[FXR_H_W] = g->w;
    hd[FXR_H_H] = g->h;
    for (i = 0; i < 16; i++)
        hd[FXR_H_DESC + i] = fxr_u32(d + 4 * i);
}

#endif
