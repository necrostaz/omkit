/* FILMLOOK: the favourites - snapshots of a preset with all its edits (API 25). The list itself: plain C without the
 * module's API, so the host test runs it as it is (tests/host/test_favs.c). The module keeps it in one store record
 * (favs_t, FAVS_SIZE of its count): a removal shifts the slots in memory and writes the record once, the list is always
 * whole on the card */
#ifndef FILMLOOK_FAVS_H
#define FILMLOOK_FAVS_H

#include "omk_api.h"
#include "edits.h"

/* A preset's edits as the store keeps them: by its file name and CRC (the preset's edits and a favourite's alike) */
typedef struct {
    char file[OMK_NAME_MAX];
    u32 crc;
    edits_t e;
} edit_rec;
typedef char edit_rec_size_kept[sizeof(edit_rec) == 96 ? 1 : -1];
/* favs_hash reads a record as u32 words: a whole number of them, the record aligned to 4 (its u32 crc) */
typedef char edit_rec_words[sizeof(edit_rec) % 4 == 0 && __alignof__(edit_rec) >= 4 ? 1 : -1];

#define FAVS_FORMAT 1                       /* favs_t's layout; its slots are records of EDITS_FORMAT */
#define FAVS_HEAD 4
#define FAVS_DEFAULT 10                     /* [FILMLOOK] favorites: the slots the user may fill, 0 - off */
typedef struct {
    u8 count;                               /* slots in use, 0..OMK_FAV_MAX */
    u8 format;                              /* FAVS_FORMAT */
    u16 zero;
    edit_rec slot[OMK_FAV_MAX];             /* in the order they were added; slot n of the UI is slot[n - 1] */
    /* In memory only (FAVS_SIZE covers the head and the slots): favs_hash of each slot, kept by favs_add, favs_remove
     * and favs_take; favs_rehash after a slot is changed in place */
    u32 hash[OMK_FAV_MAX];
} favs_t;
typedef char favs_slots_aligned[__builtin_offsetof(favs_t, slot) == FAVS_HEAD ? 1 : -1];
#define FAVS_SIZE(n) (FAVS_HEAD + (u32)(n) * (u32)sizeof(edit_rec))

/* What a summary shows of a slot: the values in effect (the module resolves the defaults), 0 - off */
typedef struct {
    u32 lens;                               /* the lens' variant 1..OMK_LENS_VARIANTS */
    const char *code;                       /* ... its type's code from core (lens_codes: "M", "So"), 0 or "" - none */
    u32 bloom, halation;                    /* 1..OMK_OPTICS_MAX */
    u32 grain;                              /* 1..3 */
    u32 filter, level;                      /* 1..8 (Ye, Or, R, G, GY, M, B, C), 1..3 */
    u32 curve;                              /* 1 - the tone curve edited */
} favs_sum_in;

/* r: the canonical record of a preset's state - zeroed (no stack bytes after the name's end or in the padding), then
 * the name, the CRC and the edits with format EDITS_FORMAT: two equal states give equal bytes */
void favs_rec(edit_rec *r, const char *file, u32 crc, const edits_t *e);
/* r's 32-bit hash (FNV-1a over its bytes): equal records give equal hashes, the quick test before the bytes */
u32 favs_hash(const edit_rec *r);
/* The slot equal byte for byte to r, h its hash: a slot's hash first, its bytes only when the hashes agree (a collision
 * is no match). 1..count, 0 none */
u32 favs_find_h(const favs_t *f, const edit_rec *r, u32 h);
/* The slot equal byte for byte to r: 1..count, 0 none */
u32 favs_find(const favs_t *f, const edit_rec *r);
/* The slots' hashes anew (the slots changed in place, as at the load's checks) */
void favs_rehash(favs_t *f);
/* r as the last slot: its number; 0 - full (count >= max); -n - equal to slot n already (nothing added) */
int favs_add(favs_t *f, const edit_rec *r, u32 max);
/* Slot n out, the ones after it a place up: 1, 0 - no such slot */
int favs_remove(favs_t *f, u32 n);
/* Slot k's number after slot n was removed (the slot chosen last, the slot in force): 0 - it was n (or k was 0) */
u32 favs_shift(u32 k, u32 n);
/* A record read from the store, len bytes of it, into a list: the count kept (0 - none, not of this layout). Slots of
 * another edits format are dropped here (*dropped counts them); the others are left for the module to check (file, CRC) */
u32 favs_take(favs_t *f, int len, u32 *dropped);
/* The summary of a slot: a letter and a strength of what is on, in the order L B H G F C ("LSo3 B3 H2 G1 FR2 C"); the
 * lens its type's code between (at most OMK_LENS_CODE - 1 letters), the filter its colour and level. At most OMK_FAV_SUM
 * bytes with the terminator. Its length */
u32 favs_sum(char *out, const favs_sum_in *in);

#endif
