/* FILMLOOK's favourites list (src/modules/filmlook/favs.c): adding in order, the same snapshot refused, a full list,
 * removal with the shift, the store record read back (its layout and slots of another format), the summary line */
#include <stdio.h>
#include <string.h>

#include "favs.h"

static int failed;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); failed = 1; } } while (0)

static void rec(edit_rec *r, const char *file, u32 crc, int tone)
{
    edits_t e;

    memset(&e, 0, sizeof(e));
    e.tone[1] = (signed char)tone;
    favs_rec(r, file, crc, &e);
}

static void sum(const char *want, u32 l, u32 b, u32 h, u32 g, u32 f, u32 lv, u32 c)
{
    favs_sum_in in = {l, b, h, g, f, lv, c};
    char out[OMK_FAV_SUM + 8];
    u32 n;

    memset(out, 'x', sizeof(out));
    n = favs_sum(out, &in);
    CHECK(!strcmp(out, want) && n == strlen(want) && n < OMK_FAV_SUM);
    if (strcmp(out, want))
        fprintf(stderr, "    got '%s', want '%s'\n", out, want);
}

int main(void)
{
    favs_t f, g;
    edit_rec a, b, c, d;
    u32 dropped;
    int n;

    memset(&f, 0, sizeof(f));
    f.format = FAVS_FORMAT;
    rec(&a, "TRIX.ISP", 1, 0);
    rec(&b, "TRIX.ISP", 1, 3);
    rec(&c, "PORTRA400.ISP", 2, 0);
    rec(&d, "TRIX.ISP", 1, 0);
    CHECK(a.e.format == EDITS_FORMAT && !memcmp(&a, &d, sizeof(a)));   /* canonical: equal states, equal bytes */
    CHECK(favs_find(&f, &a) == 0);
    CHECK(favs_add(&f, &a, 3) == 1 && favs_add(&f, &b, 3) == 2);
    CHECK(favs_add(&f, &d, 3) == -1);       /* the same snapshot: not added, its slot told */
    CHECK(favs_add(&f, &c, 3) == 3 && f.count == 3);
    rec(&d, "TRIX.ISP", 1, -2);
    CHECK(favs_add(&f, &d, 3) == 0 && f.count == 3);   /* full */
    CHECK(favs_add(&f, &d, 99) == 4);       /* a max past OMK_FAV_MAX is OMK_FAV_MAX */
    CHECK(favs_find(&f, &b) == 2 && favs_find(&f, &c) == 3);
    /* removal: the ones after it a place up, the freed slot zeroed */
    CHECK(favs_remove(&f, 0) == 0 && favs_remove(&f, 5) == 0);
    CHECK(favs_remove(&f, 2) == 1 && f.count == 3 && favs_find(&f, &c) == 2 && favs_find(&f, &d) == 3);
    CHECK(f.slot[3].file[0] == 0 && f.slot[3].crc == 0);
    CHECK(favs_remove(&f, 3) == 1 && favs_remove(&f, 1) == 1 && f.count == 1 && favs_find(&f, &c) == 1);
    /* the store's record: as written (FAVS_SIZE of its count); another length or layout - none */
    favs_add(&f, &a, OMK_FAV_MAX);
    memcpy(&g, &f, sizeof(g));
    CHECK(favs_take(&g, (int)FAVS_SIZE(2), &dropped) == 2 && !dropped && !memcmp(&g, &f, FAVS_SIZE(2)));
    memcpy(&g, &f, sizeof(g));
    CHECK(favs_take(&g, (int)FAVS_SIZE(2) - 1, &dropped) == 0 && g.count == 0);
    memcpy(&g, &f, sizeof(g));
    g.format = 2;
    CHECK(favs_take(&g, (int)FAVS_SIZE(2), &dropped) == 0);
    memcpy(&g, &f, sizeof(g));
    g.count = OMK_FAV_MAX + 1;
    CHECK(favs_take(&g, (int)FAVS_SIZE(OMK_FAV_MAX + 1), &dropped) == 0);
    memcpy(&g, &f, sizeof(g));
    g.slot[0].e.format = EDITS_FORMAT + 1;  /* a slot of a later format: out, the next one a place up */
    memset(g.slot[1].file, 'A', sizeof(g.slot[1].file));   /* a name without its terminator: cut */
    CHECK(favs_take(&g, (int)FAVS_SIZE(2), &dropped) == 1 && dropped == 1 && g.count == 1);
    CHECK(g.slot[0].crc == a.crc && strlen(g.slot[0].file) == OMK_NAME_MAX - 1);
    n = favs_take(&g, 2, &dropped);
    CHECK(n == 0 && g.count == 0);
    /* the summary: L B H G F C, a letter and a strength; the filter its colour and level */
    sum("", 0, 0, 0, 0, 0, 0, 0);
    sum("L3 B3 H2 G1 FR2", 3, 3, 2, 1, 3, 2, 0);
    sum("L4 B5 H5 G3 FGY3 C", 4, 5, 5, 3, 5, 3, 1);    /* the longest: 18 characters */
    sum("FYE2", 0, 0, 0, 0, 1, 2, 0);
    sum("H1 FOR1 C", 0, 0, 1, 0, 2, 1, 1);
    sum("G2 FC3", 0, 0, 0, 2, 8, 3, 0);
    sum("C", 0, 0, 0, 0, 9, 1, 1);           /* no such filter: left out */
    if (!failed)
        printf("ok\n");
    return failed;
}
