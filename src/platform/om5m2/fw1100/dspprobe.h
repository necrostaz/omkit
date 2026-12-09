/* The optics step's probe of the image engine on a still's picture (a debug build's; opticsdrv.c): the band of rows it
 * takes, the CPU's sums of the band - the very sums the engine's program computes - the program's parameters and the
 * verdict, with the probe's own state (stopped after the engine's deadline). Plain C, no firmware address or call: the
 * host test (tests/host/test_dspprobe.c) runs the very code. The includer defines u32 and includes optprobe.h.
 *
 * The program (K4F.DSP, built by the PC tools): parameters of 12 bytes - the address of the band's first row, the step
 * between rows in DRAM (bytes) and the rows - 1; for each row it loads 324 vectors of 32 bytes and adds them up: A += the
 * sum of a vector's 32 bytes, B += A, a count of vectors; its result is 4 words - the mark DP_MARK, A, B, the count. The
 * CPU adds the same bytes the same way (dp_row), so the two must match word for word. */
#ifndef OMK_DSPPROBE_H
#define OMK_DSPPROBE_H

#define DP_VEC 32                           /* bytes of a vector */
#define DP_VECTORS 324                      /* vectors of a row: 5184 pixels of format 0x302 (Y0 Cb Y1 Cr, 2 bytes a
                                               pixel) = 10368 bytes */
#define DP_ROW (DP_VECTORS * DP_VEC)
#define DP_WIDTH 5184                       /* the still's width the program is made for */
#define DP_FMT 0x302                        /* the picture's format (the slot's +8) */
#define DP_ROWS_MAX 256                     /* the program's limit of rows (its loop's bound) */
#define DP_COPY_ROWS_MAX 64                 /* copy: rows x 10368 bytes of the arena, at most 648 KiB */
#define DP_Y_MIDDLE 0xffffffffu             /* the band's first row: the picture's middle */
#define DP_MARK 0x4b340f00u                 /* the program's result word 0 */
#define DP_PAR_BYTES 12
#define DP_RES_WORDS 4

enum { DP_OFF, DP_COPY, DP_FRAME, DP_RAW };  /* the probe's kind: none; the CPU copies the band into the arena and the
                                               engine reads the copy; the engine reads the picture by its bus address;
                                               the engine reads the job's RAW (the developments' input) by its address */

/* The job's RAW as the developments' input descriptor at h+36 gives it (firmware code: the node 0x6039f787 copies it
 * into B+20 before each development's pass; a still of the plain kind: format 0x107, a row of 5240 pixels packed 10 to
 * 16 bytes, 5208 x 3912 read). The band's rows step by the RAW's row, and each row's DP_ROW bytes run into the next one:
 * the sums are of bytes, the PC adds the same bytes of the ORF's data packed the same way */
#define DP_RAW_FMT 0x107
#define DP_RAW_PACK 10                      /* pixels a 16-byte unit */
#define DP_HEAD_WORDS 8                     /* the band's first words, read by the CPU (the packing seen on the PC) */

/* Why a probe was not posted (the record's skip; DPS_NONE - posted) */
enum {
    DPS_NONE,
    DPS_WAIT,                               /* the pass before did not end well: the picture is not ours to read */
    DPS_TASK,                               /* not the job task REC_IMAGE on CPU 0 */
    DPS_SECOND,                             /* the second job of a RAW+JPEG press (the ORF's preview) */
    DPS_NOBUF,                              /* no picture buffer 0x1000 */
    DPS_FORMAT,                             /* the picture not of format 0x302 */
    DPS_WIDTH,                              /* not 5184 pixels wide (or its row shorter than that) */
    DPS_ROWS,                               /* the band not inside the picture's rows, or rows out of 1..256 */
    DPS_ALLOC,                              /* the band not inside the buffer's allocation */
    DPS_BANK,                               /* the band across a bank of the CPU's window (0xd0000000), or no known range */
    DPS_WORKER,                             /* no worker task, or it has not answered a job given up */
    DPS_PENDING,                            /* a request of the DSP service has no answer yet (ours or the USB bench's) */
    DPS_STOPPED,                            /* the engine's deadline passed on a probe before: none until a restart */
    DPS_MAP,                                /* no window for the band */
    DPS_JOB,                                /* the job's stop (cancelled, or the step's wait ran out) during the sums */
    DPS_DRIVER,                             /* the DSP service refused the request (its code in the detail) */
    DPS_N
};

/* The driver's outcome of a request, as drv_dsp_res.outcome (opticsdrv.c checks the two lists are one) */
enum { DP_RUN_OK, DP_RUN_REJECTED, DP_RUN_LATE, DP_RUN_REFUSED, DP_RUN_GIVEN_UP };

/* The verdict of a posted probe */
enum { DPV_NONE, DPV_MATCH, DPV_MISMATCH, DPV_GIVEN_UP, DPV_LATE, DPV_REJECTED, DPV_REFUSED };

typedef struct {
    u32 a, b, n;                            /* the sum of the bytes, the sum of its running values, the vectors */
} dp_sums_t;

/* The picture's slot as the job has it */
typedef struct {
    u32 fmt, pitch, w, h;                   /* format; the row's length, width and height in pixels */
    u32 bus, alloc, len;                    /* the data's bus address; its allocation's start and length */
} dp_pic_t;

typedef struct {
    u32 stopped;                            /* 1 - the engine's deadline passed once: no probe until a restart */
} dp_state_t;

/* The band of rows [y, y + rows) of picture p (y DP_Y_MIDDLE - the middle): DPS_NONE with its first row in *y0, that
 * row's bus address in *bus and the bytes from it to the band's end in *span; else why not (nothing written). The band
 * must lie inside the allocation and in one bank of the CPU's window - the CPU reads it through one window */
static inline u32 dp_band(const dp_pic_t *p, u32 y, u32 rows, u32 *y0, u32 *bus, u32 *span)
{
    u32 step = 2 * p->pitch, at, sp;

    if (p->fmt != DP_FMT)
        return DPS_FORMAT;
    if (p->w != DP_WIDTH || p->pitch < p->w || (p->bus & 3))
        return DPS_WIDTH;
    if (!rows || rows > DP_ROWS_MAX || rows > p->h)
        return DPS_ROWS;
    if (y == DP_Y_MIDDLE)
        y = (p->h - rows) / 2;
    if (y > p->h - rows)
        return DPS_ROWS;
    if (y > 0x7fffffffu / step)
        return DPS_ALLOC;                   /* no overflow below: rows <= 256, step < 2^17 */
    at = y * step;
    sp = (rows - 1) * step + DP_ROW;
    if (!op_inside(p->bus, p->alloc, p->len, at) || !op_inside(p->bus + at, p->alloc, p->len, sp))
        return DPS_ALLOC;
    if (op_bus_kind(p->bus + at, sp) == OP_BUS_BAD)
        return DPS_BANK;
    *y0 = y;
    *bus = p->bus + at;
    *span = sp;
    return DPS_NONE;
}

/* The band of rows of the RAW r (fmt, pitch in pixels, w, h of the read rows, bus) as dp_band does it for a picture;
 * the allocation is taken as the rows the descriptor names (the RAW's buffer is not a slot of the job) */
static inline u32 dp_band_raw(const dp_pic_t *r, u32 y, u32 rows, u32 *y0, u32 *bus, u32 *span)
{
    u32 step, at, sp;

    if (r->fmt != DP_RAW_FMT)
        return DPS_FORMAT;
    if (!r->pitch || r->pitch % DP_RAW_PACK || r->pitch < r->w || r->pitch > 0xffff || (r->bus & 31))
        return DPS_WIDTH;
    step = r->pitch / DP_RAW_PACK * 16;
    if (!rows || rows > DP_ROWS_MAX || rows > r->h || !r->h || r->h > 0xffff)
        return DPS_ROWS;
    if (y == DP_Y_MIDDLE)
        y = (r->h - rows) / 2;
    if (y > r->h - rows)
        return DPS_ROWS;
    at = y * step;                          /* no overflow: h, pitch < 2^16 */
    sp = (rows - 1) * step + DP_ROW;
    if (at + sp > r->h * step)
        return DPS_ALLOC;                   /* the last row's read past the RAW's last row */
    if (op_bus_kind(r->bus + at, sp) != OP_BUS_WINDOW)
        return DPS_BANK;
    *y0 = y;
    *bus = r->bus + at;
    *span = sp;
    return DPS_NONE;
}

/* One row (DP_VECTORS vectors from row) added to the sums, each word read once; copy - the row's words written there
 * too (0 - none). A word's four bytes by two lanes of 16 bits: a vector's 8 words give at most 8 x 2 x 255 = 4080 a
 * lane. The sum of bytes does not depend on the CPU's order of bytes in a word */
static inline void dp_row(dp_sums_t *s, const volatile u32 *row, volatile u32 *copy)
{
    u32 v, k, w, x, a = s->a, b = s->b;

    for (v = 0; v < DP_VECTORS; v++) {
        for (x = 0, k = 0; k < DP_VEC / 4; k++) {
            w = *row++;
            if (copy)
                *copy++ = w;
            x += (w & 0x00ff00ffu) + (w >> 8 & 0x00ff00ffu);
        }
        a += (x & 0xffff) + (x >> 16);
        b += a;
    }
    s->a = a;
    s->b = b;
    s->n += DP_VECTORS;
}

/* The program's parameters: the band's first row, the step between rows in DRAM, rows - 1 (the CPU's order of bytes is
 * the image's: little-endian) */
static inline void dp_par(volatile u32 *p, u32 addr, u32 step, u32 rows)
{
    p[0] = addr;
    p[1] = step;
    p[2] = rows - 1;
}

/* Before the work: DPS_STOPPED, DPS_PENDING (pending: the DSP service has a request without an answer), or DPS_NONE */
static inline u32 dp_gate(const dp_state_t *st, int pending)
{
    if (st->stopped)
        return DPS_STOPPED;
    return pending ? DPS_PENDING : DPS_NONE;
}

/* After the request (its outcome DP_RUN_*, n words of res): the verdict; the engine's deadline stops the probe for
 * good. A run that ended matches only with the mark and all three sums the CPU's */
static inline u32 dp_judge(dp_state_t *st, u32 outcome, const u32 *res, u32 n, const dp_sums_t *cpu)
{
    switch (outcome) {
    case DP_RUN_OK:
        return n >= DP_RES_WORDS && res[0] == DP_MARK && res[1] == cpu->a && res[2] == cpu->b && res[3] == cpu->n ?
               DPV_MATCH : DPV_MISMATCH;
    case DP_RUN_REJECTED:
        return DPV_REJECTED;
    case DP_RUN_LATE:
        st->stopped = 1;
        return DPV_LATE;
    case DP_RUN_REFUSED:
        return DPV_REFUSED;
    }
    return DPV_GIVEN_UP;
}

#endif
