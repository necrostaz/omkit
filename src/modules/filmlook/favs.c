/* FILMLOOK: the favourites' list (favs.h). Core task only (the module's events and start) */
#include "favs.h"

void favs_rec(edit_rec *r, const char *file, u32 crc, const edits_t *e)
{
    u32 i;

    for (i = 0; i < sizeof(*r); i++)
        ((u8 *)r)[i] = 0;
    for (i = 0; i < sizeof(r->file) - 1 && file[i]; i++)
        r->file[i] = file[i];
    r->crc = crc;
    r->e = *e;
    r->e.format = EDITS_FORMAT;
}

static int equal(const edit_rec *a, const edit_rec *b)
{
    const u8 *p = (const u8 *)a, *q = (const u8 *)b;
    u32 i;

    for (i = 0; i < sizeof(*a) && p[i] == q[i]; i++)
        ;
    return i == sizeof(*a);
}

u32 favs_find(const favs_t *f, const edit_rec *r)
{
    u32 i;

    for (i = 0; i < f->count; i++)
        if (equal(&f->slot[i], r))
            return i + 1;
    return 0;
}

int favs_add(favs_t *f, const edit_rec *r, u32 max)
{
    u32 n = favs_find(f, r);

    if (n)
        return -(int)n;
    if (max > OMK_FAV_MAX)
        max = OMK_FAV_MAX;
    if (f->count >= max)
        return 0;
    f->slot[f->count] = *r;
    return ++f->count;
}

int favs_remove(favs_t *f, u32 n)
{
    u32 i;

    if (n < 1 || n > f->count)
        return 0;
    for (i = n; i < f->count; i++)
        f->slot[i - 1] = f->slot[i];
    f->count--;
    for (i = 0; i < sizeof(edit_rec); i++)  /* the freed slot zeroed: what goes to the card is the list and nothing else */
        ((u8 *)&f->slot[f->count])[i] = 0;
    return 1;
}

u32 favs_take(favs_t *f, int len, u32 *dropped)
{
    u32 i, k;

    *dropped = 0;
    if (len < FAVS_HEAD || f->format != FAVS_FORMAT || f->count > OMK_FAV_MAX || (u32)len != FAVS_SIZE(f->count)) {
        f->count = 0;
        return 0;
    }
    for (i = k = 0; i < f->count; i++) {
        if (f->slot[i].e.format != EDITS_FORMAT) {
            (*dropped)++;
            continue;
        }
        f->slot[i].file[OMK_NAME_MAX - 1] = 0;
        if (k != i)
            f->slot[k] = f->slot[i];
        k++;
    }
    f->count = (u8)k;
    return k;
}

static u32 put(char *o, u32 n, char c)
{
    if (n < OMK_FAV_SUM - 1)
        o[n++] = c;
    return n;
}

static u32 item(char *o, u32 n, char letter, u32 v)
{
    if (!v)
        return n;
    if (n)
        n = put(o, n, ' ');
    n = put(o, n, letter);
    return v < 10 ? put(o, n, (char)('0' + v)) : n;
}

u32 favs_sum(char *out, const favs_sum_in *in)
{
    static const char fname[9][3] = {"", "YE", "OR", "R", "G", "GY", "M", "B", "C"};
    u32 n = 0, i;

    n = item(out, n, 'L', in->lens);
    n = item(out, n, 'B', in->bloom);
    n = item(out, n, 'H', in->halation);
    n = item(out, n, 'G', in->grain);
    if (in->filter >= 1 && in->filter <= 8) {
        if (n)
            n = put(out, n, ' ');
        n = put(out, n, 'F');
        for (i = 0; fname[in->filter][i] && i < 2; i++)
            n = put(out, n, fname[in->filter][i]);
        if (in->level >= 1 && in->level <= 3)
            n = put(out, n, (char)('0' + in->level));
    }
    if (in->curve) {
        if (n)
            n = put(out, n, ' ');
        n = put(out, n, 'C');
    }
    out[n] = 0;
    return n;
}
