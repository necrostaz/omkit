/* The look's favourites row (pictprof.c ITEM_FAV, API 23) on the native Color/Vivid item's code, as the two-dial items of
 * dial2.h: the native code writes its cells (the cursor 2201 - the rear dial; the cell under the cursor 928 + k, or all
 * 12 at the "all" place - the front dial; all 12 at 0 - a long OK) and keeps what it wrote; the driver keeps the same
 * cells (dial2_t's shadow, what the native code reads back). Both dials step the slots as the presets' dials step the
 * presets: the next or the previous slot, round; from "-" (no slot shown) forward the first, back the last. A long OK
 * does nothing. INFO is the module's (add on the look's item, remove on the row); the driver predicts what the module will
 * answer from its last values, so the row and the hint change in the same frame.
 *
 * A slot is an overlay (the owner, 2026-12-14): in force only while the cursor is on the row; the working set - the entry
 * chosen on the look's item with its own edits - is never changed by it and is back when the cursor leaves the row.
 * What the row shows (the owner's rules): the slot equal to the look's state now (on the row: the slot in force), its
 * heart filled; none equal - "-". The cursor coming onto the row shows that slot, else the one chosen last, else the
 * first; a dial's steps show each slot at once. Only the slot the hand stopped on is put in force, after the caller's
 * settle time from the coming or the last step (the owner, 2026-12-22, for the coming): the row stands between the strip
 * and the look's item, a cursor passing over it loads nothing. INFO removes the slot shown and puts the one after it in
 * force (the old k + 1, round); the last one gone,
 * the row goes and the working set is back. Plain C over the row's state, also run by the host tests
 * (tests/host/test_favstep.c); the caller holds the lock */
#ifndef FAVSTEP_H
#define FAVSTEP_H

#include "dial2.h"
#include "hint.h"

/* The writes since the last step as a direction: 1 forward, -1 back, 0 none (nothing written, or a long OK). A cell's
 * change (the cursor's cell; all 12 at the "all" place: the first of them) - its sign, the same value again (written at
 * an end of -5..5) a step that way; the cursor's move - its sign on the native ring. All 12 written 0, not one step of
 * all from +-1 - the long OK */
static s32 fav_dial(volatile dial2_t *d)
{
    s32 s = 0;
    u32 wr = d->wr, k, zero = 1, pm1 = 1;

    if (!wr)
        return 0;
    d->wr = 0;
    for (k = 0; k < 12; k++) {
        zero &= d->sat[k] == 0;
        pm1 &= d->old_sat[k] == d->old_sat[0] && (d->old_sat[0] == 1 || d->old_sat[0] == -1);
    }
    if ((wr & D2_ALL) == D2_ALL && zero && !pm1)
        return 0;
    if (wr & D2_ALL) {
        for (k = 0; k < 12 && !(wr >> k & 1); k++)
            ;
        s = d->sat[k] - d->old_sat[k];
        if (!s)
            s = d->sat[k] >= 5 ? 1 : d->sat[k] <= -5 ? -1 : 0;
    } else {
        s = d2_ring_step(d->old_cursor, d->cursor);
    }
    return s > 0 ? 1 : s < 0 ? -1 : 0;
}

/* The slot after a step s (1 forward, -1 back) from shown (1..count; 0 - "-") of count slots; 0 - none */
static u32 fav_next(u32 shown, u32 count, s32 s)
{
    if (!count)
        return 0;
    if (!s)
        return shown <= count ? shown : 0;
    if (!shown || shown > count)
        return s > 0 ? 1 : count;
    return s > 0 ? shown % count + 1 : (shown + count - 2) % count + 1;
}

/* The row's state as the driver keeps it: the slots, how many the user may fill, the slot equal to the look's state now
 * (0 - none), the slot chosen last (0 - none), the slot put on the row and not loaded yet (0 - none), while a removal
 * waits for the module's answer the slot removed (the module's list, fav_src, still has it), and whether a slot is in
 * force (the caller's to keep: only read here) */
typedef struct {
    u32 count, max, match, last, pend, gap, live;
} fav_state;

/* The slot the row shows: the one put there and not loaded yet, else the one equal to the look's state; 0 - "-" */
static u32 fav_row(const fav_state *f)
{
    u32 k = f->pend ? f->pend : f->match;

    return k <= f->count ? k : 0;
}

/* Slot k (1..count as the row has it now) in the module's last list: past a removal not answered yet, one further */
static u32 fav_src(const fav_state *f, u32 k)
{
    return f->gap && k >= f->gap ? k + 1 : k;
}

/* The hint in place of "Reset OK Hold" (hint.h): on the look's item Added while the state is a slot, else Full while
 * the slots are full, else Add (the owner: a full list and the state equal to a slot - Added, as the module answers);
 * on the row Del while it shows a slot */
static u32 fav_hint(const fav_state *f, u32 on_row)
{
    if (on_row)
        return fav_row(f) ? HINT_DEL : HINT_NONE;
    return f->match ? HINT_ADDED : f->count >= f->max ? HINT_FULL : HINT_ADD;
}

/* Slot k loaded (the event goes to the module now): the look's state is the slot */
static void fav_chosen(fav_state *f, u32 k)
{
    f->match = f->last = k;
    f->pend = 0;
}

/* The cursor came onto the row: the slot it shows now, to be loaded when the cursor has stayed; 0 - none (no slots). The
 * slot equal to the working set, else the one chosen last, else the first: a slot is put in force on the row always, the
 * working set's equal too (the module then knows which, for a power-off on the row) */
static u32 fav_enter(fav_state *f)
{
    f->pend = !f->count ? 0 : fav_row(f) ? fav_row(f) : f->last && f->last <= f->count ? f->last : 1;
    return f->pend;
}

/* A dial's step s on the row (1 forward, -1 back): the slot it shows now, to be loaded when the dial stops; 0 - nothing
 * to load (no slots, or the step came back to the slot in force: it is chosen again only when the state is not it). With
 * none in force yet - the cursor has just come - a step back to the slot equal to the working set still loads it */
static u32 fav_step(fav_state *f, s32 s)
{
    u32 k;

    if (!s || !f->count)
        return 0;
    k = fav_next(fav_row(f), f->count, s);
    f->pend = k != f->match || !f->live ? k : 0;
    return f->pend;
}

#define FAV_EVENT 1u                        /* fav_info: an event for the module (*value its value) */
#define FAV_COLUMN 2u                       /* ... the row comes into the column or leaves it */
#define FAV_LOAD 4u                         /* ... and slot *next is to be loaded after it (a removal with slots left) */
#define FAV_LEAVE 8u                        /* ... and the working set is back after it (the last slot removed) */

/* INFO on the look's item (on_row 0: add the look's state; the module is told even when full or already, it logs it) or
 * on the row (remove the slot shown, then load the one after it - the old k + 1, round: *next; the last one gone, the
 * row goes and the working set is back): f as the module will have it. FAV_* bits */
static u32 fav_info(fav_state *f, u32 on_row, u32 *value, u32 *next)
{
    u32 s = fav_row(f);

    *next = 0;
    if (!on_row) {
        *value = 0;
        if (f->count >= f->max || f->match)
            return FAV_EVENT;
        f->count++;
        f->match = f->count;
        f->pend = 0;
        return FAV_EVENT | (f->count == 1 ? FAV_COLUMN : 0);
    }
    if (!s)
        return 0;
    *value = s;
    f->count--;
    f->gap = s;
    if (!f->count) {
        f->match = f->last = f->pend = 0;
        return FAV_EVENT | FAV_COLUMN | FAV_LEAVE;
    }
    *next = s <= f->count ? s : 1;
    fav_chosen(f, *next);
    return FAV_EVENT | FAV_LOAD;
}

#endif
