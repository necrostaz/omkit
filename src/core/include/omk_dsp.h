/* The DSP service of core (core/dsp.c, both builds): images of our programs for the image engine (.DSP)
 * and the service's start and power steps. The driver's part - the post, the wait, the engine's harness - is
 * drv_dsp_* (omk_drv.h).
 *
 * A .DSP image (little-endian; the PC tools build it): a head of 64 bytes, then the program's words in rows of 64 bytes
 * (a word of 40 bytes and 24 zeros, as the engine reads a program), then the program's constants padded with zeros to
 * 64. Read into a block at a 64-byte boundary, the rows go to the engine as they are (block + 64). The CRC-32 is the
 * whole file's with zero in its field. */
#ifndef OMK_DSP_H
#define OMK_DSP_H

#include "omk_types.h"

#define DSP_IMG_MAGIC 0x444b4d4fu           /* "OMKD" */
#define DSP_IMG_FORMAT 1
#define DSP_IMG_HEAD 64
#define DSP_IMG_ROW 64
#define DSP_IMG_WORD 40
#define DSP_IMG_WORDS_MAX 8192
#define DSP_IMG_WIN_WRITE 0x1700u           /* parameters and constants: the part of the engine's local memory the
                                               service's setter writes (the firmware's own set-ups write up to +0x16f0) */
#define DSP_IMG_WIN_READ 0x2000u            /* the result: read back from the local memory, 8 KB */
#define DSP_IMG_RESULT_MAX 256u
#define DSP_IMG_LOAD_MAX 0x10000u           /* the largest image core loads (the stock programs are larger, ours need not be) */
#define DSP_IMG_PROBE_MAX 0x20000u          /* dsp_prog_load: the largest it loads (the lens on the mosaic's programs) */

/* The head as in the file */
typedef struct {
    u32 magic;
    u16 format, head;
    u32 words;
    u16 row, word;
    u16 param_bytes, param_local;
    u16 const_bytes, const_local;
    u16 result_bytes, result_local;
    u32 est_us;                             /* the tools' upper estimate of the run, us; 0xffffffff - none */
    u32 flags;                              /* DSP_IMG_LINTED, DSP_IMG_PROBE */
    u32 crc;
    char name[16];
    u16 lint, deadline_ms;
    u32 reserved;
} dsp_img_head;

enum { DSP_IMG_LINTED = 1, DSP_IMG_PROBE = 2 };

typedef char dsp_img_head_is_64[sizeof(dsp_img_head) == DSP_IMG_HEAD ? 1 : -1];

/* An image checked by dsp_image_parse: where its parts are and what the setter does with them */
typedef struct {
    dsp_img_head h;                         /* a copy of the head */
    const u8 *rows;                         /* the program: words rows of 64 bytes */
    const u8 *consts;                       /* the constants (h.const_bytes), 0 - none */
    u32 size;                               /* the file's bytes */
} dsp_image;

enum {
    DSP_IMG_OK = 0,
    DSP_IMG_SHORT,                          /* shorter than the head, or not the size the head says */
    DSP_IMG_MAGIC_BAD,                      /* not an image, or another format */
    DSP_IMG_SHAPE,                          /* head, row or word sizes, or the number of words */
    DSP_IMG_CRC,
    DSP_IMG_ROW_TAIL,                       /* a row's bytes 40..63 are not zero */
    DSP_IMG_LAYOUT                          /* parameters, constants or result out of the local memory, overlapping or
                                               not in words */
};

/* Check an image in memory, b at a 64-byte boundary (the rows then are too): DSP_IMG_OK and *im, or a DSP_IMG_* code */
int dsp_image_parse(const u8 *b, u32 len, dsp_image *im);
const char *dsp_image_error(int e);

/* Both builds (the lens effects of the optics layer, core/lens.c). Read an image from the card into a block of the arena
 * (64-aligned, uncached) and check it: 0 and *im, *block (to mem_free when no request of it is pending), or <0 (the
 * reason in the log). Core task only */
int dsp_image_load(const char *path, dsp_image *im, void **block);
void dsp_start(void);                       /* core task, at start: the driver's mailbox, event and safe program */
int dsp_ready(void);                        /* 1 - started */
void dsp_power(u32 state);                  /* core task, at a sleep or the power-off: the stock setter back */
/* A block for the engine's parameters or data: 64-aligned at both ends, uncached, of the service's owner
 * "dsp"; 0 - no memory. Core task only */
void *dsp_block(u32 size);
void *dsp_block_spare(u32 size);             /* the same, spare memory first (MEM_SPARE: the owner watches mem_spare_block) */

/* A program kept for good (the phase `raw`'s, core/fxphase.c; a debug build's optics probe, [optics] dsp_probe): the image
 * OMKIT\DSP\<name> (one longer than DSP_IMG_LOAD_MAX up to DSP_IMG_PROBE_MAX in a block of its size: its head is read
 * once), which must take par_bytes of parameters and give at least res_bytes of result, and the blocks of its parameters
 * and (copy_bytes > 0) of a copy - loaded at start and kept for good: a request given up may still read them. 0 and *p,
 * or <0 (the reason in the log): -2 the service not started, -8 the image's parameters or result not the ones wanted,
 * -10 no memory; the image's load's codes as they are. Core task only */
typedef struct {
    u32 prog, cst, cst_bytes, cst_local;    /* the program's rows and constants */
    u32 par, par_local, res_local;          /* the parameters' block (64-aligned) and their place in the window; the result's */
    u32 copy;                               /* the copy's block, 0 - none */
} dsp_prog_blocks;
int dsp_prog_load(const char *name, u32 par_bytes, u32 res_bytes, u32 copy_bytes, dsp_prog_blocks *p);

#ifdef OMK_DEBUG

/* The debug bench (DBG_DSP over USB, and an emulator build's probe): one request of an image with parameters from the
 * computer and a data buffer in the arena, as a driver's test bench of a DMA engine does it.
 * - The parameters are the image's param_bytes exactly; the setter copies them into the window at param_local.
 * - The buffer (64-aligned at both ends, uncached, as every block of the arena) is filled before the post: with a byte,
 *   or with the pattern dsp_pattern(i, seed), which the computer computes too. Its address is added to the parameter
 *   words named by reloc (bit i - word i): a relocation, so the computer gives offsets in the buffer and the program
 *   finds the buffer whatever block the arena gives; an offset may also change the address's form (+0x80000000 turns
 *   0xa... into 0x2...), which is how the bench asks which form the engine takes.
 * - The image, the parameters and the buffer stay after the answer, the buffer for the computer to read (GET MEM), until
 *   the next probe; while a request has no answer (one given up) they stay, and no new probe is posted.
 * Codes: 0 posted (o has the outcome; x where the blocks are), -7 a request pending, -8 the parameters (not the image's
 * size, given to the safe program, a relocated word past them), -9 the buffer (its size, fill or seed, a relocation
 * without one, one for the safe program), -10 no memory; the image's load's (dsp_image_load) and the driver's
 * (drv_dsp_run) codes as they are. Core task only */
struct drv_dsp_res_s;                       /* drv_dsp_res (omk_drv.h) */
#define DSP_BUF_MAX 0x40000u                /* the buffer: at most 256 KB */
#define DSP_BUF_ALIGN 64                    /* its size: whole lines of 64 bytes (MEM_LINES) */
#define DSP_PAR_MAX DSP_IMG_WIN_WRITE       /* the parameters: at most what the setter writes into the window */
enum { DSP_FILL_BYTE, DSP_FILL_PATTERN };
typedef struct {
    const char *path;                       /* the image's full path on the card; 0 - the safe program */
    const u8 *par;                          /* the parameters, par_len bytes (0 - none) */
    u32 par_len;
    u32 buf_bytes;                          /* the buffer: 0 - none */
    u32 fill, seed;                         /* DSP_FILL_*; the byte or the pattern's seed, 0..255 */
    u32 reloc;                              /* the parameter words the buffer's address is added to */
    u32 slot, wait_ms, reset;               /* as drv_dsp_req */
    u32 probe;                              /* the probe's number in the log (the crumb before the post) */
} dsp_bench_req;
typedef struct {
    u8 *buf;                                /* the buffer kept (0 - none) */
    u32 buf_bytes;
    u8 *par;                                /* the parameters' block, relocated (0 - none) */
    u32 par_bytes;
} dsp_bench_out;
u8 dsp_pattern(u32 i, u32 seed);            /* byte i of the pattern: (i & 0xff) ^ ((i >> 8) * 0x9d & 0xff) ^ (seed * 0x5b & 0xff) */
int dsp_relocate(u8 *par, u32 len, u32 reloc, u32 base);   /* 0, or -1 (a word past len, len not in words): nothing changed */
int dsp_bench(const dsp_bench_req *b, struct drv_dsp_res_s *o, dsp_bench_out *x);
#endif

#endif
