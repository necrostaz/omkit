/* The DSP service of core (core/dsp.c, a debug build alone for now): images of our programs for the image engine (.DSP)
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

#ifdef OMK_DEBUG
/* Read an image from the card into a block of the arena (64-aligned, uncached) and check it: 0 and *im, *block (to
 * mem_free when no request of it is pending), or <0 (the reason in the log). Core task only */
int dsp_image_load(const char *path, dsp_image *im, void **block);
void dsp_start(void);                       /* core task, at start: the driver's mailbox, event and safe program */
int dsp_ready(void);                        /* 1 - started */
void dsp_power(u32 state);                  /* core task, at a sleep or the power-off: the stock setter back */
#else
#define dsp_start() ((void)0)
#define dsp_ready() 0
#define dsp_power(s) ((void)(s))
#endif

#endif
