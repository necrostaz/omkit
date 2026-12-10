/* The film look's editor column (pictprof.c, drv_look_column): the list of item ids the picture mode screen's column
 * function takes, built from the bits of what is shown, in one fixed order. Plain C: the host test runs it as it is
 * (tests/host/test_lookcol.c).
 *
 * The order: the strip 111, the favourites item (LC_FAV), the look's item 5029, the Color + Level row (LC_FILTER), the
 * tone curve (LC_CURVE), the lens item (LC_LENS), the optics rows Bloom and Halation (LC_ROWS) and item 5374 last
 * (LC_GRAIN: the grain item, or Color/Vivid). Items not shown drop out, the others keep their order. The column function
 * takes any number of items (it allocates its arrays by the count; emulator: 9 items over two pages of five, the cursor
 * and the row memory 2148 right on both); nothing keeps an item's place: the cursor's memory is the item's id */
#ifndef LOOKCOL_H
#define LOOKCOL_H

#include "omk_types.h"

#define LC_CURVE 1u
#define LC_GRAIN 2u
#define LC_ROWS 4u
#define LC_LENS 8u
#define LC_FILTER 16u
#define LC_FAV 32u
#define LC_BITS 64u                         /* the bits' combinations */
#define LC_ITEMS 9                          /* items at most (all bits) */

#define LC_ID_STRIP 111                     /* MODE_COLORTONE: the picture mode strip */
#define LC_ID_FAV 5354                      /* the favourites item (an id no stock list has; its home index free) */
#define LC_ID_LOOK 5029                     /* the look's item: the native Color Creator item */
#define LC_ID_FILTER 5356                   /* the Color + Level row (as LC_ID_FAV) */
#define LC_ID_CURVE 5375
#define LC_ID_LENS 5358
#define LC_ID_BLOOM 5372
#define LC_ID_HALATION 5370
#define LC_ID_LAST 5374

/* out: {count, items...}, LC_ITEMS + 1 words at most. The count */
static inline u32 look_column_build(u32 bits, u32 *out)
{
    u32 n = 0;

    out[++n] = LC_ID_STRIP;
    if (bits & LC_FAV)
        out[++n] = LC_ID_FAV;
    out[++n] = LC_ID_LOOK;
    if (bits & LC_FILTER)
        out[++n] = LC_ID_FILTER;
    if (bits & LC_CURVE)
        out[++n] = LC_ID_CURVE;
    if (bits & LC_LENS)
        out[++n] = LC_ID_LENS;
    if (bits & LC_ROWS) {
        out[++n] = LC_ID_BLOOM;
        out[++n] = LC_ID_HALATION;
    }
    if (bits & LC_GRAIN)
        out[++n] = LC_ID_LAST;
    out[0] = n;
    return n;
}

#endif
