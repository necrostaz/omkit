/* Host test of the look's favourites row on the native Color/Vivid item's code (src/platform/om5m2/fw1100/favstep.h): the
 * writes the native code makes for a front dial step (the cell under the cursor, or all 12 at the "all" place; the same
 * value again at an end), a rear dial step (the cursor's ring) and a long OK (all 12 written 0) into a step of the slot
 * shown (round, from "-" forward the first and back the last); the hint (Add, Added, Full, Remove, none) and INFO's
 * prediction (add, already, full, remove with the shift, the row coming and going); what the row shows (the slot equal to
 * the state), the cursor coming onto it, one slot, a fast hand's steps, a removal loading the slot after it. Prints "ok" or
 * the failed checks */
#include <stdio.h>
#include <string.h>

#include "favstep.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* The native code's front dial step: the cell under the cursor (all 12 at the "all" place) one on, held at -5..5 */
static void front(dial2_t *d, s32 s)
{
    u32 k, p = d2_place(d->cursor);
    s32 v;

    for (k = 0; k < 12; k++)
        if (!p || k == p - 1) {
            v = d->sat[k] + s;
            v = v > 5 ? 5 : v < -5 ? -5 : v;
            d2_write(d, D2_SAT + k, v);
        }
}

/* ... its rear dial step: the cursor one place on its ring of 13 */
static void rear(dial2_t *d, s32 s)
{
    u32 p = (d2_place(d->cursor) + (s > 0 ? 1 : 12)) % 13;

    d2_write(d, D2_CURSOR, p ? D2_SAT + p - 1 : 0);
}

static void hold(dial2_t *d)
{
    u32 k;

    for (k = 0; k < 12; k++)
        d2_write(d, D2_SAT + k, 0);
}

int main(void)
{
    dial2_t d;
    fav_state f;
    u32 i, v, next, shown;

    (void)d2_commit;                        /* dial2.h's, not the row's */
    memset(&d, 0, sizeof(d));
    d2_cells_reset(&d);
    CHECK(fav_dial(&d) == 0);
    /* the front dial both ways, past the end of -5..5 */
    for (i = 0; i < 8; i++) {
        front(&d, 1);
        CHECK(fav_dial(&d) == 1);
    }
    front(&d, -1);
    CHECK(fav_dial(&d) == -1);
    /* a long OK: nothing; then a step from 0 */
    hold(&d);
    CHECK(fav_dial(&d) == 0);
    front(&d, -1);
    CHECK(fav_dial(&d) == -1);
    /* the rear dial both ways, round its ring (the "all" place included) */
    for (i = 0; i < 15; i++) {
        rear(&d, 1);
        CHECK(fav_dial(&d) == 1);
    }
    for (i = 0; i < 15; i++) {
        rear(&d, -1);
        CHECK(fav_dial(&d) == -1);
    }
    /* the front dial at the "all" place: all 12 written, one step; from +-1 back to 0 a step, not a long OK */
    while (d2_place(d.cursor))
        rear(&d, 1);
    hold(&d);
    fav_dial(&d);
    front(&d, 1);
    CHECK(fav_dial(&d) == 1);
    front(&d, -1);
    CHECK(fav_dial(&d) == -1);
    hold(&d);
    CHECK(fav_dial(&d) == 0);
    /* the slots: round both ways, from "-" the first or the last, none without slots */
    CHECK(fav_next(0, 3, 1) == 1 && fav_next(0, 3, -1) == 3);
    CHECK(fav_next(1, 3, 1) == 2 && fav_next(3, 3, 1) == 1 && fav_next(1, 3, -1) == 3 && fav_next(2, 3, -1) == 1);
    CHECK(fav_next(1, 1, 1) == 1 && fav_next(1, 1, -1) == 1 && fav_next(0, 0, 1) == 0 && fav_next(5, 3, 0) == 0);
    for (shown = 0, i = 0; i < 40; i++)
        shown = fav_next(shown, 20, 1);
    CHECK(shown == 20);
    /* the hints */
    memset(&f, 0, sizeof(f));
    f.max = 2;
    CHECK(fav_hint(&f, 0) == HINT_ADD && fav_hint(&f, 1) == HINT_NONE);
    /* INFO on the look's item: added (the row comes) and shown at once - the look's state is the new slot, its heart
       filled, "1 / 1" (the owner: the row shows the slot equal to the state); Added; another state added; Full */
    CHECK(fav_info(&f, 0, &v, &next) == (FAV_EVENT | FAV_COLUMN) && f.count == 1 && f.match == 1 && fav_row(&f) == 1);
    CHECK(fav_hint(&f, 0) == HINT_ADDED && fav_hint(&f, 1) == HINT_DEL);
    CHECK(fav_info(&f, 0, &v, &next) == FAV_EVENT && f.count == 1);
    f.match = 0;                            /* an edit: the state is no slot, the row shows "-" */
    CHECK(fav_row(&f) == 0 && fav_hint(&f, 1) == HINT_NONE);
    CHECK(fav_info(&f, 0, &v, &next) == FAV_EVENT && f.count == 2 && f.match == 2 && fav_row(&f) == 2);
    CHECK(fav_hint(&f, 0) == HINT_ADDED);   /* full, the state a slot: Added (the owner), not Full */
    f.match = 0;
    CHECK(fav_hint(&f, 0) == HINT_FULL && fav_info(&f, 0, &v, &next) == FAV_EVENT && f.count == 2);
    f.match = 1;                            /* full and a step onto slot 1's state: Added again; on the row Del */
    CHECK(fav_hint(&f, 0) == HINT_ADDED && fav_hint(&f, 1) == HINT_DEL && fav_info(&f, 0, &v, &next) == FAV_EVENT &&
          f.count == 2);
    f.match = 0;
    /* INFO on the row at "-": nothing */
    CHECK(fav_info(&f, 1, &v, &next) == 0 && f.count == 2);

    /* the cursor onto the row: the slot equal to the working set shown and waiting to be loaded (an overlay is in force on
       the row always, the module keeps which); none equal - the one chosen last, else the first; no slots - none */
    memset(&f, 0, sizeof(f));
    f.count = 3, f.max = 10, f.match = 2;
    CHECK(fav_enter(&f) == 2);
    f.last = 3;                             /* chosen last another one: the equal slot still wins */
    CHECK(fav_enter(&f) == 2 && fav_row(&f) == 2 && f.pend == 2);
    f.last = f.match = f.pend = 0;
    CHECK(fav_enter(&f) == 1 && fav_row(&f) == 1 && fav_hint(&f, 1) == HINT_DEL);
    f.last = 3, f.pend = 0;
    CHECK(fav_enter(&f) == 3);
    f.last = 4, f.pend = 0;                 /* a slot past the list (removed meanwhile): the first */
    CHECK(fav_enter(&f) == 1);
    f.count = 0;
    CHECK(fav_enter(&f) == 0 && !f.pend);

    /* steps before the slot is loaded (none in force): away from the working set's equal slot and back to it - it is still
       to be loaded; one slot: the same; INFO removes the slot shown */
    memset(&f, 0, sizeof(f));
    f.count = 3, f.max = 10, f.match = 2;
    CHECK(fav_enter(&f) == 2 && fav_step(&f, 1) == 3 && fav_step(&f, -1) == 2 && f.pend == 2);
    CHECK(fav_info(&f, 1, &v, &next) == (FAV_EVENT | FAV_LOAD) && v == 2 && next == 2 && !f.pend);
    memset(&f, 0, sizeof(f));
    f.count = 1, f.max = 10, f.match = 1;
    CHECK(fav_enter(&f) == 1 && fav_step(&f, 1) == 1 && f.pend == 1);

    /* one slot (review B2): the state edited away from it, a step on the row loads it again; at the state - nothing */
    memset(&f, 0, sizeof(f));
    f.count = 1, f.max = 10, f.match = 0, f.last = 1;
    CHECK(fav_step(&f, 1) == 1 && fav_row(&f) == 1);
    fav_chosen(&f, 1);
    f.live = 1;                             /* the caller's: a slot in force */
    CHECK(f.match == 1 && f.last == 1 && !f.pend && fav_step(&f, 1) == 0 && fav_step(&f, -1) == 0 && fav_row(&f) == 1);

    /* a fast hand (A7): each step shows its slot at once, only the last is loaded; coming back to the slot in force loads
       nothing */
    memset(&f, 0, sizeof(f));
    f.count = 5, f.max = 10, f.match = 2, f.last = 2, f.live = 1;
    CHECK(fav_step(&f, 1) == 3 && fav_row(&f) == 3);
    CHECK(fav_step(&f, 1) == 4 && fav_row(&f) == 4 && f.match == 2);
    CHECK(fav_step(&f, -1) == 3 && fav_step(&f, -1) == 0 && fav_row(&f) == 2 && !f.pend);
    CHECK(fav_step(&f, -1) == 1 && fav_step(&f, -1) == 5);   /* round */
    fav_chosen(&f, 5);
    CHECK(f.match == 5 && f.last == 5 && fav_row(&f) == 5 && fav_hint(&f, 1) == HINT_DEL);

    /* INFO on the row (A4, review B9): slot 2 of 4 removed - the old 3 (now 2) loaded; the module's list still has the
       removed one until it answers: the row's slot 2 is its slot 3 (fav_src) */
    memset(&f, 0, sizeof(f));
    f.count = 4, f.max = 10, f.match = 2, f.last = 2;
    CHECK(fav_info(&f, 1, &v, &next) == (FAV_EVENT | FAV_LOAD) && v == 2 && next == 2 && f.count == 3);
    CHECK(f.match == 2 && f.last == 2 && fav_row(&f) == 2 && fav_src(&f, 2) == 3 && fav_src(&f, 1) == 1);
    /* the last of the list removed: round to the first */
    memset(&f, 0, sizeof(f));
    f.count = 3, f.max = 10, f.pend = 3, f.match = 1;
    CHECK(fav_info(&f, 1, &v, &next) == (FAV_EVENT | FAV_LOAD) && v == 3 && next == 1 && f.count == 2 && f.match == 1 &&
          !f.pend && fav_src(&f, 1) == 1);
    /* the only slot removed: the row goes, nothing shown, the working set back (the owner, 2026-12-14) */
    memset(&f, 0, sizeof(f));
    f.count = 1, f.max = 10, f.match = 1, f.last = 1;
    CHECK(fav_info(&f, 1, &v, &next) == (FAV_EVENT | FAV_COLUMN | FAV_LEAVE) && v == 1 && !next && f.count == 0 &&
          !f.match && !f.last && fav_row(&f) == 0);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
