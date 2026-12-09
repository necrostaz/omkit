/* The look's grain mask: the weight of the grain by the picture's Y after the look's tone, 0..1023. grain.c gives the
 * curve to the ISP driver (the mask route's table) and its nodes to the lens's grain program (the tables' section
 * LC_TAB_GMASK, lenstab.h). Plain C: the host test makes the program's table from the very same curve. The includer
 * defines u16 and u32.
 *   GM_FLAT - 1023 everywhere;
 *   GM_STEP - 0 below Y 128, 1023 from it (a test of the mask);
 *   GM_FILM - the film archive's grain by tone: 0.47, 0.90, 1.03, 0.94, 0.56 of the mid-tones' at the middles 25, 75,
 *             .., 225 of the bands of 50 codes, constant outside them, linear between them (the integer division rounds
 *             to zero), at most 1023. */
#ifndef OMK_GMASK_H
#define OMK_GMASK_H

enum { GM_FLAT, GM_STEP, GM_FILM };

#define GM_MAX 1023
#define GM_NODES 33                         /* the program's nodes: Y 0, 8, .. 248 and 255 */
#define GM_BAND 50                          /* the archive's bands: Y 0-50, 50-100, ..; their middles 25, 75, .. */

static inline u32 gm_weight(u32 kind, u32 y)
{
    static const u16 film[5] = {481, 921, 1054, 962, 573};    /* x 1023: 0.47, 0.90, 1.03, 0.94, 0.56 */
    u32 x, k;
    int v;

    if (kind == GM_FLAT)
        return GM_MAX;
    if (kind == GM_STEP)
        return y < 128 ? 0 : GM_MAX;
    x = y < GM_BAND / 2 ? 0 : y > GM_BAND / 2 + 4 * GM_BAND ? 4 * GM_BAND : y - GM_BAND / 2;
    k = x / GM_BAND;
    v = k < 4 ? film[k] + ((int)film[k + 1] - (int)film[k]) * (int)(x - k * GM_BAND) / GM_BAND : film[4];
    return v > GM_MAX ? GM_MAX : (u32)v;
}

/* The curve at Y 0..255 into w */
static inline void gm_curve(u32 kind, u16 *w)
{
    u32 y;

    for (y = 0; y < 256; y++)
        w[y] = (u16)gm_weight(kind, y);
}

/* The program's nodes: w(min(8i, 255)), i = 0..32 */
static inline void gm_nodes(u32 kind, u16 *n)
{
    u32 i;

    for (i = 0; i < GM_NODES; i++)
        n[i] = (u16)gm_weight(kind, 8 * i < 255 ? 8 * i : 255);
}

#endif
