/* Host test of the two-dial items on the native Color/Vivid item's code (src/platform/om5m2/fw1100/dial2.h; the grain item
 * and the lens item of pictprof.c): the writes the native code makes for a front dial step (the cell under the cursor, or
 * all 12 at the "all" place; the same value again at an end of -5..5), a rear dial step (the cursor's place on its ring of
 * 13), INFO (2197) and a long OK (all 12 written 0) - into the view's choice (the front dial, wrapping over the count) and
 * value (the rear dial, 0..max), and the changes the driver turns into events. Prints "ok" or the failed checks */
#include <stdio.h>
#include <string.h>

#include "dial2.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

static u32 idx[2], n;
static s32 val[2];

static u32 commit(dial2_t *d, u32 max)
{
    idx[0] = idx[1] = 9;
    val[0] = val[1] = 99;
    n = d2_commit(d, max, idx, val);
    return n;
}

/* The native code's front dial step on the cell under the cursor (k), as it writes it: its value + s within -5..5 */
static void front(dial2_t *d, s32 s)
{
    u32 k = d2_place(d->cursor);
    s32 v = d->sat[k ? k - 1 : 0] + s;

    v = v < -5 ? -5 : v > 5 ? 5 : v;
    if (!k) {                               /* the "all" place: all 12 */
        for (k = 0; k < 12; k++)
            CHECK(d2_write(d, D2_SAT + k, v));
    } else {
        CHECK(d2_write(d, D2_SAT + k - 1, v));
    }
}

/* The rear dial: the cursor one place on (s 1) or back, around the ring of 13 */
static void rear(dial2_t *d, s32 s)
{
    u32 p = (d2_place(d->cursor) + (u32)(13 + s)) % 13;

    CHECK(d2_write(d, D2_CURSOR, p ? D2_SAT + p - 1 : 0));
}

/* A long OK: the native code writes 0 into all 12 */
static void long_ok(dial2_t *d)
{
    u32 k;

    for (k = 0; k < 12; k++)
        CHECK(d2_write(d, D2_SAT + k, 0));
}

int main(void)
{
    dial2_t d;
    u32 k;

    CHECK(d2_place(0) == 0 && d2_place(D2_SAT) == 1 && d2_place(D2_SAT + 11) == 12 && d2_place(940) == 0);
    CHECK(d2_ring_step(D2_SAT, D2_SAT + 1) == 1 && d2_ring_step(D2_SAT, 0) == -1 && d2_ring_step(0, D2_SAT) == 1 &&
          d2_ring_step(D2_SAT + 11, 0) == 1 && d2_ring_step(D2_SAT, D2_SAT + 6) == 6 && d2_ring_step(D2_SAT, D2_SAT + 7) == -6);

    /* the lens item: two types, variants 0..4; the module's values: type 0, Off */
    memset(&d, 0, sizeof(d));
    d.count = 2;
    d.a = 0;
    d2_cells_reset(&d);
    CHECK(d.one == 1 && d.cursor == D2_SAT && !d.wr);
    CHECK(commit(&d, 4) == 0);                          /* nothing written */
    CHECK(!d2_write(&d, 977, 3) && !d2_write(&d, 940, 1) && !d.wr);   /* not its cells */

    /* the rear dial: 1, 2, 3, 4, 4 at the top (the cursor's ring goes on, the variant stays) */
    for (k = 1; k <= 6; k++) {
        rear(&d, 1);
        if (k <= 4)
            CHECK(commit(&d, 4) == 1 && idx[0] == 1 && val[0] == (s32)k && d.b == k && d.a == 0);
        else
            CHECK(commit(&d, 4) == 0 && d.b == 4);      /* at 4: no event */
    }
    rear(&d, -1);                                       /* one step down */
    CHECK(commit(&d, 4) == 1 && idx[0] == 1 && val[0] == 3 && d.b == 3);

    /* the front dial: the next type, the next (wrapping to the first), back; the variant kept */
    front(&d, 1);
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == 1 && d.a == 1 && d.b == 3);
    front(&d, 1);
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == 0 && d.a == 0);
    front(&d, -1);
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == 1 && d.a == 1);
    /* past the native end of the cell (5): the same value again is a step all the same */
    for (k = 0; k < 6; k++) {
        front(&d, 1);
        CHECK(commit(&d, 4) == 1 && idx[0] == 0 && d.b == 3);
    }
    CHECK(d.sat[d2_place(d.cursor) - 1] == 5);
    k = (u32)d.a;
    front(&d, 1);
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == (s32)(1 - k));
    front(&d, -1);                                      /* 5 -> 4 in the cell: one step back */
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == (s32)k);
    /* the cursor at the "all" place (the rear dial at 4 there): the front dial writes all 12, the first counts */
    while (d2_place(d.cursor)) {                       /* a commit at every step, as the item's redraw makes it */
        rear(&d, 1);
        commit(&d, 4);
    }
    CHECK(d.b == 4);
    k = (u32)d.a;
    front(&d, -1);
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == (s32)(1 - k) && d.b == 4);
    front(&d, -1);                                      /* all 12 at -2 now (not +-1: a long OK tells from a step) */
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == (s32)k && d.sat[11] == -2);
    /* INFO: kept, no step */
    CHECK(d2_write(&d, D2_ONE, 0) && d.one == 0 && !d.wr && commit(&d, 4) == 0);

    /* a long OK: Off, the type kept; again at Off - no event */
    k = (u32)d.a;
    long_ok(&d);
    CHECK(commit(&d, 4) == 1 && idx[0] == 1 && val[0] == 0 && d.b == 0 && d.a == (s32)k);
    long_ok(&d);
    CHECK(commit(&d, 4) == 0 && d.b == 0);
    /* every cell at +1 and a step of all down to 0 is a step of the type, not the long OK */
    for (k = 0; k < 12; k++)
        d.sat[k] = 1;
    d.b = 2;
    d.a = 1;
    for (k = 0; k < 12; k++)
        CHECK(d2_write(&d, D2_SAT + k, 0));
    CHECK(commit(&d, 4) == 1 && idx[0] == 0 && val[0] == 0 && d.a == 0 && d.b == 2);

    /* one type: the front dial comes back to it - no event */
    memset(&d, 0, sizeof(d));
    d.count = 1;
    d2_cells_reset(&d);
    front(&d, 1);
    CHECK(commit(&d, 4) == 0 && d.a == 0);

    /* the grain item: no tile yet (-1) - the next is the first, the previous the last; strength 0..3 */
    memset(&d, 0, sizeof(d));
    d.count = 3;
    d.a = -1;
    d2_cells_reset(&d);
    front(&d, -1);
    CHECK(commit(&d, 3) == 1 && idx[0] == 0 && val[0] == 2 && d.a == 2);
    d.a = -1;
    front(&d, 1);
    CHECK(commit(&d, 3) == 1 && idx[0] == 0 && val[0] == 0 && d.a == 0);
    for (k = 0; k < 5; k++) {
        rear(&d, 1);
        commit(&d, 3);
    }
    CHECK(d.b == 3);
    /* a cell step and a cursor step in one commit: both, the choice first */
    front(&d, 1);
    rear(&d, -1);
    CHECK(commit(&d, 3) == 2 && idx[0] == 0 && val[0] == 1 && idx[1] == 1 && val[1] == 2);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
