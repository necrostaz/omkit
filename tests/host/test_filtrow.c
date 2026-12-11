/* Host test of the Color + Level row of a black-and-white preset (src/platform/om5m2/fw1100/filtrow.h): the native
 * Color/Level code's writes - the rear dial's cursor round its places, the front dial's cell under the cursor held at the
 * ends of -5..5 - into the filter on the driver's ring and the level 1..3. The cases of review B4: a cell at its end must
 * not swallow the level's steps; after "none" the driver's level is the module's (the middle one). Prints "ok" or the
 * failed checks */
#include <stdio.h>

#include "filtrow.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* The row as the driver and the native code keep it: the filter's place, the filter, the level, the 13 cursor places'
 * cells (the native code's own: each written by itself, -5..5) and the place shown */
typedef struct {
    u32 place, filter, level, cursor;
    s32 cell[13];
} row_t;

static void rear(row_t *r, s32 s)          /* the native cursor one place on, the filter one place on the ring */
{
    r->cursor = (r->cursor + 13 + (u32)s) % 13;
    r->filter = filter_step(&r->place, s);
    r->level = filter_level(r->filter, r->level);
}

static void front(row_t *r, s32 s)         /* the cell under the cursor one step, held at the ends (the native code) */
{
    s32 old = r->cell[r->cursor], now = old + s;

    now = now > 5 ? 5 : now < -5 ? -5 : now;
    r->cell[r->cursor] = now;
    r->level = filter_level_step(r->filter, r->level, filter_dial(now, old));
}

int main(void)
{
    row_t r = {0};
    u32 i, f;

    /* the ring: every filter's place and back, both ways round */
    for (f = 0; f < FILTERS; f++)
        CHECK(filter_at[filter_place(f)] == f);
    CHECK(filter_place(42) == 0);
    i = 0;
    CHECK(filter_step(&i, 1) == 1 && filter_step(&i, -2) == 5 && i == 8 && filter_step(&i, 1) == 0);
    /* the level only with a filter; none keeps the middle one for the next filter */
    CHECK(filter_level(0, 3) == 2 && filter_level(1, 0) == 2 && filter_level(1, 3) == 3);
    CHECK(filter_level_step(0, 2, 1) == 2 && filter_level_step(1, 3, 1) == 3 && filter_level_step(1, 1, -1) == 1);
    CHECK(filter_dial(3, 2) == 1 && filter_dial(5, 5) == 1 && filter_dial(-5, -5) == -1 && filter_dial(0, 0) == 0);

    /* review B4.1: Ye, up six times (the cell at its end), the next filter, down twice, back, up twice: level 3 again */
    rear(&r, 1);
    CHECK(r.filter == 1 && r.level == 2);
    for (i = 0; i < 6; i++)
        front(&r, 1);
    CHECK(r.level == 3 && r.cell[r.cursor] == 5);
    rear(&r, 1);
    front(&r, -1);
    front(&r, -1);
    CHECK(r.filter == 2 && r.level == 1);
    rear(&r, -1);
    front(&r, 1);                          /* the cell writes 5 again: a push against the end, one step up */
    front(&r, 1);
    CHECK(r.filter == 1 && r.level == 3);

    /* review B4.2: level 3, round through "none" and back - the middle level, as the module keeps it */
    rear(&r, -1);
    CHECK(r.filter == 0 && r.level == 2);
    rear(&r, 1);
    CHECK(r.filter == 1 && r.level == 2);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
