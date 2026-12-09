/* The optics pool's words (src/platform/om5m2/fw1100/optpool.h): what a job may take, the worker's hold, the core task's
 * release and give, without a pool (the layer's buffer alone) and with one */
#include <stdio.h>
#include "omk_types.h"
#include "optpool.h"

static int failed;

#define CHECK(c) check((c) != 0, #c, __LINE__)
static void check(int ok, const char *what, int line)
{
    if (!ok) {
        printf("FAIL line %d: %s\n", line, what);
        failed = 1;
    }
}

int main(void)
{
    opool_t p = {0, OPOOL_LAYER, OPOOL_LAYER, 0};
    u32 was = 99;

    /* no pool (no lens on the card): every job takes what it needs, nothing counted - as before the pool */
    CHECK(opool_can(&p, OPOOL_LAYER) && opool_can(&p, OPOOL_LENS) && opool_can(&p, OPOOL_NONE));
    CHECK(opool_take(&p, OPOOL_LAYER) && p.users == 0);
    opool_drop(&p, OPOOL_LAYER);
    CHECK(p.users == 0);

    /* the pool holds the layer's buffer: Bloom and Halation yes, the lens no; a job of neither always */
    p.on = 1;
    CHECK(opool_can(&p, OPOOL_LAYER) && !opool_can(&p, OPOOL_LENS) && opool_can(&p, OPOOL_NONE));
    CHECK(!opool_take(&p, OPOOL_LENS) && p.users == 0);
    CHECK(opool_take(&p, OPOOL_NONE) && p.users == 0);
    CHECK(opool_take(&p, OPOOL_LAYER) && p.users == 1);

    /* the core task gives it up while the worker is on it: busy, no job takes it from now on */
    CHECK(opool_release(&p, 0, 0, &was) == OPOOL_BUSY && was == OPOOL_LAYER && p.holds == OPOOL_NONE);
    CHECK(!opool_can(&p, OPOOL_LAYER) && !opool_can(&p, OPOOL_LENS) && !opool_take(&p, OPOOL_LAYER));
    opool_drop(&p, OPOOL_LAYER);
    CHECK(p.users == 0);
    /* jobs listed with it and not ended: busy; then free. The engine does not count for the layer's buffer */
    CHECK(opool_release(&p, 2, 1, &was) == OPOOL_BUSY && was == OPOOL_LAYER);
    CHECK(opool_release(&p, 0, 1, &was) == OPOOL_FREE && was == OPOOL_LAYER);
    opool_drop(&p, OPOOL_LAYER);            /* a drop with no hold: nothing below zero */
    CHECK(p.users == 0);

    /* given to the lens: the lens's jobs only */
    opool_give(&p, OPOOL_LENS);
    CHECK(p.holds == OPOOL_LENS && opool_can(&p, OPOOL_LENS) && !opool_can(&p, OPOOL_LAYER));
    CHECK(opool_take(&p, OPOOL_LENS) && p.users == 1);
    opool_drop(&p, OPOOL_LENS);
    /* given up from the lens: a request of the engine pending keeps it (its programs may still be read), asked again */
    CHECK(opool_release(&p, 0, 1, &was) == OPOOL_ENGINE && was == OPOOL_LENS && p.holds == OPOOL_NONE);
    CHECK(opool_release(&p, 1, 1, &was) == OPOOL_BUSY && was == OPOOL_LENS);
    /* back to the lens before anything was written: as it was */
    opool_give(&p, OPOOL_LENS);
    CHECK(opool_can(&p, OPOOL_LENS));
    CHECK(opool_release(&p, 0, 0, &was) == OPOOL_FREE && was == OPOOL_LENS);
    opool_give(&p, OPOOL_LAYER);
    CHECK(p.holds == OPOOL_LAYER && p.last == OPOOL_LAYER && opool_can(&p, OPOOL_LAYER));
    if (!failed)
        puts("ok");
    return failed;
}
