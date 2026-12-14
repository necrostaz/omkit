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
    edits_canon(&r->e);                     /* a name's tail after a shorter one written over it: not part of the state */
}

static int equal(const edit_rec *a, const edit_rec *b)
{
    const u8 *p = (const u8 *)a, *q = (const u8 *)b;
    u32 i;

    for (i = 0; i < sizeof(*a) && p[i] == q[i]; i++)
        ;
    return i == sizeof(*a);
}

/* The record read as words: it may alias the record (the type says so to the compiler) */
typedef u32 __attribute__((may_alias)) rec_word;

/* FNV-1a's offset basis and prime, a word at a time rather than a byte (24 steps for 96 bytes): a collision only costs
 * the byte compare that follows a hash hit, so the hash is the cheapest one that spreads the edits. Word reads: the
 * record is 4-byte aligned (its u32 crc) and a whole number of words (favs.h) - the CPU faults on an unaligned word */
u32 favs_hash(const edit_rec *r)
{
    const rec_word *p = (const rec_word *)r;
    u32 h = 2166136261u, i;

    for (i = 0; i < sizeof(*r) / 4; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

u32 favs_find_h(const favs_t *f, const edit_rec *r, u32 h)
{
    u32 i;

    for (i = 0; i < f->count; i++)
        if (f->hash[i] == h && equal(&f->slot[i], r))
            return i + 1;
    return 0;
}

u32 favs_find(const favs_t *f, const edit_rec *r)
{
    return favs_find_h(f, r, favs_hash(r));
}

void favs_rehash(favs_t *f)
{
    u32 i;

    for (i = 0; i < OMK_FAV_MAX; i++)
        f->hash[i] = i < f->count ? favs_hash(&f->slot[i]) : 0;
}

int favs_add(favs_t *f, const edit_rec *r, u32 max)
{
    u32 h = favs_hash(r), n = favs_find_h(f, r, h);

    if (n)
        return -(int)n;
    if (max > OMK_FAV_MAX)
        max = OMK_FAV_MAX;
    if (f->count >= max)
        return 0;
    f->slot[f->count] = *r;
    f->hash[f->count] = h;
    return ++f->count;
}

int favs_remove(favs_t *f, u32 n)
{
    u32 i;

    if (n < 1 || n > f->count)
        return 0;
    for (i = n; i < f->count; i++) {
        f->slot[i - 1] = f->slot[i];
        f->hash[i - 1] = f->hash[i];
    }
    f->count--;
    f->hash[f->count] = 0;
    for (i = 0; i < sizeof(edit_rec); i++)  /* the freed slot zeroed: what goes to the card is the list and nothing else */
        ((u8 *)&f->slot[f->count])[i] = 0;
    return 1;
}

u32 favs_shift(u32 k, u32 n)
{
    return k == n ? 0 : k > n ? k - 1 : k;
}

u32 favs_take(favs_t *f, int len, u32 *dropped)
{
    u32 i, k;

    *dropped = 0;
    if (len < FAVS_HEAD || f->format != FAVS_FORMAT || f->count > OMK_FAV_MAX || (u32)len != FAVS_SIZE(f->count)) {
        f->count = 0;
        favs_rehash(f);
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
    favs_rehash(f);
    return k;
}

static u32 put(char *o, u32 n, char c)
{
    if (n < OMK_FAV_SUM - 1)
        o[n++] = c;
    return n;
}

/* " " (but first), the letter, the code (0 - none) and the strength v (0 - nothing) */
static u32 item(char *o, u32 n, char letter, const char *code, u32 v)
{
    u32 i;

    if (!v)
        return n;
    if (n)
        n = put(o, n, ' ');
    n = put(o, n, letter);
    for (i = 0; code && i < OMK_LENS_CODE - 1 && code[i]; i++)
        n = put(o, n, code[i]);
    return v < 10 ? put(o, n, (char)('0' + v)) : n;
}

u32 favs_sum(char *out, const favs_sum_in *in)
{
    static const char fname[9][3] = {"", "YE", "OR", "R", "G", "GY", "M", "B", "C"};
    u32 n = 0, i;

    n = item(out, n, 'L', in->code, in->lens);
    n = item(out, n, 'B', 0, in->bloom);
    n = item(out, n, 'H', 0, in->halation);
    n = item(out, n, 'G', 0, in->grain);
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
