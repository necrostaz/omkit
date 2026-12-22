/* setlist.h: the settings om5m2.settings takes - only listed ids, only values their stock descriptors allow */
#include <stdio.h>
#include "omk_types.h"
#include "setlist.h"

static int failed;
#define CHECK(c) do { if (!(c)) { failed++; fprintf(stderr, "line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    u16 ids[SL_WRITE_MAX + 1];
    s16 vals[SL_WRITE_MAX + 1];
    u32 i;

    CHECK(sl_cell_ok(904, 2) && !sl_cell_ok(904, 3));          /* Color Profile 1's sharpness -2..2 */
    CHECK(sl_cell_ok(963, -5) && !sl_cell_ok(963, -6));        /* the last saturation -5..5 */
    CHECK(sl_cell_ok(976, 7) && !sl_cell_ok(984, 8));          /* highlights .. shadows -7..7 */
    CHECK(!sl_cell_known(912) && !sl_cell_ok(912, 0));         /* shading of a Color Profile: no stock descriptor */
    CHECK(sl_cell_ok(SL_MONO_FILTER, 8) && !sl_cell_ok(SL_MONO_FILTER, 9));
    CHECK(sl_cell_ok(SL_MONO_SHADING + 2, -5) && !sl_cell_ok(SL_MONO_SHADING + 2, 6));
    CHECK(!sl_cell_known(1) && !sl_cell_known(0xffff));
    ids[0] = 904; vals[0] = 1;
    ids[1] = 963; vals[1] = -5;
    CHECK(sl_cells_ok(ids, vals, 2) == 0);
    vals[1] = 6;                                                /* one bad value: nothing may be written */
    CHECK(sl_cells_ok(ids, vals, 2) == -1);
    CHECK(sl_cells_ok(ids, vals, 0) == -1);
    for (i = 0; i <= SL_WRITE_MAX; i++) {
        ids[i] = 904;
        vals[i] = 0;
    }
    CHECK(sl_cells_ok(ids, vals, SL_WRITE_MAX) == 0);
    CHECK(sl_cells_ok(ids, vals, SL_WRITE_MAX + 1) == -1);      /* too many in one call */
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
