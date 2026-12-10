/* A picture profile's shot (E148 1.100; pictprof.c, drv_take_filter): the fields of the shooting parameter reader's S
 * (the reader 0x602c8139, its block of picture mode settings) that make a Natural shot the profile's. Plain C over S's
 * bytes, also run by the host tests (tests/host/test_profshot.c) */
#ifndef PROFSHOT_H
#define PROFSHOT_H

#include "omk_types.h"

/* S fields (firmware code; the copy S -> D 0x6041eaae and the builder D -> B 0x6038aac0 pass them on unchanged) */
#define S_SHARP 28694                       /* u16: B+1795 */
#define S_CONTRAST 28700                    /* u16: B+1796 */
#define S_GRADATION 28702                   /* u16: B+1797; setting 105 as stored: -1 Low Key, 0 Normal, 1 High Key */
#define S_EFFECT 28705                      /* u8 */
#define S_SATURATION 28732                  /* u16 */
#define S_MODE 28735                        /* u8: 11 colour profile, 12 mono profile */
#define S_FILTER 28736                      /* u8 */
#define S_TONING 28737                      /* u8 */
#define S_SAT12 28740                       /* u16 x 12 */
#define S_NUMBER 28765                      /* u8 */
#define S_LEVEL 28766                       /* u8 */
#define S_GRAIN 28767                       /* u8 */
#define S_SHADING 28768                     /* u8; for colour profiles the firmware drops it (decision R9) */
#define S_TONE_L 29469                      /* u8 */
#define S_TONE_H 29470
#define S_TONE_M 29471
#define S_ART_BKT 29496                     /* u8: the reader marks an ART bracketing frame */

/* The profile's gradation: Normal, the factory value of setting 105 (its descriptor's default). The tone choice
 * 0x603e7f72 tests the gradation before the mode code and the contrast: 1 (High Key) takes the fixed curve 0x60541d42,
 * -1 (Low Key) 0x60541f42 and 2 (Auto) Natural's own, whatever the contrast (firmware code; the emulator calls the choice:
 * one curve for contrast -2, 0 and +2 at 1, three at 0). With Normal the contrast chooses the curve as in Natural: codes
 * 11 and 12 are in none of that choice's tables, so they take Natural's class. The live view trampoline (thunks.s,
 * LVA_COPY) writes the same value into its context (A+754) */
#define GRADATION_NORMAL 0

/* A profile's values, as the core task reads them from the cells of the active set */
typedef struct {
    u16 contrast, sharp, sat[12];
    u8 tone_h, tone_m, tone_l, filter, toning, level, grain, shading;
} prof_block;

static void put16(u8 *s, u32 off, u32 v)
{
    s[off] = v;                             /* little endian, may be unaligned */
    s[off + 1] = v >> 8;
}

/* S of a Natural shot -> the shot of profile number n (1..3), mono or colour, with the values b */
static void shot_fields(u8 *s, const prof_block *b, u32 mono, u32 n)
{
    u32 i;

    s[S_MODE] = mono ? 12 : 11;
    s[S_NUMBER] = n;
    put16(s, S_CONTRAST, b->contrast);
    put16(s, S_SHARP, b->sharp);
    put16(s, S_SATURATION, 0);
    put16(s, S_GRADATION, GRADATION_NORMAL);
    s[S_EFFECT] = 0;
    for (i = 0; i < 12; i++)
        put16(s, S_SAT12 + 2 * i, b->sat[i]);
    s[S_TONE_H] = b->tone_h;
    s[S_TONE_M] = b->tone_m;
    s[S_TONE_L] = b->tone_l;
    s[S_FILTER] = b->filter;
    s[S_TONING] = b->toning;
    s[S_LEVEL] = b->level;
    s[S_GRAIN] = b->grain;
    s[S_SHADING] = b->shading;
}

#endif
