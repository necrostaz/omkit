/* Host test of the film look's editor column (src/platform/om5m2/fw1100/lookcol.h; pictprof.c's drv_look_column): every
 * combination of the bits - the strip first, the look's item next (after the favourites item when it is shown), every
 * item shown exactly once, in the one order, none that is not shown, at most LC_ITEMS. Prints "ok" or the failed checks */
#include <stdio.h>

#include "lookcol.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s (bits %u)\n", __FILE__, __LINE__, #c, b); \
            failed++;                                                           \
        }                                                                       \
    } while (0)

int main(void)
{
    /* the one order, and the bit that shows each item (0: always) */
    static const u32 order[LC_ITEMS][2] = {
        {LC_ID_STRIP, 0},       {LC_ID_FAV, LC_FAV},        {LC_ID_LOOK, 0},
        {LC_ID_FILTER, LC_FILTER}, {LC_ID_CURVE, LC_CURVE}, {LC_ID_LENS, LC_LENS},
        {LC_ID_BLOOM, LC_ROWS}, {LC_ID_HALATION, LC_ROWS},  {LC_ID_LAST, LC_GRAIN}};
    u32 out[LC_ITEMS + 2], b, i, k, n, want;

    for (b = 0; b < LC_BITS; b++) {
        for (i = 0; i < LC_ITEMS + 2; i++)
            out[i] = 0xdeadu;
        n = look_column_build(b, out);
        CHECK(n == out[0] && n <= LC_ITEMS && out[LC_ITEMS + 1] == 0xdeadu);
        for (i = 0, want = 0; i < LC_ITEMS; i++)
            want += !order[i][1] || (b & order[i][1]);
        CHECK(n == want);
        CHECK(out[1] == LC_ID_STRIP && out[b & LC_FAV ? 3 : 2] == LC_ID_LOOK);
        for (i = 0, k = 1; i < LC_ITEMS && k <= n; i++)
            if (!order[i][1] || (b & order[i][1])) {
                CHECK(out[k] == order[i][0]);
                k++;
            }
        CHECK(k == n + 1);
        CHECK(!(b & LC_FILTER) || out[b & LC_FAV ? 4 : 3] == LC_ID_FILTER);   /* right after the look's item */
    }
    b = LC_BITS - 1;
    CHECK(look_column_build(b, out) == LC_ITEMS);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
