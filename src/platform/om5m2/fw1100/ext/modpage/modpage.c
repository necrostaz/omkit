/* MODPAGE: a page "OMKit" at the end of the menu's Gear tab, for the module switches of OMKIT.INI (core.modules). Four
 * rows: what there is to say, "Load at startup", "Choose modules", which opens a list with a row per module, and "Module
 * settings", which opens a list of the modules that have some (res/settings.txt of a module) and from there a list of one
 * module's. OK switches a row for the next start; core saves it by itself.
 *
 * The firmware draws the page and the list, moves through them and back and dispatches OK with its own code: both are
 * entries in its menu tables. Those are read-only data without room, so ext_init copies each one here, checked against
 * its CRC (modpage_fw.h), adds our entries, and points the readers at the copies in one claim of aligned words: all of
 * them or none. The rows are of no setting: OK reaches our functions only (modpage.s). Of what the camera saves itself
 * only the cursor's row changes, and that is the firmware's own doing (gear_rows below). Titles and texts are of label
 * kind 5, a pointer to ASCII text.
 *
 * The camera remembers the page its menu was closed on, and opens it again without a look whether it is there. Ours is
 * there only with the card, so two jumps in the closing code keep the last built-in page instead (modpage.s).
 * Closed on ours, it opens there again until the power-off (a third jump, in the opening code): a mark in our memory,
 * never in the camera's settings.
 *
 * Name it `MODPAGE = always` in [extensions]: with `on` it goes with the modules when `enabled` is off, and there is no
 * page to turn them on again. */
#include "omk_ext.h"
#include "rows.h"
#include <modpage_fw.h>                     /* from EXTDIR, not from this file's folder: a build of the firmware brings its own */

#define KIND_TEXT 5
#define ROW_BUILDER 0x60e2a346u             /* every page's builder of its rows */
#define PAGE_LIKE 0xecu                     /* the screens ours copy: a page's, a plain sub-list's */
#define LIST_LIKE 0x13eu
#define GEAR_TAB 0x611e478cu                /* {u16 kind, u16 pages, -> page ids, -> row settings} */
#define REC_DESC 0x611eb34cu                /* {u16 0, u16 count, -> records} */
#define TRANS_DESC 0x6122feb4u              /* {u32 15, -> records, u32 count} */
#define SUB_LISTS 0x61193e28u               /* {u32 code, -> u16 ids, u32 count}, NSUB_LISTS: cannot grow, the readers
                                             * have its length in more places */
#define NSUB_LISTS 127u
#define IDS_AT(entry) (SUB_LISTS + 12 * (entry) + 4)        /* -> ids; the count after it */
#define LIST_AT IDS_AT(LIST_ENTRY)
#define OPEN 4u                             /* what a row's function answers for its transition to be made */
#define GUI_STATE 0xa234f838u               /* uncached: byte 0 group, byte 1 state */
#define EVT_REFRESH 0x971du                 /* the open menu makes its rows anew and keeps the cursor */
#define TICK_MS 500

static const omk_api *api;
static const omk_ext_api *x;
static omk_mod *self;
static const omk_modsw *svc;

/* Our lists */
enum { CHOOSE, MODS, SETS, LISTS };
static const struct {
    u32 screen, code, key, arg, entry, id;
} lists[LISTS] = {
    {LIST_SCREEN, LIST_CODE, LIST_KEY, ARG_CHOOSE, LIST_ENTRY, LIST_ID},
    {MODS_SCREEN, MODS_CODE, MODS_KEY, ARG_MODS, MODS_ENTRY, MODS_ID},
    {SETS_SCREEN, SETS_CODE, SETS_KEY, ARG_SETS, SETS_ENTRY, SETS_ID},
};
#define OUR_SCREENS (1 + LISTS)

/* Where the readers hold a table's address (4 bytes) or its length, inside the code words */
enum { TO_SCREENS = 1, TO_ROW_IDS, TO_BUILDERS, TO_LIST_SCREENS, TO_LIST_RECORDS };
static const struct {
    u32 at, len, stock, value;              /* value: TO_*, or the new length */
} readers[] = {
    {0x60e1a230, 4, SCREENS, TO_SCREENS}, {0x60e1a2be, 4, SCREENS, TO_SCREENS}, {0x60e1c7bb, 4, SCREENS, TO_SCREENS},
    {0x60e1d594, 4, SCREENS, TO_SCREENS}, {0x60e1d682, 4, SCREENS, TO_SCREENS}, {0x60e1e604, 4, SCREENS, TO_SCREENS},
    {0x60e1a273, 2, NSCREENS, NSCREENS + OUR_SCREENS}, {0x60e1a30b, 2, NSCREENS, NSCREENS + OUR_SCREENS},
    {0x60e1d5e3, 2, NSCREENS, NSCREENS + OUR_SCREENS}, {0x60e1d6d1, 2, NSCREENS, NSCREENS + OUR_SCREENS},
    {0x60e1e653, 2, NSCREENS, NSCREENS + OUR_SCREENS}, {0x60e1c801, 1, NSCREENS, NSCREENS + OUR_SCREENS},
    {0x60e2a3b2, 4, ROW_IDS, TO_ROW_IDS}, {0x60e2a40f, 1, NROW_IDS, NROW_IDS + 1},
    {0x60e29caa, 4, BUILDERS, TO_BUILDERS}, {0x60e29cbd, 1, NBUILDERS, NBUILDERS + 1},
    {0x60e76bff, 4, LIST_SCREENS, TO_LIST_SCREENS}, {0x60e76c12, 1, NLISTS, NLISTS + LISTS},
    {0x60e76d0d, 4, LIST_RECORDS, TO_LIST_RECORDS}, {0x60e76d20, 1, NLISTS, NLISTS + LISTS},
};
#define NREADERS (sizeof(readers) / sizeof(readers[0]))
/* Lengths in one signed byte of an instruction */
typedef char lengths_fit[NROW_IDS + 1 < 128 && NBUILDERS + 1 < 128 && NLISTS + LISTS < 128 && NSCREENS + OUR_SCREENS < 256 ? 1 : -1];

static const u32 code_words[][2] = {CODE_WORDS};
#define NCODE (sizeof(code_words) / sizeof(code_words[0]))
#define NWORDS (NCODE + 13)
static struct { u32 at, stock, value; } words[NWORDS];
static u32 nwords;

/* The tables' copies, ours at the end. Read by the firmware on CPU 0 */
static u32 screens[9 * (NSCREENS + OUR_SCREENS)], row_ids[2 * (NROW_IDS + 1)], builders[2 * (NBUILDERS + 1)];
static u32 records[4 * (NRECORDS + 1)], trans[6 * (NTRANS + LISTS)], list_screens[NLISTS + LISTS], list_records[5 * (NLISTS + LISTS)];
static u16 gear_ids[NGEAR + 1], gear_rows[NGEAR + 1];

/* What our entries point at */
typedef struct {
    u32 n, rows, help, nvalues, values, zero, values2;
} row_list;
typedef struct {
    u32 one, id, fn, type, arg, zero;       /* OK on a row: type 15, a transition by its argument */
} action;
static u16 page_ids[PAGE_MAX + 1], list_ids[LISTS][LIST_MAX];
static u32 page_shown[2];                   /* {u16 0, u16 n, -> page_ids} */
static u32 page_rows[PAGE_MAX][3], page_help[PAGE_MAX][3], list_rows[LISTS][LIST_MAX][3], list_help[LISTS][LIST_MAX][3];
static row_list page_desc, list_desc[LISTS];
static action page_acts[PAGE_MAX], list_acts[LISTS][LIST_MAX];
static u32 no_value[2];
static const char title[] = "OMKit", choose_title[] = "Choose modules", mods_title[] = "Module settings", help[] = "For the next start";

static rows_in in;
static rows_out text, made;                 /* text: what the firmware reads */
static u32 ok_state;                        /* the GUI's state at the last OK: the menu's */
static volatile u32 renewals, chosen;       /* chosen: the service's row of the module whose settings are shown */
static int claim_no;

extern const u32 modpage_page_ok[PAGE_MAX], modpage_list_ok[LIST_MAX], modpage_mods_ok[LIST_MAX], modpage_sets_ok[SET_MAX];
                                            /* modpage.s: addresses */
void modpage_post(u32 event, u32 data);
void modpage_kept(void), modpage_keep(void), modpage_opens(void);    /* modpage.s: the jumps' targets */
const u32 modpage_builtin = NGEAR;          /* the last page a camera without us has */

static const struct {
    u32 at;
    u8 stock[6];
    void (*to)(void);
} jumps[] = {
    {0x60e780e1, {0x5f, 0x18, 0x59, 0x24, 0x23, 0x58}, modpage_kept},
    {0x60e780f6, {0xf0, 0x63, 0xf0, 0x0a, 0xf1, 0xe1}, modpage_keep},
    {0x60e77b06, {0x58, 0x0c, 0x85, 0x01, 0xf1, 0x04}, modpage_opens},
};

#define PTR(p) ((u32)(uptr)(p))

static void copy(void *to, const void *from, u32 n)
{
    u8 *d = to;
    const u8 *s = from;

    while (n--)
        *d++ = *s++;
}

static int differ(const void *a, const void *b, u32 n)
{
    const u8 *p = a, *q = b;

    while (n--)
        if (*p++ != *q++)
            return 1;
    return 0;
}

static u32 crc32(const void *p, u32 n)
{
    const u8 *b = p;
    u32 c = 0xffffffff, k;

    while (n--)
        for (c ^= *b++, k = 0; k < 8; k++)
            c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
    return ~c;
}

static int stock(const char *what, u32 addr, void *buf, u32 len, u32 crc)
{
    u32 is;

    if (x->code_read(addr, buf, len)) {
        api->log(self, OMK_LOG_ERROR, "%s at %x: not readable, nothing changed", what, addr);
        return -1;
    }
    is = crc32(buf, len);
    if (is != crc) {
        api->log(self, OMK_LOG_ERROR, "%s at %x: CRC %08x, %08x expected: not the firmware this page is for, nothing changed",
                 what, addr, is, crc);
        return -1;
    }
    return 0;
}

static u32 word_at(u32 addr)
{
    u8 b[4];

    return x->code_read(addr, b, 4) ? 0 : (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

/* No row of a table (n of them, w words each) has v in its first word's bits of mask */
static int none(const u32 *t, u32 n, u32 w, u32 mask, u32 v)
{
    for (; n--; t += w)
        if ((*t & mask) == v)
            return 0;
    return 1;
}

static int ids_free(void)
{
    u32 i, k, n;

    for (i = 0; i < NGEAR; i++)
        if (gear_ids[i] == PAGE)
            return 0;
    for (k = 0; k < LISTS; k++) {
        u32 code = lists[k].code, key = lists[k].key, scr = lists[k].screen;

        for (i = n = 0; i < NSUB_LISTS; i++)
            n += word_at(SUB_LISTS + 12 * i) == code;
        if (n != 1 || word_at(IDS_AT(lists[k].entry) - 4) != code || !none(screens, NSCREENS, 9, ~0u, scr) ||
#ifdef SHARED_TRANS                         /* its old screen has the code, which nothing opens any more */
            (k != CHOOSE && !none(screens + 2, NSCREENS, 9, ~0u, code)) ||
#else
            !none(screens + 2, NSCREENS, 9, ~0u, code) ||
#endif
            !none(row_ids, NROW_IDS, 2, 0xffff, code) || !none(builders, NBUILDERS, 2, 0xffff, code) ||
            !none(trans, NTRANS, 6, ~0u, lists[k].arg) || !none(list_screens, NLISTS, 1, 0xffff, key) ||
            !none(list_screens, NLISTS, 1, 0xffff0000, scr << 16) || !none(list_records, NLISTS, 5, ~0u, key))
            return 0;
    }
    return none(screens, NSCREENS, 9, ~0u, PAGE) && none(screens + 2, NSCREENS, 9, ~0u, ROW_CODE) &&
           none(row_ids, NROW_IDS, 2, 0xffff, ROW_CODE) && none(builders, NBUILDERS, 2, 0xffff, ROW_CODE) &&
           none(trans, NTRANS, 6, ~0u, ARG_NONE) && none(records, NRECORDS, 4, ~0u, PAGE);
}

/* A new screen at to, as the one named like */
static int screen(u32 *to, u32 like, u32 id, u32 code, const action *acts, u32 nacts)
{
    u32 i;

    for (i = 0; i < NSCREENS && screens[9 * i] != like; i++)
        ;
    if (i == NSCREENS)
        return -1;
    copy(to, &screens[9 * i], 36);
    to[0] = id;
    to[2] = code;
    to[7] = PTR(acts);
    to[8] = nacts;
    return 0;
}

static void row(u32 (*rows)[3], u32 (*helps)[3], u32 i, u32 id, const char *t)
{
    rows[i][0] = helps[i][0] = id;
    rows[i][1] = helps[i][1] = KIND_TEXT;
    rows[i][2] = PTR(t);
    helps[i][2] = PTR(help);
}

static void describe(row_list *l, u32 n, u32 (*rows)[3], u32 (*helps)[3])
{
    l->n = n;
    l->rows = PTR(rows);
    l->help = PTR(helps);
    l->values = l->values2 = PTR(no_value);
}

static void act(action *a, u32 id, u32 fn, u32 arg)
{
    a->one = 1;
    a->id = id;
    a->fn = fn;
    a->type = 15;
    a->arg = arg;
}

/* List k: its screen, the transition to it, its title and rows. The rows that a start can have, all of them: how many are
 * there is in the descriptor and in the sub-lists' table */
static int list(u32 k, char (*texts)[ROW_TEXT], u32 max, u32 n, const u32 *fn, const char *name)
{
    u32 i, na = 0, *t;

    for (i = 0; i < max; i++) {
        list_ids[k][i] = (u16)(lists[k].id + i);
        row(list_rows[k], list_help[k], i, lists[k].id + i, texts[i]);
        if (k != CHOOSE || rows_list_ok(&in, i))
            act(&list_acts[k][na++], lists[k].id + i, fn[i], k == MODS ? ARG_SETS : ARG_NONE);
    }
    describe(&list_desc[k], n, list_rows[k], list_help[k]);
    t = &screens[9 * (NSCREENS + 1 + k)];
    if (screen(t, LIST_LIKE, lists[k].screen, lists[k].code, list_acts[k], na))
        return -1;
    t[3] = t[4] = 0;                        /* none of the copied list's items */
    t = &trans[6 * (NTRANS + k)];
    t[0] = lists[k].arg;
    t[1] = 0x3f;
    t[2] = t[4] = lists[k].key;
    t[3] = 0x58;
    list_screens[NLISTS + k] = lists[k].screen << 16 | lists[k].key;
    t = &list_records[5 * (NLISTS + k)];
    t[0] = lists[k].key;
    t[1] = KIND_TEXT;
    t[2] = PTR(name);
    t[3] = list_records[3];
    t[4] = PTR(&list_desc[k]);
    return 0;
}

/* The copies with our entries, or nothing changed */
static int build(void)
{
    u32 i, np = 0, *t;

    if (word_at(GEAR_TAB) != (NGEAR << 16 | 6) || word_at(REC_DESC) != NRECORDS << 16 || word_at(TRANS_DESC) != 15) {
        api->log(self, OMK_LOG_ERROR, "the Gear tab is not the one this page is for, nothing changed");
        return -1;
    }
    if (stock("screens", SCREENS, screens, 36 * NSCREENS, CRC_SCREENS) ||
        stock("row ids", ROW_IDS, row_ids, 8 * NROW_IDS, CRC_ROW_IDS) ||
        stock("builders", BUILDERS, builders, 8 * NBUILDERS, CRC_BUILDERS) ||
        stock("page records", RECORDS, records, 16 * NRECORDS, CRC_RECORDS) ||
        stock("Gear pages", GEAR_IDS, gear_ids, 2 * NGEAR, CRC_GEAR_IDS) ||
        stock("Gear rows", GEAR_ROWS, gear_rows, 2 * NGEAR, CRC_GEAR_ROWS) ||
        stock("transitions", TRANS, trans, 24 * NTRANS, CRC_TRANS) ||
        stock("sub-list screens", LIST_SCREENS, list_screens, 4 * NLISTS, CRC_LIST_SCREENS) ||
        stock("sub-list records", LIST_RECORDS, list_records, 20 * NLISTS, CRC_LIST_RECORDS))
        return -1;
    if (!ids_free()) {
        api->log(self, OMK_LOG_ERROR, "an id of this page is in use, nothing changed");
        return -1;
    }

    for (i = 0; i < text.npage; i++) {
        page_ids[i] = (u16)(ROW_ID + i);
        row(page_rows, page_help, i, ROW_ID + i, text.page[i]);
        /* which modules have settings is known later, as they load: the row's function tells then */
        if (rows_page_ok(&in, i) || (i == ROW_MODS && in.nlist))
            act(&page_acts[np++], ROW_ID + i, i == ROW_CHOOSE ? 0 : modpage_page_ok[i],
                i == ROW_CHOOSE ? ARG_CHOOSE : i == ROW_MODS ? ARG_MODS : ARG_NONE);
    }
    describe(&page_desc, text.npage, page_rows, page_help);

    t = &screens[9 * NSCREENS];
    if (screen(t, PAGE_LIKE, PAGE, ROW_CODE, page_acts, np) ||
        list(CHOOSE, text.list, in.nlist, in.nlist, modpage_list_ok, choose_title) ||
        list(MODS, text.mods, LIST_MAX, 0, modpage_mods_ok, mods_title) ||
        list(SETS, text.sets, SET_MAX, 0, modpage_sets_ok, text.title)) {
        api->log(self, OMK_LOG_ERROR, "no screen to copy, nothing changed");
        return -1;
    }
    page_shown[0] = text.npage << 16;
    page_shown[1] = PTR(page_ids);
    row_ids[2 * NROW_IDS] = 1u << 16 | ROW_CODE;
    row_ids[2 * NROW_IDS + 1] = PTR(page_shown);
    builders[2 * NBUILDERS] = ROW_CODE;
    builders[2 * NBUILDERS + 1] = ROW_BUILDER;
    t = &records[4 * NRECORDS];
    t[0] = PAGE;
    t[1] = KIND_TEXT;
    t[2] = PTR(title);
    t[3] = PTR(&page_desc);
    gear_ids[NGEAR] = PAGE;
    /* The closing menu keeps the cursor's row, from 1, in the setting its page's entry names (0x60e78117..0x60e78161): ours
     * goes where the last own page's goes. That one has 6 rows and ours PAGE_MAX at most, so a camera without us finds
     * a row it has */
    gear_rows[NGEAR] = gear_rows[NGEAR - 1];
#ifdef SHARED_TRANS                         /* another row that opened a list of the same switches: it opens ours */
    t = &trans[6 * SHARED_TRANS];
    if (t[0] != SHARED_ARG || t[1] != 0x3f || t[2] != SHARED_KEY || t[4] != SHARED_KEY) {
        api->log(self, OMK_LOG_ERROR, "transition %u is not the one expected, nothing changed", SHARED_TRANS);
        return -1;
    }
    t[2] = t[4] = LIST_KEY;
#endif
    return 0;
}

static void word(u32 at, u32 was, u32 value)
{
    words[nwords].at = at;
    words[nwords].stock = was;
    words[nwords++].value = value;
}

/* Every word to change, with its new value */
static int plan(void)
{
    u32 i, k, w, value, at, sh;

    nwords = 0;
    for (i = 0; i < NCODE; i++)
        word(code_words[i][0], code_words[i][1], code_words[i][1]);
    for (i = 0; i < NREADERS; i++) {
        value = readers[i].value;
        if (readers[i].len == 4)
            value = value == TO_SCREENS ? PTR(screens) : value == TO_ROW_IDS ? PTR(row_ids) :
                    value == TO_BUILDERS ? PTR(builders) : value == TO_LIST_SCREENS ? PTR(list_screens) : PTR(list_records);
        for (k = 0; k < readers[i].len; k++) {
            at = readers[i].at + k;
            sh = 8 * (at & 3);
            for (w = 0; w < NCODE && words[w].at != (at & ~3u); w++)
                ;
            if (w == NCODE || (words[w].stock >> sh & 0xff) != (readers[i].stock >> 8 * k & 0xff)) {
                api->log(self, OMK_LOG_ERROR, "the code at %x is not described right, nothing changed", at);
                return -1;
            }
            words[w].value = (words[w].value & ~(0xffu << sh)) | (value >> 8 * k & 0xff) << sh;
        }
    }
    word(GEAR_TAB, NGEAR << 16 | 6, (NGEAR + 1) << 16 | 6);
    word(GEAR_TAB + 4, GEAR_IDS, PTR(gear_ids));
    word(GEAR_TAB + 8, GEAR_ROWS, PTR(gear_rows));
    word(REC_DESC, NRECORDS << 16, (NRECORDS + 1) << 16);
    word(REC_DESC + 4, RECORDS, PTR(records));
    word(TRANS_DESC + 4, TRANS, PTR(trans));
    word(TRANS_DESC + 8, NTRANS, NTRANS + LISTS);
#ifndef LIST_REGION
    word(LIST_AT, LIST_IDS_STOCK, PTR(list_ids[CHOOSE]));
    word(LIST_AT + 4, LIST_N_STOCK, in.nlist);
#endif
    word(IDS_AT(MODS_ENTRY), MODS_IDS_STOCK, PTR(list_ids[MODS]));     /* the counts: open_list */
    word(IDS_AT(MODS_ENTRY) + 4, MODS_N_STOCK, MODS_N_STOCK);
    word(IDS_AT(SETS_ENTRY), SETS_IDS_STOCK, PTR(list_ids[SETS]));
    word(IDS_AT(SETS_ENTRY) + 4, SETS_N_STOCK, SETS_N_STOCK);
    return 0;
}

static int claim(void)
{
    u32 i;
    int rc = 0;

    claim_no = x->hook_begin(self);
    if (claim_no < 0)
        return claim_no;
    for (i = 0; !rc && i < nwords; i++)
        rc = x->hook_word(claim_no, words[i].at, words[i].stock, words[i].value);
    for (i = 0; !rc && i < sizeof(jumps) / sizeof(jumps[0]); i++)
        rc = x->hook_jump(claim_no, jumps[i].at, jumps[i].stock, sizeof(jumps[i].stock), (void *)jumps[i].to);
#ifdef LIST_REGION
    if (!rc)
        rc = x->hook_region(claim_no, LIST_AT, 8);
#endif
    return rc ? rc : x->hook_commit(claim_no);
}

#ifdef LIST_REGION
/* The list's entry is written by another loader at its start, so it has no stock value and is ours only word by word; core
 * does not write a region again when the firmware reloads the table, so this looks at every tick */
static void hold_list(void)
{
    static int told;
    u32 want[2] = {PTR(list_ids[CHOOSE]), in.nlist}, i, is;

    for (i = 0; i < 2; i++) {
        is = word_at(LIST_AT + 4 * i);
        if (is == want[i])
            continue;
        if (x->word_set(claim_no, LIST_AT + 4 * i, is, want[i])) {
            if (!told++)
                api->log(self, OMK_LOG_ERROR, "the list's entry at %x cannot be written", LIST_AT + 4 * i);
        } else if (told != 1)
            api->log(self, OMK_LOG_INFO, "the list's entry at %x: %x -> %x", LIST_AT + 4 * i, is, want[i]);
    }
}
#endif

#ifndef MENU_WORD
#define MENU_WORD(a) (*(const volatile u32 *)(uptr)(a))     /* as the menu reads it, through the cache */
#endif
#define GEAR 5u                             /* the tab, from 0 */

/* Is all of the page in the tables at this moment? Where the firmware put stock words back (hook_service), or a cache line
 * is older than the memory, the menu must not open there. The GUI's task */
static int page_is_in(void)
{
    u32 i;

    for (i = 0; i < nwords; i++)
        if (word_at(words[i].at) != words[i].value || MENU_WORD(words[i].at) != words[i].value)
            return 0;
    return 1;
}

u32 modpage_left;                           /* modpage.s, at every close of the menu: 1 - it was on ours */

/* The menu opens on the page of the settings (from 1), on this tab (from 0): on ours, if it was closed there, the settings
 * are still those that close left, and the page is there. The page, from 0 */
u32 modpage_reopen(u32 stored, u32 tab)
{
    return modpage_left == 1 && tab == GEAR && stored == NGEAR && page_is_in() ? NGEAR : stored - 1;
}

static u32 gui_state(void)
{
    const volatile u8 *g = (const volatile u8 *)(uptr)GUI_STATE;

    return (u32)g[0] << 8 | g[1];
}

/* The rows as the service has them now. 1 - a text is another. The GUI's task and core's both come here; the service
 * takes the lock itself, so the rows are read outside it, and again if the other task was here meanwhile */
static int renew(void)
{
    rows_in now;
    u32 st, was;
    int news;

    do {
        was = renewals;
        rows_read(svc, &now, chosen);
        st = x->lock();
        news = -1;
        if (was == renewals) {
            renewals++;
            copy(&in, &now, sizeof(in));
            copy(&made, &text, sizeof(made));
            rows_text(&in, &made);
            news = differ(&made, &text, sizeof(text));
            if (news)
                copy(&text, &made, sizeof(text));
        }
        x->unlock(st);
    } while (news < 0);
    return news;
}

/* List k has n rows now: OPEN, or 0 - it has none, or the table does not take the count. The GUI's task, before the
 * firmware opens the list */
static u32 open_list(u32 k, u32 n)
{
    u32 w, at = IDS_AT(lists[k].entry) + 4, is = word_at(at);      /* as it is: core may have put an older one back */

    for (w = 0; w < nwords && words[w].at != at; w++)
        ;
    if (!n || w == nwords || (is != n && x->word_set(claim_no, at, is, n)))
        return 0;
    words[w].value = n;
    list_desc[k].n = n;
    return OPEN;
}

u32 modpage_then;                           /* modpage.s: modpage_ok's answer */

/* OK, in the GUI's task: row r of the page, 16 + r of the modules, 32 + r of those with settings, 48 + r of the settings.
 * The firmware draws the rows again after it, or opens the row's list (OPEN) */
u32 modpage_ok(u32 r)
{
    u32 i = r & 15, then = 0;

    ok_state = gui_state();
    switch (r >> 4) {
    case 0:
        if (i == ROW_START && rows_page_ok(&in, i))
            svc->set(0, !in.row[0].on);
        break;
    case 1:
        if (rows_list_ok(&in, i))
            svc->set(1 + i, !in.row[1 + i].on);
        break;
    case 2:
        if (i < in.nmods)
            chosen = in.mods[i];
        break;
    case 3:
        if (rows_set_ok(&in, i))
            svc->setting_set(chosen, i, !in.set[i].on);
        break;
    }
    renew();
    if (r == ROW_MODS)
        then = open_list(MODS, in.nmods);
    else if (r >> 4 == 2)
        then = open_list(SETS, in.nset);
    return then;
}

/* Core's task. What core changed by itself - a save that failed, a module that runs now - is drawn when the menu is up:
 * the event is the firmware's own, and other states of the GUI do other things with it */
static void tick(void *ctx)
{
    (void)ctx;
#ifdef LIST_REGION
    hold_list();
#endif
    if (renew() && ok_state && gui_state() == ok_state)
        modpage_post(EVT_REFRESH, 0);
}

int ext_init(const omk_api *a, omk_mod *m, const omk_ext_api *t)
{
    const void *table;
    u32 size, i;
    int rc;

    if (!a || !t || a->version < 23 || a->size < sizeof(*a) || t->version < 1 || t->size < sizeof(*t))
        return -1;
    api = a;
    self = m;
    x = t;
    OMK_MODULE_KIND(api, self);
    if (api->svc_find(self, OMK_MODSW_SVC, OMK_MODSW_VERSION, &table, &size) || size < sizeof(omk_modsw)) {
        api->log(self, OMK_LOG_ERROR, "this core has no service " OMK_MODSW_SVC);
        return -2;
    }
    svc = table;
    renew();
    if (build() || plan())
        return -3;
    if (api->every(self, TICK_MS, tick, 0))
        return -4;
    rc = claim();
    if (rc) {
        api->log(self, OMK_LOG_ERROR, "the menu's words are not taken (%d)", rc);
        return -5;
    }
#ifdef LIST_REGION
    hold_list();
#endif
    api->log(self, OMK_LOG_INFO, "page %u of the Gear tab: %u rows, %u modules, %u words", NGEAR + 1, text.npage, in.nlist, nwords);
    for (i = 0; i < text.npage; i++)
        api->log(self, OMK_LOG_INFO, "row %u: %s", i, text.page[i]);
    return 0;
}
