/* Host test of Live ND32's and ND64's virtual values (src/platform/om5m2/fw1100/ndvirt.h): no value above ND16 is ever
 * stored, ND16 reads as our step while the choice is on, any other value turns it off, a setting changed without us (a
 * custom mode, a reset) reads as it is. Prints "ok" or the failed checks */
#include <stdio.h>

#include "ndvirt.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* One setting: base its ND16, extra 2 (ND32, ND64) or 1 (max = 32) */
static void setting(u32 base, u32 extra)
{
    u32 v, w, choice, stored;

    for (v = 0; v <= base + 12; v++)
        for (w = 0; w <= base + 12; w++) {  /* every value after every other one */
            choice = 0;
            stored = ndv_write(v, base, extra, &choice);
            CHECK(ndv_read(stored, base, choice) == v);
            stored = ndv_write(w, base, extra, &choice);
            CHECK(ndv_read(stored, base, choice) == w);
            if (w > base && w <= base + extra)
                CHECK(stored == base && choice == w);
            else
                CHECK(stored == w && !choice);
        }
    /* changed without us while ours is on: the value as it is, ours again with ND16 back */
    choice = 0;
    CHECK(ndv_write(base + 1, base, extra, &choice) == base);
    CHECK(ndv_read(base - 1, base, choice) == base - 1);
    CHECK(ndv_read(base, base, choice) == base + 1);
    CHECK(ndv_write(base, base, extra, &choice) == base && !choice && ndv_read(base, base, choice) == base);
    /* from the store */
    for (v = 0; v <= base + 12; v++)
        CHECK(ndv_valid(v, base, extra) == (v > base && v <= base + extra ? v : 0));
    CHECK(ndv_valid(0xffffffffu, base, extra) == 0);
}

int main(void)
{
    setting(NDV_NUMBER, 2);
    setting(NDV_NUMBER, 1);
    setting(NDV_CP, 2);
    setting(NDV_CP, 1);
    if (!failed)
        printf("ok\n");
    return failed != 0;
}
