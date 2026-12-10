/* The look's favourites row (pictprof.c ITEM_FAV, API 22) on the native Color/Vivid item's code, as the two-dial items of
 * dial2.h: the native code writes its cells (the cursor 2201 - the rear dial; the cell under the cursor 928 + k, or all
 * 12 at the "all" place - the front dial; all 12 at 0 - a long OK) and keeps what it wrote; the driver keeps the same
 * cells (dial2_t's shadow, what the native code reads back). Both dials step the slots as the presets' dials step the
 * presets: the next or the previous slot, round; from "-" (no slot shown) forward the first, back the last. A long OK
 * does nothing. INFO is the module's (add on the look's item, remove on the row); the driver predicts what the module will
 * answer from its last values, so the row and the hint change in the same frame. Plain C over the row's state, also run by
 * the host tests (tests/host/test_favstep.c); the caller holds the lock */
#ifndef FAVSTEP_H
#define FAVSTEP_H

#include "dial2.h"

/* The writes since the last step as a direction: 1 forward, -1 back, 0 none (nothing written, or a long OK). A cell's
 * change (the cursor's cell; all 12 at the "all" place: the first of them) - its sign, the same value again (written at
 * an end of -5..5) a step that way; the cursor's move - its sign on the native ring. All 12 written 0, not one step of
 * all from +-1 - the long OK */
static s32 fav_dial(volatile dial2_t *d)
{
    s32 s = 0;
    u32 wr = d->wr, k, zero = 1, pm1 = 1;

    if (!wr)
        return 0;
    d->wr = 0;
    for (k = 0; k < 12; k++) {
        zero &= d->sat[k] == 0;
        pm1 &= d->old_sat[k] == d->old_sat[0] && (d->old_sat[0] == 1 || d->old_sat[0] == -1);
    }
    if ((wr & D2_ALL) == D2_ALL && zero && !pm1)
        return 0;
    if (wr & D2_ALL) {
        for (k = 0; k < 12 && !(wr >> k & 1); k++)
            ;
        s = d->sat[k] - d->old_sat[k];
        if (!s)
            s = d->sat[k] >= 5 ? 1 : d->sat[k] <= -5 ? -1 : 0;
    } else {
        s = d2_ring_step(d->old_cursor, d->cursor);
    }
    return s > 0 ? 1 : s < 0 ? -1 : 0;
}

/* The slot after a step s (1 forward, -1 back) from shown (1..count; 0 - "-") of count slots; 0 - none */
static u32 fav_next(u32 shown, u32 count, s32 s)
{
    if (!count)
        return 0;
    if (!s)
        return shown <= count ? shown : 0;
    if (!shown || shown > count)
        return s > 0 ? 1 : count;
    return s > 0 ? shown % count + 1 : (shown + count - 2) % count + 1;
}

/* The row's state as the driver shows it: the slots, how many the user may fill, the slot equal to the look's state now
 * (0 - none), the slot the row shows (0 - "-") */
typedef struct {
    u32 count, max, match, shown;
} fav_state;

#define FAV_HINT_NONE 0
#define FAV_HINT_ADD 1
#define FAV_HINT_REMOVE 2
#define FAV_HINT_FULL 3
#define FAV_HINT_ALREADY 4

/* The hint in place of "Reset OK Hold": on the look's item Full, Already or Add; on the row Remove while it shows a slot */
static u32 fav_hint(const fav_state *f, u32 on_row)
{
    if (on_row)
        return f->shown && f->shown <= f->count ? FAV_HINT_REMOVE : FAV_HINT_NONE;
    return f->count >= f->max ? FAV_HINT_FULL : f->match ? FAV_HINT_ALREADY : FAV_HINT_ADD;
}

#define FAV_EVENT 1u                        /* fav_info: an event for the module (*value its value) */
#define FAV_COLUMN 2u                       /* ... the row comes into the column or leaves it */

/* INFO on the look's item (on_row 0: add the look's state; the module is told even when full or already, it logs it) or
 * on the row (remove the slot shown): f as the module will have it. FAV_* bits */
static u32 fav_info(fav_state *f, u32 on_row, u32 *value)
{
    u32 s = f->shown;

    if (!on_row) {
        *value = 0;
        if (f->count >= f->max || f->match)
            return FAV_EVENT;
        f->count++;
        f->match = f->count;
        return FAV_EVENT | (f->count == 1 ? FAV_COLUMN : 0);
    }
    if (!s || s > f->count)
        return 0;
    *value = s;
    f->count--;
    f->match = f->match == s ? 0 : f->match > s ? f->match - 1 : f->match;
    f->shown = 0;
    return FAV_EVENT | (!f->count ? FAV_COLUMN : 0);
}

#endif
