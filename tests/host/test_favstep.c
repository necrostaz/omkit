/* Host test of the look's favourites row on the native Color/Vivid item's code (src/platform/om5m2/fw1100/favstep.h): the
 * writes the native code makes for a front dial step (the cell under the cursor, or all 12 at the "all" place; the same
 * value again at an end), a rear dial step (the cursor's ring) and a long OK (all 12 written 0) into a step of the slot
 * shown (round, from "-" forward the first and back the last); the hint (Add, Already, Full, Remove, none) and INFO's
 * prediction (add, already, full, remove with the shift, the row coming and going). Prints "ok" or the failed checks */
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
    u32 i, v, shown;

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
    f.count = 0, f.max = 2, f.match = 0, f.shown = 0;
    CHECK(fav_hint(&f, 0) == FAV_HINT_ADD && fav_hint(&f, 1) == FAV_HINT_NONE);
    /* INFO on the look's item: added (the row comes), Already; another state added; Full */
    CHECK(fav_info(&f, 0, &v) == (FAV_EVENT | FAV_COLUMN) && f.count == 1 && f.match == 1);
    CHECK(fav_hint(&f, 0) == FAV_HINT_ALREADY);
    CHECK(fav_info(&f, 0, &v) == FAV_EVENT && f.count == 1);
    f.match = 0;
    CHECK(fav_info(&f, 0, &v) == FAV_EVENT && f.count == 2 && f.match == 2);
    f.match = 0;
    CHECK(fav_hint(&f, 0) == FAV_HINT_FULL && fav_info(&f, 0, &v) == FAV_EVENT && f.count == 2);
    /* INFO on the row: "-" nothing; slot 1 removed, the match shifts; the last one removed (the row goes) */
    CHECK(fav_info(&f, 1, &v) == 0 && f.count == 2);
    f.shown = 1;
    f.match = 2;
    CHECK(fav_hint(&f, 1) == FAV_HINT_REMOVE);
    CHECK(fav_info(&f, 1, &v) == FAV_EVENT && v == 1 && f.count == 1 && f.match == 1 && f.shown == 0);
    CHECK(fav_hint(&f, 1) == FAV_HINT_NONE);
    f.shown = 1;
    CHECK(fav_info(&f, 1, &v) == (FAV_EVENT | FAV_COLUMN) && v == 1 && f.count == 0 && f.match == 0);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
