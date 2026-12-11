/* The Color + Level row of a black-and-white preset (pictprof.c ITEM_FILTER, API 22) on the native Color/Level code: the
 * rear dial moves the native cursor 2201 round its 13 places - the filter's next place on the driver's ring of 9; the front
 * dial writes the cell under the cursor 928 + k (all 12 at the "all" place) - a step of the level 1..3; a long OK writes 0
 * into all 12 - no filter. As the camera's own Color/Level: the level only with a filter; a filter after "none" starts at
 * the middle level. Plain C over the row's values, also run by the host tests (tests/host/test_filtrow.c); the caller holds
 * the lock */
#ifndef FILTROW_H
#define FILTROW_H

#include "omk_types.h"

#define FILTERS 9

/* Filter value (0 none, 1 Ye, 2 Or, 3 R, 4 G, 5 GY, 6 M, 7 B, 8 C) by its place on the ring (editor.c draws them so) */
static const u8 filter_at[FILTERS] = {0, 1, 2, 3, 6, 7, 8, 4, 5};

/* The ring's place of filter f (an unknown value: "none") */
static u32 filter_place(u32 f)
{
    u32 i;

    for (i = 0; i < FILTERS && filter_at[i] != f; i++)
        ;
    return i < FILTERS ? i : 0;
}

/* A rear dial's step d (the native cursor's, -12..12) from *place: the new place and its filter */
static u32 filter_step(u32 *place, s32 d)
{
    *place = (*place + (u32)(d % FILTERS + FILTERS)) % FILTERS;
    return filter_at[*place];
}

/* The level that goes with filter f after level: "none" keeps the middle level (2) for the next filter, as the module
 * stores it (review B4: the driver kept 3 while the module had 0, so the frame and the row disagreed after "none"); a
 * filter keeps the level it has, or the middle one */
static u32 filter_level(u32 f, u32 level)
{
    return !f || level < 1 || level > 3 ? 2 : level;
}

/* A front dial's step from the cell's value before (old) and after (now) the native write: the change's sign; the same
 * value again at an end of -5..5 is a push against it - a step that way (dial2.h's rule: each place of the cursor has its
 * own cell, the level one for all, so a cell at its end must not swallow the steps) */
static s32 filter_dial(s32 now, s32 old)
{
    s32 d = now - old;

    if (!d)
        d = now >= 5 ? 1 : now <= -5 ? -1 : 0;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

/* The level after a front dial's step d with filter f: 1..3, or level as it is without a filter */
static u32 filter_level_step(u32 f, u32 level, s32 d)
{
    s32 v = (s32)filter_level(f, level) + d;

    if (!f)
        return level;
    return v < 1 ? 1 : v > 3 ? 3 : (u32)v;
}

#endif
