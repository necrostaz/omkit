/* The phase `raw`'s settings both build kinds take (core/fxphase.c): its programs of the image engine on the card
 * (OMKIT\DSP), the engine's wait, the copy's white and black, the stills' route, the stages and the lens's. A release
 * build runs the effects with these alone; a debug build starts from the same and lets its [debug] fx_* keys change them
 * (the numbers a camera's probe takes with a debug build are a release build's numbers). Bloom's numbers are omk_fxbh.h's
 * FXBH_BLOOM_V3 (the scale v3), Halation's omk_fxh2.h's FXH2_DEFAULT (Halation II). */
#ifndef OMK_FXSET_H
#define OMK_FXSET_H

/* The programs (OMKIT\DSP\<file>): the bytes of their parameters and result, the result's first word (its magic) and,
 * for those that work in bands, the rows a request */
#define FXC_FILE "FXC.DSP"                  /* the copy, rows of a step from a source to a destination */
#define FXC_PAR 16                          /* the source, the destination, the row step, rows - 1 */
#define FXC_RES 16                          /* the magic, rows done, two sums */
#define FXC_MAGIC 0x46584301u
#define FXC_LINES 1956                      /* rows a request: two for the frame (the PC's upper estimate 10.2 us a row:
                                               20 ms a request, the engine's deadline 100 ms, a job of ours <= 45 ms) */
#define FXK_FILE "FXK.DSP"                  /* the sums of the 4 x 4 cells per colour (the source) */
#define FXK_PAR 20
#define FXK_RES 24
#define FXK_MAGIC 0x46584b01u
#define FXK_LINES 486                       /* rows of cells a request: two for the area (upper 23.9 us a row: 12 ms) */
#define FXM_FILE "FXM.DSP"                  /* the mix: RAW + the enlarged M - M0, clipped (44 bytes in, 16 out) */
#define FXM_PAR 44
#define FXM_RES 16
#define FXM_MAGIC 0x46584d01u
#define FXM_LINES 486                       /* rows of cells a request (upper 25.4 ms, next to the live view 37.1) */
#define FXD_FILE "FXD.DSP"                  /* the layers' source and its grid */
#define FXD_PAR 136
#define FXD_MAGIC 0x46584401u
#define FXG_FILE "FXG.DSP"                  /* the gaussian on a grid */
#define FXG_PAR 104
#define FXG_MAGIC 0x46584701u
#define FXU_FILE "FXU.DSP"                  /* the grid enlarged x4 and added */
#define FXU_PAR 116
#define FXU_MAGIC 0x46585501u
#define FXP_FILE "FXP.DSP"                  /* Halation II's per-cell work on D: the weight, the layer (omk_fxh2.h) */
#define FXP_MAGIC 0x46585001u
#define FXSET_RES_LAYER 8                   /* the layers' and the lens's levels' result: the magic and one word */
#define FXW_FILE "FXW.DSP"                  /* the lens's layer: the light kept, the halo's sources (omk_fxlens.h) */
#define FXW_MAGIC 0x46585701u
#define FXH_FILE "FXH.DSP"                  /* the lens's kernel: the planes with the lateral colour */
#define FXH_MAGIC 0x46584801u
#define FXL_FILE "FXL.DSP"                  /* ... the softness, the light kept, the copy's rows */
#define FXL_MAGIC 0x46584c01u
#define FXGM_FILE "FXGM.DSP"                /* the lens's level on M: the gaussian on a plane of M */
#define FXGM_MAGIC 0x46584702u
#define FXA_FILE "FXA.DSP"                  /* ... M = Mk + the halo taken down from its scale */
#define FXA_MAGIC 0x46584101u
#define FXO_FILE "FXO.DSP"                  /* ... a ring on M: the taps around a circle, in place on a plane of M */
#define FXO_MAGIC 0x46584f01u
#define FXB_FILE "FXB.DSP"                  /* ... a record without a kernel: the area's rows black, the RAW outside */
#define FXB_MAGIC 0x46584201u
#define FXB_LINES 1944                      /* rows a request: two for the area */
#define FXLENS_RES 16                       /* the lens's kernel's and layer's result */

/* The settings */
#define FXSET_WAIT_MS 300                   /* our wait for an answer of the engine: its own deadline is 100 ms */
#define FXSET_WHITE 4095                    /* the copy's white: the sensor's 12 bits */
#define FXSET_BLACK_AUTO 1                  /* the black: the frame's own per channel (the RAW's descriptor), 256 when it
                                               is not plausible (omk_drv.h DRV_FXR_BLACK_AUTO) */
#define FXSET_PLAIN 1                       /* the stills of the look without grain take the plain route with the phase
                                               (no mask's development) */
#define FXSET_SWAP 1                        /* the development's input swapped to the copy */
#define FXSET_LENS 1                        /* the lens on the mosaic: both its stages (the kernel and its layer), when
                                               the card has its tables (OMKIT\LENS) and programs */

#endif
