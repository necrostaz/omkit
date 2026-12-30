/* The virtual values of Live ND32 and ND64 (nddrv.c). The camera's settings never hold a step the stock firmware does not
 * know: for ND32 and ND64 they hold ND16, and the choice beside it says which of ours it stands for. Two settings, each
 * with its own choice, as the firmware keeps them apart: 1710 the ND number (ND16 = 4, ours 5 and 6) and 2228 the CP
 * button's mode (ND16 = 6, ours 7 and 8). Plain C, no firmware calls, also run by the host tests
 * (tests/host/test_ndvirt.c) */
#ifndef NDVIRT_H
#define NDVIRT_H

#include "omk_types.h"

#define NDV_NUMBER 4                        /* 1710: ND16 */
#define NDV_CP 6                            /* 2228: ND16 */

/* What a reader gets for `stored`: our choice while the setting holds ND16 (`base`), any other value as it is */
static inline u32 ndv_read(u32 stored, u32 base, u32 choice)
{
    return choice && stored == base ? choice : stored;
}

/* What to store for `value`, steps up to base + extra being ours: one of ours is ND16 with the choice set; any other
 * value (ND16 itself too) is stored as it is and turns the choice off */
static inline u32 ndv_write(u32 value, u32 base, u32 extra, u32 *choice)
{
    if (value > base && value <= base + extra) {
        *choice = value;
        return base;
    }
    *choice = 0;
    return value;
}

/* A choice from the store (a file on the card): itself when it is one of ours, else 0 */
static inline u32 ndv_valid(u32 choice, u32 base, u32 extra)
{
    return choice > base && choice <= base + extra ? choice : 0;
}

#endif
