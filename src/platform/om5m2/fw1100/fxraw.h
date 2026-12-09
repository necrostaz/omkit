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

/* The dump file (a debug build's [debug] fx_dump): FXR_DUMP_HEAD bytes of header, then bands of the lease's areas as
 * the stages left them - not the whole copy: F copies the bands into an arena block (a few hundred KB, through the
 * firmware's window) and gives the lease back at once, and the core task writes the block to the card later, when the
 * camera does not use it (a lease kept for the card's sake would break the heap's reserve rule, and the core task's
 * writes wait while the camera shoots or writes - a series held behind its own still). The bands: FXR_BANDS of `rows`
 * rows of the copy at a quarter, the middle (the debug mark's first row) and three quarters of the area, and the cells'
 * rows under them (rows / 4, at least 1) of each plane of M0 and of M, each kept only if its stage ran. A segment:
 * {area << 24 | first row, rows}; a row of the copy is `pitch` bytes from the copy's offset, a row of a plane
 * `plane_row` bytes from the plane's (rows of cells of the area, the planes p00, p01, p10, p11). The header's words
 * (little-endian) */
#define FXR_DUMP_MAGIC 0x52584d4fu          /* "OMXR" */
#define FXR_DUMP_VERSION 3u               /* 3: the header's second part (Halation II) */
#define FXR_DUMP_HEAD 640u
#define FXR_BANDS 3u
#define FXR_SEGS (FXR_BANDS * 9u)            /* the copy's band and 4 planes of M0 and of M, a band each */
enum { FXR_A_COPY, FXR_A_M0 = 1, FXR_A_M = 5 }; /* + the plane */
enum {
    FXR_H_MAGIC, FXR_H_VERSION, FXR_H_HEAD, FXR_H_BYTES, FXR_H_PITCH, FXR_H_ROWS, FXR_H_JOB, FXR_H_PLANNED, FXR_H_DONE,
    FXR_H_SWAPPED, FXR_H_LEASE, FXR_H_BASE, FXR_H_X, FXR_H_Y, FXR_H_W, FXR_H_H, FXR_H_DESC, FXR_H_NSEG = 32,
    FXR_H_PROW, FXR_H_SEG,
    /* the layers' inputs, so the PC's model computes the same plan (omk_fxbh.h): the job's strengths (Bloom | Halation
     * << 8), the shot (the black's mean in codes, white, white balance R, B), the settings (fxbh_set: its 23
     * half-words, low first, in FXR_SET_WORDS words each: Bloom's, then the first Halation's - 0 now, Halation is II
     * in the second part); the frame's black as the descriptor holds it (D+240..246: R |
     * Gr << 16, Gb | B << 16, quarters of a code) and where the shot's black came from (FXR_BS_* | the check's
     * FXR_BLACK_* << 8: from the frame - the layers took these 4, else 4 x the mean for every plane); 0 in a header
     * without them */
    FXR_SET_WORDS = 12,
    FXR_H_LOOK = 90, FXR_H_SHOT, FXR_H_SETS = FXR_H_SHOT + 4, FXR_H_OB = FXR_H_SETS + 2 * FXR_SET_WORDS,
    FXR_H_BSRC = FXR_H_OB + 2,
    /* the lens's (omk_fxlens.h): its set | black and white << 8 | the kernel's bands << 16 | the kernel's working
     * memory in M << 24, the CRC-32 and bytes of the record of mode raw the stages took (the PC's model takes the record
     * of that CRC from the lens's table); 0 - no lens */
    FXR_H_LENS, FXR_H_LCRC, FXR_H_LBYTES,
    FXR_H_WORDS = 128
};
/* The header's second part (version 3; the words FXR_H_WORDS.. of the file, numbered from it): Halation II (omk_fxh2.h) -
 * 1 when Halation is II (always now; 0 in the dumps of the first version), its settings (fxh2_set: 27 half-words, low first); 1 when R filled M0's right edge (with or
 * without the lens; the lens's word has it as bit 25 too); the rest 0 */
enum { FXR_H_H2, FXR_H_H2SET, FXR_H_EDGE = FXR_H_H2SET + 14, FXR_H2_WORDS = FXR_DUMP_HEAD / 4u - FXR_H_WORDS };

static inline void fxr_dump_head(u32 *hd, const fx_geom *g, const u8 *d, u32 job, u32 planned, u32 done, u32 swapped,
                                 u32 lease, u32 base)
{
    u32 i;

    for (i = 0; i < FXR_H_WORDS; i++)
        hd[i] = 0;
    hd[FXR_H_MAGIC] = FXR_DUMP_MAGIC;
    hd[FXR_H_VERSION] = FXR_DUMP_VERSION;
    hd[FXR_H_HEAD] = FXR_DUMP_HEAD;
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
    hd[FXR_H_PROW] = fx_plane_row(g);
    for (i = 0; i < 16; i++)
        hd[FXR_H_DESC + i] = fxr_u32(d + 4 * i);
}

/* The first row of band b (of FXR_BANDS) of `rows` rows of the copy: even, inside the area */
static inline u32 fxr_band_row(const fx_geom *g, u32 b, u32 rows)
{
    u32 y = b == 1 ? g->h / 2 & ~1u : (b ? 3u * g->h / 4 : g->h / 4) & ~1u;

    if (y + rows > g->h)
        y = (g->h - rows) & ~1u;
    return g->y + y;
}

/* The segments of a dump into hd (FXR_H_NSEG, FXR_H_SEG...) and their bytes: the copy's bands if the copy is made
 * (`copy`), the planes' of M0 if the cells are (`m0`), of M if a layer added to it (`m`). Each segment's source: the
 * offset from the base, fxr_seg_src */
static inline u32 fxr_dump_segs(u32 *hd, const fx_geom *g, u32 rows, int copy, int m0, int m)
{
    u32 b, p, n = 0, bytes = 0, y, cr = rows / FX_CELL ? rows / FX_CELL : 1u, prow = fx_plane_row(g);

    for (b = 0; b < FXR_BANDS; b++) {
        y = fxr_band_row(g, b, rows);
        if (copy) {
            hd[FXR_H_SEG + 2 * n] = (u32)FXR_A_COPY << 24 | y;
            hd[FXR_H_SEG + 2 * n++ + 1] = rows;
            bytes += rows * g->pitch;
        }
        y = (y - g->y) / FX_CELL;
        if (y + cr > g->h / FX_CELL)
            y = g->h / FX_CELL - cr;
        for (p = 0; p < 8; p++) {
            if (p < 4 ? !m0 : !m)
                continue;
            hd[FXR_H_SEG + 2 * n] = (u32)(FXR_A_M0 + p) << 24 | y;
            hd[FXR_H_SEG + 2 * n++ + 1] = cr;
            bytes += cr * prow;
        }
    }
    hd[FXR_H_NSEG] = n;
    hd[FXR_H_BYTES] = bytes;
    return bytes;
}

/* Segment k's source: the offset from the base and the bytes (the areas' offsets: the plan's copy, m0, m; a plane's
 * stride plane_bytes) */
static inline u32 fxr_seg_src(const u32 *hd, u32 k, u32 copy, u32 m0, u32 m, u32 plane_bytes, u32 *bytes)
{
    u32 a = hd[FXR_H_SEG + 2 * k] >> 24, y = hd[FXR_H_SEG + 2 * k] & 0xffffffu, n = hd[FXR_H_SEG + 2 * k + 1];

    if (a == FXR_A_COPY) {
        *bytes = n * hd[FXR_H_PITCH];
        return copy + y * hd[FXR_H_PITCH];
    }
    *bytes = n * hd[FXR_H_PROW];
    return (a < FXR_A_M ? m0 + (a - FXR_A_M0) * plane_bytes : m + (a - FXR_A_M) * plane_bytes) + y * hd[FXR_H_PROW];
}

/* The most a dump of `rows` rows a band can take (its arena block) */
static inline u32 fxr_dump_max(const fx_geom *g, u32 rows)
{
    u32 cr = rows / FX_CELL ? rows / FX_CELL : 1u;

    return FXR_BANDS * (rows * g->pitch + 8u * cr * fx_plane_row(g));
}

/* The frame's black level in the descriptor (firmware code, REC's 0x60424435 filling D before the job's steps run):
 * u16 D+240..246 - R, Gr, Gb, B in quarters of a RAW code (14 bits). An ordinary still's comes from the shot's own
 * measure of the sensor's optical black (the shooting sequencer's S+28620..28626, rounded from its frame results; it
 * changes from frame to frame); some multi-frame modes put one value in all four. A correction may then rewrite it
 * (0x6037e63b, given D+240), and only after it is the MakerNote's BlackLevel2 (0x2040 tag 0x0600) written as D+240..246
 * >> 2 - the ORF's black is this field. D+256..262 is a copy made before the correction. The development's parameter
 * builder 0x6038aac0 copies D+240 into its block (+1536) as well. */
#define FXR_D_OB 240u
#define FXR_D_OB_COPY 256u
/* The levels the phase takes for a black (12-bit codes): the ORFs seen hold 254..259 per channel at ISO 800..3200, the
 * sensor's pedestal is 256 (GainBase); outside these bounds, or channels further apart than FXR_BLACK_SPREAD, the field
 * is taken for not the frame's black and the setting is used (logged) */
#define FXR_BLACK_DEF 256u                 /* [debug] fx_black's default (and auto's when not plausible) */
#define FXR_BLACK_LO 192u
#define FXR_BLACK_HI 320u
#define FXR_BLACK_SPREAD 16u
enum { FXR_BLACK_OK, FXR_BLACK_RANGE, FXR_BLACK_APART };
/* Where the phase's black came from (the log, the dump's header) */
enum { FXR_BS_SETTING, FXR_BS_FRAME, FXR_BS_FALLBACK };

/* The descriptor's 4 levels (quarters) into q[4] */
static inline void fxr_black_read(const u8 *d, u32 *q)
{
    u32 c;

    for (c = 0; c < 4; c++)
        q[c] = fxr_u16(d + FXR_D_OB + 2u * c);
}

/* FXR_BLACK_OK, or why the levels q[4] (quarters) are not a plausible black */
static inline u32 fxr_black_check(const u32 *q)
{
    u32 c, lo = q[0], hi = q[0];

    for (c = 0; c < 4; c++) {
        if (q[c] < 4u * FXR_BLACK_LO || q[c] > 4u * FXR_BLACK_HI)
            return FXR_BLACK_RANGE;
        lo = q[c] < lo ? q[c] : lo;
        hi = q[c] > hi ? q[c] : hi;
    }
    return hi - lo > 4u * FXR_BLACK_SPREAD ? FXR_BLACK_APART : FXR_BLACK_OK;
}

/* The one black of the layers (omk_fxbh.h takes one for all planes): the mean of the 4 levels, rounded, in codes */
static inline u32 fxr_black_mean(const u32 *q)
{
    return (q[0] + q[1] + q[2] + q[3] + 8u) / 16u;
}

/* The phase's black: the setting, or with `frame` the frame's (q[4], quarters) if plausible, else the setting. *src
 * FXR_BS_*, *why the check's answer */
static inline u32 fxr_black_pick(u32 setting, int frame, const u32 *q, u32 *src, u32 *why)
{
    *why = fxr_black_check(q);
    if (!frame) {
        *src = FXR_BS_SETTING;
        return setting;
    }
    if (*why != FXR_BLACK_OK) {
        *src = FXR_BS_FALLBACK;
        return setting;
    }
    *src = FXR_BS_FRAME;
    return fxr_black_mean(q);
}

/* The phase's flag in the JPEG's EXIF UserComment (pictprof.c drv_exif_flag: the last FXR_EXIF_FLAG of its 117
 * characters, while a look module's text is there - FILMLOOK's `exif = on`): " RAWFX=ok" - the effects the still asked
 * for were made; " RAWFX=NN" - not, or not all of them, NN the reason: the record's why (1..29: fxraw.c's W_*), or
 * FXR_EXIF_FAILED (a stage failed), FXR_EXIF_LEFT (a stage left out), FXR_EXIF_LENS (the lens refused) */
#define FXR_EXIF_FLAG 9u
enum { FXR_EXIF_OK = 0, FXR_EXIF_FAILED = 30, FXR_EXIF_LEFT = 31, FXR_EXIF_LENS = 32 };

/* The reason: the first of why, a failed stage, a stage left out, the lens refused; FXR_EXIF_OK - none */
static inline u32 fxr_exif_code(u32 why, u32 failed, u32 left, u32 lens_refused)
{
    return why ? why : failed ? FXR_EXIF_FAILED : left ? FXR_EXIF_LEFT : lens_refused ? FXR_EXIF_LENS : FXR_EXIF_OK;
}

/* The flag's FXR_EXIF_FLAG characters for the code (codes above 99: 99) */
static inline void fxr_exif_text(char *t, u32 code)
{
    t[0] = ' ', t[1] = 'R', t[2] = 'A', t[3] = 'W', t[4] = 'F', t[5] = 'X', t[6] = '=';
    if (!code) {
        t[7] = 'o', t[8] = 'k';
        return;
    }
    code = code > 99u ? 99u : code;
    t[7] = (char)('0' + code / 10u);
    t[8] = (char)('0' + code % 10u);
}

#endif
