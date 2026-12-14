/* FILMLOOK's favourites list (src/modules/filmlook/favs.c): adding in order, the same snapshot refused, a full list,
 * removal with the shift (and a slot's number past it), the store record read back (its layout and slots of another format), the slots' hashes (a
 * forced collision too), the summary line */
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

static void sum(const char *want, const char *code, u32 l, u32 b, u32 h, u32 g, u32 f, u32 lv, u32 c)
{
    favs_sum_in in = {l, code, b, h, g, f, lv, c};
    char out[OMK_FAV_SUM + 8];
    u32 n;

    memset(out, 'x', sizeof(out));
    n = favs_sum(out, &in);
    CHECK(!strcmp(out, want) && n == strlen(want) && n < OMK_FAV_SUM);
    if (strcmp(out, want))
        fprintf(stderr, "    got '%s', want '%s'\n", out, want);
}

/* Every slot's hash is its record's, the ones past count 0 */
static int hashes_kept(const favs_t *f)
{
    u32 i;

    for (i = 0; i < OMK_FAV_MAX; i++)
        if (f->hash[i] != (i < f->count ? favs_hash(&f->slot[i]) : 0))
            return 0;
    return 1;
}

/* The hashes: equal records equal hashes, different ones (here) different; kept through add, remove and take; a slot
 * found by its hash only when its bytes agree too (a forced collision is no match); favs_rehash after a change in place */
static void hashes(void)
{
    favs_t f, g;
    edit_rec a, b, c;
    u32 dropped;

    memset(&f, 0, sizeof(f));
    f.format = FAVS_FORMAT;
    rec(&a, "TRIX.ISP", 1, 0);
    rec(&b, "TRIX.ISP", 1, 0);
    CHECK(favs_hash(&a) == favs_hash(&b));
    rec(&b, "TRIX.ISP", 1, 1);
    rec(&c, "TRIX.ISP", 2, 0);
    CHECK(favs_hash(&a) != favs_hash(&b) && favs_hash(&a) != favs_hash(&c) && favs_hash(&b) != favs_hash(&c));
    CHECK(favs_add(&f, &a, OMK_FAV_MAX) == 1 && favs_add(&f, &b, OMK_FAV_MAX) == 2 && favs_add(&f, &c, OMK_FAV_MAX) == 3);
    CHECK(hashes_kept(&f) && favs_find_h(&f, &b, favs_hash(&b)) == 2 && favs_find_h(&f, &b, favs_hash(&a)) == 0);
    CHECK(favs_remove(&f, 1) == 1 && hashes_kept(&f) && favs_find(&f, &b) == 1 && favs_find(&f, &c) == 2);
    memcpy(&g, &f, sizeof(g));
    memset(g.hash, 0xa5, sizeof(g.hash));   /* the record from the store: its hashes are made, not read */
    CHECK(favs_take(&g, (int)FAVS_SIZE(2), &dropped) == 2 && hashes_kept(&g) && favs_find(&g, &c) == 2);
    /* a collision forced: slot 1 (b) carries c's hash - c is not taken for slot 1, still found in slot 2; b is not found
     * by its own hash any more, the bytes are never compared without a hash hit */
    f.hash[0] = favs_hash(&c);
    CHECK(favs_find(&f, &c) == 2 && favs_find(&f, &b) == 0);
    f.hash[1] = favs_hash(&a);
    CHECK(favs_find(&f, &a) == 0 && favs_find(&f, &c) == 0);
    favs_rehash(&f);
    CHECK(hashes_kept(&f) && favs_find(&f, &b) == 1 && favs_find(&f, &c) == 2);
    f.slot[0].e.tone[1] = 0;                /* a slot changed in place: b's bytes no longer, a's after favs_rehash */
    CHECK(favs_find(&f, &a) == 0);
    favs_rehash(&f);
    CHECK(favs_find(&f, &a) == 1 && favs_find(&f, &b) == 0 && favs_add(&f, &a, OMK_FAV_MAX) == -1);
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
    /* a slot's number past a removal (the slot in force, the one chosen last): the removed one - none, the ones after it
       a place up, the ones before it kept, none stays none */
    CHECK(favs_shift(2, 2) == 0 && favs_shift(3, 2) == 2 && favs_shift(1, 2) == 1 && favs_shift(0, 1) == 0);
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
    hashes();
    /* the summary: L B H G F C, a letter and a strength; the lens its type's code between; the filter its colour and
     * level */
    sum("", "So", 0, 0, 0, 0, 0, 0, 0);
    sum("L3 B3 H2 G1 FR2", 0, 3, 3, 2, 1, 3, 2, 0);           /* no code: the letter and the variant */
    sum("LM3 B3 H2 G1 FR2", "M", 3, 3, 2, 1, 3, 2, 0);
    sum("LSo4 B5 H5 G3 FGY3 C", "So", 4, 5, 5, 3, 5, 3, 1);   /* the longest: 20 characters */
    sum("LSi1", "Si", 1, 0, 0, 0, 0, 0, 0);
    sum("LZon2 C", "Zone", 2, 0, 0, 0, 0, 0, 1);             /* at most OMK_LENS_CODE - 1 letters */
    sum("L2", "", 2, 0, 0, 0, 0, 0, 0);
    sum("FYE2", "So", 0, 0, 0, 0, 1, 2, 0);                   /* the lens Off: no code */
    sum("H1 FOR1 C", 0, 0, 0, 1, 0, 2, 1, 1);
    sum("G2 FC3", 0, 0, 0, 0, 2, 8, 3, 0);
    sum("C", 0, 0, 0, 0, 0, 9, 1, 1);           /* no such filter: left out */
    if (!failed)
        printf("ok\n");
    return failed;
}
