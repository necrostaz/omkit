/* FILMLOOK: the user's edits of a preset (the look's editors, API 16) applied to its ISPB block. Integer arithmetic only:
 * the same steps are repeated by the computer's model, so what the model shows is what the camera gets */
#ifndef FILMLOOK_EDITS_H
#define FILMLOOK_EDITS_H

#include "omk_api.h"
#include "omk_ispb.h"

#define ISPB_SIZE OMK_ISPB_SIZE
#define EDITS_FORMAT 5                      /* 5: the filter is the equal-rows one (filter, level of a black-and-white
                                               preset; FILMLOOK 1.15); 4: with the lens (API 21), its filter taken as none;
                                               3: with the optics rows' strengths, taken with no
                                               lens edit; 2: with the grain (FILMLOOK 1.5), taken with the optics rows at 0;
                                               1: Color/Vivid a shift from the preset's saturation (1.3), taken with the
                                               grain Off; 0 - its replacement (1.2), not taken */
#define GRAIN_FILE 13                       /* a grain container's 8.3 file name with its terminator */
#define LENS_TYPE 12                        /* a lens type's name with its terminator, as kept (core's are shorter) */

typedef struct {
    signed char tone[3];                    /* shadows, middle, highlights: -7..7, 0 - the preset's curve */
    signed char vivid[12];                  /* a sector's saturation shift from the preset's, -5..5 (0.05 a step) */
    u8 filter, level;                       /* the black-and-white filter 1..8 (Ye, Or, R, G, GY, M, B, C) and its level
                                               1..3 in front of the film (equal rows); filter 0 - none */
    u8 format;                              /* EDITS_FORMAT: what the values mean (the store keeps them) */
    u16 vivid_set;                          /* bit i: sector i is shifted (vivid[i] not 0) */
    /* format 2 */
    u8 grain;                               /* the grain's strength: 0 Off, 1 Low, 2 Med, 3 High */
    char tile[GRAIN_FILE];                  /* the grain tile's container file; "" - the module's default tile */
    /* format 3 (in the two bytes a format 2 record kept as padding: the record's size is the same) */
    u8 optics[OMK_OPTICS_ROWS];             /* the optics rows' strengths 0..OMK_OPTICS_MAX: Bloom, Halation; 0 - off */
    /* format 4: the lens item (API 21). Not edited ("" ): the module's default lens (lens_default); edited: the type by
     * its name (core's lens_list; a type core does not have now - no lens) and its variant, 0 Off */
    char lens[LENS_TYPE];
    u8 lens_v;                              /* 0 Off, 1..OMK_LENS_VARIANTS */
} edits_t;
#define EDITS_V1_SIZE 20                    /* sizeof(edits_t) of format 1: the fields up to vivid_set */

#define EDITS_FILTER_NONE 0                 /* edits_apply, edits_filter_row: no filter asked */
#define EDITS_FILTER_ON 1                   /* the filter's equal rows written */
#define EDITS_FILTER_COLOUR 2               /* not applied: a colour preset */
#define EDITS_FILTER_RANGE 3                /* not applied: a number of the preset's matrix beyond EDITS_P_MAX */
#define EDITS_P_MAX 1024                    /* |P| of the preset's matrix the filter takes (8.0; the presets' are <= 147) */

/* The edits into a copy of the preset's ISPB block. EDITS_FILTER_*: what became of the filter */
int edits_apply(u8 *ispb, const edits_t *e);
/* The filter's one row of weights (Q7, summing to 128) for the block's matrix: EDITS_FILTER_ON, or EDITS_FILTER_NONE (no
 * such filter or level), EDITS_FILTER_RANGE; short_by (may be 0): what the floors left short of 128 */
int edits_filter_row(const u8 *ispb, u32 filter, u32 level, s16 *row, s32 *short_by);
/* The camera's filter matrix (Q8), rows brought back to 256 on the diagonal; filter 1..8, level 1..3 */
void edits_filter_q8(u32 filter, u32 level, s32 *fq);
/* What the editors show: the values (Color/Vivid: the shifts, 0 at the start), the curve of the edited block, the
 * vertices of the preset's sectors and their own saturation. groups: OMK_EDIT_* bits shown; the vertices' colours
 * (vivid_rgb) only with Color/Vivid among them, 0 otherwise */
void edits_show(const u8 *base, const u8 *work, const edits_t *e, u32 groups, omk_look_edits *out);
/* 1 - a black-and-white block (the preset with its edits): omk_ispb_mono, the one rule */
int edits_mono(const u8 *ispb);
/* OMK_EDIT_* bits of the groups the user changed */
u32 edits_changed(const edits_t *e);
/* A group back to the preset (OMK_EDIT_*); OMK_EDIT_GROUPS - all */
void edits_reset(edits_t *e, u32 group);
/* The record's canonical bytes: the names' bytes after their terminators and the padding after the last field zero. Two
 * equal states are then equal bytes (the favourites compare and hash the bytes) - a name once longer leaves no tail */
void edits_canon(edits_t *e);
/* One change from an editor (OMK_EDIT_EVENT): 1 applied, 0 nothing to do (out of range, the same value) */
int edits_event(edits_t *e, u32 arg);

#endif
