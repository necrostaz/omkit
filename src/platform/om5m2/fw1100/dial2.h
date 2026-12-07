/* An item of two dials on the native Color/Vivid item's code (E148 1.100; pictprof.c, the grain item and the lens item):
 * the native code steps its own cells - the cursor 2201 (a ring of 13 places: 0 "all", then the saturation cells 928..939;
 * the rear dial), the cell under the cursor 928 + k or all 12 at the "all" place (the front dial; -5..5, the same value
 * written again at an end), 2197 (INFO: one cell or all) - and keeps what it wrote. The driver keeps those cells (the
 * shadow, what the native code reads back) and turns the writes into steps: a cell's change - a step of the front dial's
 * choice (the tile, the lens type: the next or the previous one, wrapping), the cursor's move - a step of the rear dial's
 * value (the strength, the variant) within 0..max, all 12 written 0 (a long OK) - the value 0. Plain C over the item's
 * state, also run by the host tests (tests/host/test_dial2.c); the caller holds the lock */
#ifndef DIAL2_H
#define DIAL2_H

#include "omk_types.h"

#define D2_CURSOR 2201                      /* the native cursor: 928 + k, 0 - the "all" place */
#define D2_ONE 2197                         /* INFO: 1 one cell, 0 all */
#define D2_SAT 928                          /* the 12 saturation cells 928..939 */
#define D2_ALL 0xfff                        /* wr: the 12 cells */
#define D2_WR_CURSOR (1u << 12)             /* wr: the cursor */

typedef struct {
    u32 names, count;                       /* the choices' names (arena, LOOK_NAME bytes each), how many; 0 - no item */
    u32 known, stale;                       /* the module's values came for the entry shown; a dial chose another entry */
    s32 a;                                  /* the view: the front dial's choice (-1 none), the rear dial's value */
    u32 b;
    u32 cursor, one;                        /* the shadow: 2201 and 2197 as the native code wrote them last */
    s32 sat[12];                            /* ... 928..939 */
    u32 old_cursor;                         /* ... before the writes since the last commit */
    s32 old_sat[12];
    u32 wr, hold;                           /* written since the last commit (D2_ALL bits, D2_WR_CURSOR); the view's last
                                               step (drv_ticks | 1), 0 - none */
} dial2_t;

/* The native cursor's place: 0 "all", k + 1 for the cell 928 + k */
static u32 d2_place(u32 cell)
{
    return cell >= D2_SAT && cell < D2_SAT + 12 ? cell - D2_SAT + 1 : 0;
}

/* The step between two places of the native cursor's ring of 13, -6..6 */
static s32 d2_ring_step(u32 from, u32 to)
{
    s32 d = ((s32)d2_place(to) - (s32)d2_place(from) + 13) % 13;

    return d > 6 ? d - 13 : d;
}

/* The native code's cells as it will read them on the item: one cell, the cursor on the first, all 12 at 0 (a value
 * needs at most max steps of the 5 each way; the same value again at an end is a step that way all the same) */
static void d2_cells_reset(volatile dial2_t *d)
{
    u32 k;

    d->one = 1;
    d->cursor = D2_SAT;
    for (k = 0; k < 12; k++)
        d->sat[k] = 0;
    d->wr = 0;
}

/* A write of the native code on the item (kind 0): 1 - one of its cells (kept), 0 - not one */
static int d2_write(volatile dial2_t *d, u32 id, s32 value)
{
    u32 k;

    if (id == D2_ONE) {
        d->one = (u32)value;
        return 1;
    }
    if (id != D2_CURSOR && (id < D2_SAT || id >= D2_SAT + 12))
        return 0;
    if (!d->wr) {
        d->old_cursor = d->cursor;
        for (k = 0; k < 12; k++)
            d->old_sat[k] = d->sat[k];
    }
    if (id == D2_CURSOR) {
        d->cursor = (u32)value;
        d->wr |= D2_WR_CURSOR;
    } else {
        d->sat[id - D2_SAT] = value;
        d->wr |= 1u << (id - D2_SAT);
    }
    return 1;
}

/* The writes since the last commit into the view (a, b): up to two changes as index (0 a, 1 b) and value pairs in idx[],
 * val[]; how many. All 12 cells written 0, not one step of all from +-1 - the long OK: b 0. A cell (the cursor's; all 12
 * at the "all" place or by INFO: the first of them) - a step of a by its change (up: the next, the way the dials step the
 * presets; none chosen yet: the first or the last), the same value again (written at an end of -5..5) a step that way.
 * The cursor - a step of b by the places of the native ring (one place on: +1) within 0..max */
static u32 d2_commit(volatile dial2_t *d, u32 max, u32 *idx, s32 *val)
{
    s32 s, v;
    u32 n = 0, wr = d->wr, k, zero = 1, pm1 = 1;

    if (!wr)
        return 0;
    d->wr = 0;
    for (k = 0; k < 12; k++) {
        zero &= d->sat[k] == 0;
        pm1 &= d->old_sat[k] == d->old_sat[0] && (d->old_sat[0] == 1 || d->old_sat[0] == -1);
    }
    if ((wr & D2_ALL) == D2_ALL && zero && !pm1) {
        if (d->b) {
            d->b = 0;
            idx[n] = 1;
            val[n++] = 0;
        }
        return n;
    }
    if (wr & D2_ALL) {
        for (k = 0; k < 12 && !(wr >> k & 1); k++)
            ;
        s = d->sat[k] - d->old_sat[k];
        if (!s)
            s = d->sat[k] >= 5 ? 1 : d->sat[k] <= -5 ? -1 : 0;
        s = s > 0 ? 1 : s < 0 ? -1 : 0;
        if (s && d->count) {
            v = d->a < 0 ? (s > 0 ? 0 : (s32)d->count - 1) : (d->a + s + (s32)d->count) % (s32)d->count;
            if (v != d->a) {
                d->a = v;
                idx[n] = 0;
                val[n++] = v;
            }
        }
    }
    if (wr & D2_WR_CURSOR) {
        s = d2_ring_step(d->old_cursor, d->cursor);
        v = (s32)d->b + (s > 0 ? 1 : s < 0 ? -1 : 0);
        v = v < 0 ? 0 : v > (s32)max ? (s32)max : v;
        if ((u32)v != d->b) {
            d->b = (u32)v;
            idx[n] = 1;
            val[n++] = v;
        }
    }
    return n;
}

#endif
