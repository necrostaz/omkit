/* FILMLOOK: film looks in the picture mode screen (API 16). A stock picture mode of the strip -
 * the slot - becomes the film look: its editor column has one item, a rectangle with the preset's name, and the dials step
 * through the presets; live view and the pictures get the preset's ISP colour tables at once (API 13). The presets are the
 * .isp files (OMKit/docs/formats/isp.md) in OMKIT\FILMLOOK\ - 8.3 or long names - shown by the title in their header. The chosen preset and
 * whether the look is on are kept in the module's store and brought back at the next power-on.
 * The editors after the look's item change the chosen preset's values in a copy of its tables (edits.c),
 * the file is not touched. Shown, in this order (core's column): the Color + Level row of a black-and-white preset right
 * after the look's item (API 26), the tone curve, the lens item, the optics rows and the grain item last. edits.c also
 * holds the sectors' saturation (Color/Vivid), but it is not shown (show()), and such edits stored by earlier versions
 * are dropped at load. The edits of every preset are kept in the store by its file name and CRC (save_preset_edits); a
 * changed file drops them.
 *
 *   [modules]
 *   FILMLOOK = on
 *   [FILMLOOK]
 *   slot = ienhance        ; the stock picture mode the look replaces: ienhance, vivid, muted, portrait, monotone, underwater
 *   name = Film Look       ; the look's name in the UI, in place of the slot's (up to 23 characters)
 *   presets =              ; the files in this order (names without .ISP, comma separated); empty - every *.ISP
 *                          ; of the folder by name, at most 64 (more: a warning, the rest left out in the folder's order)
 *   scope = both           ; the ISP tables for: both (live view and pictures), stills, live (any case; another
 *                          ; value - a warning and both)
 *   art = on               ; the presets' cassette pictures; off - the rectangle with the name for every preset
 *   exif = off             ; on: the preset, its CRC and the frame's matrix into the JPEG's UserComment (debugging)
 *   save_preset_edits = on ; keep every preset's edits; off - an edit lasts while its preset stays chosen
 *   grain = on             ; API 17: the grain item (the tile and its strength, per preset; the column's last) when
 *                          ; core has grain tiles
 *   grain_tile =           ; the tile of a preset not edited yet: its container's name (CLASS400 or CLASS400.GRN);
 *                          ; empty - the first by name
 *   optics = on            ; API 20: the optics rows Bloom and Halation (strengths 0..5 per preset) after the lens item
 *   lens = on              ; API 21: the lens per preset (a type and its variant) when core has lens types
 *   lens_default =         ; the lens of a preset not edited: a type and its variant 1..4 (monocle,3); empty - Off
 *   favorites = 10         ; API 26: the favourites' slots, at most 20 (more: a warning and 20); 0 - no favourites
 *
 * The grain (core 1.15, API 17): core keeps the grain tiles (OMKIT\GRAIN\*.GRN) and puts the grain on the look's stills;
 * the grain item, the column's last, steps the tile (front dial) and the strength Off, Low, Med, High (rear dial), a long
 * OK turns it Off. Kept with the preset's edits (the tile by its file name); a preset without them: Off.
 * Colour grain (core 1.21, [grain] chroma in OMKIT.INI): never on a black-and-white preset - a Cb or Cr gain of 0, or the
 * rows of its matrix (with the edits: a black-and-white filter writes equal rows) within 2 of each other in every column
 * (omk_ispb.h; core applies the same rule to the block it gets). The log line of a preset says which it is.
 * The optics rows (API 20): Bloom and Halation, strengths 0 (off) .. 5 per preset, kept with its edits (EDITS_FORMAT 3;
 * older records: 0); a long OK on a row sets it to 0. Core keeps the chosen preset's strengths for the look's stills; the
 * effects themselves are core's optics layer ([optics] layer = on in OMKIT.INI; without it the rows are not shown).
 * The colour filter (API 26): the Color + Level row of a black-and-white preset (the block's rule, omk_ispb.h, on the
 * file's own block) - the rear dial the filter (none, Ye, Or, R, M, B, C, G, GY), the front dial its level 1..3, a long OK
 * no filter. The camera's filter matrix in front of the film: one row of luma weights y P F (P the preset's matrix, F
 * the filter's) in all three rows, so the frame stays black and white and the preset's curves and toning stay (edits.c).
 * Kept with the preset's edits (EDITS_FORMAT 5; older records: no filter). Core is told which presets are black and white
 * (look_flags) so that the row comes and goes at a dial's step at once.
 * The lens (API 21): a type core has (lens_list: monocle, kolosov, ...) and its variant Off or 1..4 per preset, kept with
 * its edits (EDITS_FORMAT 4; older records: not edited); a preset not edited takes lens_default. The lens item (front dial
 * the type, rear dial the variant, as the grain item) sends OMK_EDIT_LENS where the firmware has it; core keeps the
 * chosen preset's lens for the look's stills ([optics] lens = on and the lens tables on the card).
 * The favourites (API 26, favs.c): a slot is a snapshot of a preset with all its edits, not edited itself - added by INFO
 * on the look's item (the working set: the chosen preset with its own edits), removed by INFO on the favourites row (over
 * the look's item while there is a slot). A slot is an overlay: it is in force only while the cursor is on the row - the
 * cursor coming onto it, or a dial on it stopping, puts a slot in force (OMK_FAV_CHOSEN): its preset's tables with the
 * slot's edits, and the editors, grain, optics and lens of that state for the rows and the stills. It changes neither the
 * chosen preset (KEY_PRESET) nor any preset's edits; the cursor leaving the row (OMK_FAV_LEAVE) brings the working set
 * back as it was. With the cursor on the row at a menu's exit or a power-off the slot stays in force (KEY_FAVON, its
 * record: at power-on the tables are the slot's from the start, and core puts the cursor back on the row). The last slot
 * removed: the working set. Not added when every slot is taken or the same snapshot is there. The slots are kept in the
 * order they were added, in one store record; at the start a slot whose file is not among the presets or changed
 * (another CRC) is removed. Core gets, besides the slots, the slot equal to each preset with its edits now (match_of),
 * so a dial's step on the look's item shows the new preset's hint (Add or Added) at once; the module keeps a 32-bit
 * hash of each preset's record and of each slot in memory and compares the bytes only on a hash hit. The log names what
 * is in force: "favourite n in force: FILE", "working set back: preset N FILE"; EXIF (exif = on) the state in force.
 */
#include "omk_api.h"
#include "edits.h"
#include "favs.h"
#include "ispfile.h"
#include "omk_ispb.h"

#define KEY_ACTIVE 1                        /* u32: 1 - the look is on */
#define KEY_PRESET 2                        /* the chosen preset's file name with its terminator (13 bytes up to 1.0) */
#define KEY_FAVS 3                          /* API 26: the favourites, favs_t (FAVS_SIZE of its count) */
#define KEY_FAVON 4                         /* API 26: the favourite in force (the cursor on its row), its edit_rec; none -
                                               the working set */
#define KEY_EDIT 16                         /* KEY_EDIT + k (k < OMK_LOOK_MAX): one preset's edits, edit_rec */
#define RES_PICTURE 1                       /* id = OMK_LOOK_PIC_*: u16 w, u16 h, 4-bit meaning values */
#define PIC_MAX (4 + 64 * 60)
#define MAX_FILE 16384                      /* an OM5M2 .isp: 5.2 KB of tables, up to 6.3 KB of cassette picture */
#define TICK_MS 1                           /* the periodic call at every core loop (250 ms at most, sooner when woken) */
#define FAST_MS 41                          /* the ISP service takes an edit every 40 ms */
#define PART_CURVE (OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE)   /* the parts the curve editor needs */
#define PART_SECTORS 16
#define NAME 32

typedef struct {
    char file[OMK_NAME_MAX];                /* as on the card: 8.3 in upper case or the long name */
    char title[NAME];
    u32 crc;                                /* CRC-32 of the whole file: identifies it on the computer */
    edits_t e;                              /* the user's edits */
    u32 key;                                /* their store key, 0 - none */
    u8 mono;                                /* the file's own block is black and white (omk_ispb_mono): the filter row */
} preset;

#define EDIT_REC_V1 (OMK_NAME_MAX + 4 + EDITS_V1_SIZE)   /* a record of format 1 (FILMLOOK 1.3, 1.4): no grain */
/* A record of format 2 (78 bytes of fields, padded to 80 and stored zeroed) has the size of one of format 3: the optics
 * strengths sit in its padding, the format byte tells them apart. Format 4 adds the lens: 96 bytes */
#define EDIT_REC_V3 80
/* The store's size: the presets' edits, then the favourites' record (KEY_FAVS) for OMK_FAV_MAX slots - fixed, not by
 * the INI's favorites: the store file keeps its length whatever the key says (a smaller size with more data stored
 * would make core refuse both copies) */
#define STORE_SIZE (64 + OMK_LOOK_MAX * (8 + sizeof(edit_rec)) + 8 + FAVS_SIZE(OMK_FAV_MAX) + 8 + sizeof(edit_rec))

enum { NOTHING, APPLY, STOCK };

static const omk_api *api;
static omk_mod *self;
static omk_store *store;
static preset *presets;
static const char *names[OMK_LOOK_MAX];
static u32 count, current, active, pending, exif, edits_save, edits_warned;
static u32 edit_only, applied_ms;           /* pending is the editors' only (a fast change); when the tables went last */
/* The file being read. A static of the module, not a block from api->alloc: the module's own data is reached through
 * the cache (like its code), a block of the arena is not, and every file is read here and summed twice (its sections,
 * then the whole). Only the core task touches it (module_init, tick, the look's events) */
static u8 buf[MAX_FILE];
/* The chosen preset's ISPB block and the block with the edits: statics for the same reason - every edit copies base to
 * work, changes work and core sums and checks it, 20 KB of reads and writes a dial click that took about 12 ms in blocks
 * of the arena. Word aligned and ISPB_SIZE is a multiple of 4: copied by words (copy_block). Core task only */
static u8 base[ISPB_SIZE] __attribute__((aligned(4)));
static u8 work[ISPB_SIZE] __attribute__((aligned(4)));
static u32 base_of = 0xffffffffu;           /* the preset whose block base holds */
static u32 fresh;                           /* the preset's "on" line is owed (apply): its block is new in base */
static u32 arts_on, arts;                   /* art = on; the cassette pictures core took */
static u32 keys_used[2];                    /* the store keys KEY_EDIT + k taken */
static int same(const char *a, const char *b);
static char (*tiles)[13];                   /* the grain tiles core has (their container files), API 17 */
static u32 ntiles, tile_default;
static u32 optics_on;                       /* API 20: the optics rows shown (optics = on) */
static u32 filter_on;                       /* API 26: the filter row of the black-and-white presets (core took look_flags) */
static u32 filter_said;                     /* the preset whose filter refusal was logged + 1 (once a preset) */
static char (*ltypes)[OMK_LENS_NAME];       /* API 21: the lens types core has */
static u32 nltypes;                         /* ... how many (0 - no lens) */
static char lcodes[OMK_LENS_TYPES][OMK_LENS_CODE];   /* API 26: their short codes for the summary ("So"); "" - none */
static s32 ldef_type = -1;                  /* lens_default: its type (-1 none) and variant */
static u32 ldef_v;
static favs_t *favs;                        /* API 26: the favourites (favorites > 0, core took look_favs); 0 - off */
static u32 fav_max, fav_last;               /* the slots the user may fill; the one chosen last (0 - none) */
/* The slot in force, 1..favs->count, 0 - the working set (the preset `current` with its own edits). A slot is an overlay
 * (the owner, 2026-12-14): in force only while the cursor is on the favourites row (OMK_FAV_CHOSEN .. OMK_FAV_LEAVE),
 * it changes neither `current` nor any preset's edits; kept in the store (KEY_FAVON) for a power-off on the row */
static u32 fav_on;
static u32 fav_gone;                        /* the slot in force removed: its tables stay until CHOSEN or LEAVE */
static omk_look_favs fav_out;               /* what core was given last (look_favs again only when it changes) */
/* Each preset's record as favs_rec makes it (file, CRC, edits): its hash, and the slot equal to it now (match_of, 0 none).
 * In memory only: made at favs_init, the table again at an add or a removal, a preset's cell at its edit (fav_cell) */
static u32 fav_ph[OMK_LOOK_MAX];
static u8 fav_mo[OMK_LOOK_MAX];
static int favs_publish(void);
static void fav_cell(u32 k);
static u32 preset_of(const char *file);

/* What is in force: the working set - the chosen preset with its own edits - or, while a favourite is (fav_on), the
 * slot's preset with the slot's edits, the preset's own left as they are: t is filled then. *k: its preset (count -
 * none); 0 - no preset */
static const preset *live(preset *t, u32 *k)
{
    u32 i;

    if (favs && fav_on && fav_on <= favs->count && (i = preset_of(favs->slot[fav_on - 1].file)) < count) {
        *t = presets[i];
        t->e = favs->slot[fav_on - 1].e;
        *k = i;
        return t;
    }
    *k = current;
    return current < count ? &presets[current] : 0;
}

/* The grain tile of a preset: the number of its container, -1 - its file is gone */
static s32 tile_of(const preset *p)
{
    u32 i;

    if (!p->e.tile[0])
        return ntiles ? (s32)tile_default : -1;
    for (i = 0; i < ntiles && !same(tiles[i], p->e.tile); i++)
        ;
    return i < ntiles ? (s32)i : -1;
}

/* The grain in force (live) to core: the grain item shows it, the look's stills get it */
static void grain_publish(void)
{
    preset t;
    const preset *p;
    u32 k;
    int rc;

    if (!ntiles || !(p = live(&t, &k)))
        return;
    rc = api->look_grain(self, k, tile_of(p), p->e.grain);
    if (rc)
        api->log(self, OMK_LOG_WARN, "grain not given to core, code %d", rc);
}

/* A preset's lens: its type (the number in ltypes, -1 none, -2 a type core does not have: its table gone from the card)
 * and variant (0 for -1 and -2); not edited - lens_default */
static s32 lens_of(const preset *p, u32 *v)
{
    u32 i;

    if (!p->e.lens[0]) {
        *v = ldef_type >= 0 ? ldef_v : 0;
        return ldef_type;
    }
    for (i = 0; i < nltypes && !same(ltypes[i], p->e.lens); i++)
        ;
    *v = i < nltypes ? p->e.lens_v : 0;
    return i < nltypes ? (s32)i : p->e.lens_v ? -2 : -1;
}

/* The lens in force (live) to core: the item shows it, the look's stills get it */
static void lens_publish(void)
{
    preset lt;
    const preset *p;
    u32 v = 0, k;
    s32 t;
    int rc;

    if (!nltypes || !(p = live(&lt, &k)))
        return;
    t = lens_of(p, &v);
    if (t == -2) {                          /* asked for, not on the card: core refuses it at the stills (the flag) */
        api->log(self, OMK_LOG_WARN, "preset %u: lens %s not on the card: the stills without it", k + 1, p->e.lens);
        rc = api->look_lens(self, k, OMK_LENS_ABSENT, p->e.lens_v);
    } else {
        rc = api->look_lens(self, k, t < 0 ? 0 : (u32)t, t < 0 ? 0 : v);
    }
    if (rc)
        api->log(self, OMK_LOG_WARN, "lens not given to core, code %d", rc);
}

/* The optics strengths in force (live) to core: the rows show them, core keeps them for the look's stills. all: every
 * preset's own first - the rows keep each preset's and show them at once when a dial chooses it (the column is drawn
 * in that step, before the preset's apply); core keeps the last ones given as the chosen preset's, so those go last (a
 * slot's in force: its own too, then the slot's) */
static void optics_publish(u32 all)
{
    preset t;
    const preset *p;
    u32 i, k;
    int rc;

    if (!optics_on || !(p = live(&t, &k)))
        return;
    for (i = 0; all && i < count; i++)
        if (i != k || p != &presets[k])
            api->look_optics(self, i, presets[i].e.optics, OMK_OPTICS_ROWS);
    rc = api->look_optics(self, k, p->e.optics, OMK_OPTICS_ROWS);
    if (rc && rc != -3)                     /* -3: [optics] layer = off - core has said so once at its start */
        api->log(self, OMK_LOG_WARN, "optics strengths not given to core, code %d", rc);
}

static u32 get16(const u8 *p)
{
    return p[0] | p[1] << 8;
}

/* The file into buf: bytes read, 0 - cannot open */
static u32 load(const char *file)
{
    omk_file *f = api->file_open(self, file, "r");
    u32 n;

    if (!f)
        return 0;
    n = api->file_read(f, buf, MAX_FILE);
    api->file_close(f);
    return n;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* Names compare without case, as the card does */
static int cmp(const char *a, const char *b)
{
    while (*a && upper(*a) == upper(*b))
        a++, b++;
    return (u8)upper(*a) - (u8)upper(*b);
}

static int same(const char *a, const char *b)
{
    return !cmp(a, b);
}

static u32 slen(const char *s)
{
    u32 n = 0;

    while (s[n])
        n++;
    return n;
}

static void copy(char *d, const char *s, u32 max)
{
    u32 i;

    for (i = 0; i + 1 < max && s[i]; i++)
        d[i] = s[i];
    for (; i < max; i++)                    /* the rest zero: a record's bytes are its state (the favourites compare them) */
        d[i] = 0;
}

/* n bytes from s to d: by words when both are word aligned (base and work always are; a block inside the file buffer only
 * if its section happens to start so), by bytes otherwise - the same bytes either way */
static void copy_block(u8 *d, const u8 *s, u32 n)
{
    u32 i = 0;

    if (!(((uptr)d | (uptr)s) & 3))
        for (; i + 4 <= n; i += 4)
            *(u32 *)(void *)(d + i) = *(const u32 *)(const void *)(s + i);
    for (; i < n; i++)
        d[i] = s[i];
}

/* One preset from its file, read once: checked, its title and CRC kept, its cassette picture (the CANI section; art = on)
 * handed to core while the file is still in buf - the look's service must be taken by now (look_enable). A preset
 * without a picture, or with one core refuses (it logs why), shows the rectangle with its name. 1 added, 0 not */
static int add(const char *file)
{
    const u8 *ispb, *cani;
    const char *why;
    preset *p;
    u32 n, i, ispb_n, cani_n;

    if (count >= OMK_LOOK_MAX) {
        api->log(self, OMK_LOG_WARN, "%s: more than %u presets, skipped", file, OMK_LOOK_MAX);
        return 0;
    }
    for (i = 0; i < count; i++)
        if (same(presets[i].file, file))
            return 0;
    n = load(file);
    if (!n) {
        api->log(self, OMK_LOG_WARN, "%s: cannot open (in OMKIT\\FILMLOOK\\)", file);
        return 0;
    }
    why = n >= MAX_FILE ? "larger than an .isp can be" : isp_check(buf, n, &ispb, &ispb_n, &cani, &cani_n);
    if (why) {
        api->log(self, OMK_LOG_WARN, "%s: %s, skipped", file, why);
        return 0;
    }
    p = &presets[count];
    copy(p->file, file, sizeof(p->file));
    for (i = 0; i < NAME - 1 && buf[ISP_TITLE + i]; i++)
        p->title[i] = buf[ISP_TITLE + i] >= 32 && buf[ISP_TITLE + i] < 127 ? (char)buf[ISP_TITLE + i] : '?';
    p->title[i] = 0;
    if (!i)
        copy(p->title, file, NAME);
    p->crc = isp_crc32(0, buf, n);
    p->mono = ispb_n == ISPB_SIZE && omk_ispb_mono(ispb) ? 1 : 0;   /* the block without edits (the file read anyway) */
    names[count] = p->title;
    if (arts_on && cani && !api->look_art(self, count, cani, cani_n))   /* the entry's number is its place in the list */
        arts++;
    count++;
    OMK_LOG_D(api, self, "preset %u: %s '%s', %u bytes, CRC %08x", count, p->file, p->title, n, p->crc);
    return 1;
}

/* Every .ISP of the module folder, in the order of their names */
static void scan_folder(void)
{
    char (*files)[OMK_NAME_MAX] = api->alloc(self, (OMK_LOOK_MAX + 1) * OMK_NAME_MAX), t[OMK_NAME_MAX];
    u32 n, i, j;

    if (!files)
        return;
    n = api->file_list_long(self, "*.ISP", files, OMK_LOOK_MAX + 1);   /* one more: to know there are too many */
    if (n > OMK_LOOK_MAX) {
        api->log(self, OMK_LOG_WARN, "more than %u .ISP files in OMKIT\\FILMLOOK\\: the first %u in the folder's order are "
                 "listed, the rest left out", OMK_LOOK_MAX, OMK_LOOK_MAX);
        n = OMK_LOOK_MAX;
    }
    for (i = 1; i < n; i++)                 /* insertion sort without case: a few dozen names */
        for (j = i; j > 0 && cmp(files[j - 1], files[j]) > 0; j--) {
            copy(t, files[j], OMK_NAME_MAX);
            copy(files[j], files[j - 1], OMK_NAME_MAX);
            copy(files[j - 1], t, OMK_NAME_MAX);
        }
    for (i = 0; i < n; i++)
        add(files[i]);
    api->free(self, files);
}

/* The next name of `presets = A, B, C` as a file name (A.ISP) into file; *list moves past it. 1, or 0 at the end */
static int next_listed(const char **list, char *file)
{
    const char *l = *list;
    u32 k = 0;

    while (*l && !k) {
        while (*l == ' ' || *l == ',')
            l++;
        for (; *l && *l != ',' && k < OMK_NAME_MAX - 5; l++)
            file[k++] = *l;
        while (*l && *l != ',')
            l++;
        while (k && file[k - 1] == ' ')     /* a name may have spaces inside, not at its ends */
            k--;
    }
    *list = l;
    if (!k)
        return 0;
    file[k++] = '.';
    file[k++] = 'I';
    file[k++] = 'S';
    file[k++] = 'P';
    file[k] = 0;
    return 1;
}

/* presets = A, B, C: those files in that order; otherwise every .ISP of the folder, by name */
static void scan(void)
{
    const char *list = api->cfg_str(self, "presets", "");
    char file[OMK_NAME_MAX];

    if (list[0]) {
        while (next_listed(&list, file))
            add(file);
        return;
    }
    scan_folder();
}

/* 1 - the file is one the list will have: with `presets =` given, one of its names (any file otherwise) */
static int listed(const char *name)
{
    const char *list = api->cfg_str(self, "presets", "");
    char file[OMK_NAME_MAX];

    if (!list[0])
        return 1;
    while (next_listed(&list, file))
        if (same(file, name))
            return 1;
    return 0;
}

/* exif = on: the preset, its edits and the look's matrix (Q7 rows) into the UserComment of the pictures (117 characters at
 * most). The frame's own matrix S+80 is known only when its job runs: core logs it ("isp: look matrix") */
#define TEXT_MAX 160                        /* the text is built here, then cut to the 117 characters UserComment holds */
#define EXIF_MAX 117

static u32 put_str(char *o, u32 k, const char *t)
{
    while (*t && k < TEXT_MAX - 1)
        o[k++] = *t++;
    return k;
}

static u32 put_num(char *o, u32 k, s32 v, u32 hex)
{
    char d[12];
    u32 n = 0, u = v < 0 && !hex ? (u32)-v : (u32)v;

    if (v < 0 && !hex && k < TEXT_MAX - 1)
        o[k++] = '-';
    do {
        d[n++] = "0123456789abcdef"[u % (hex ? 16 : 10)];
        u /= hex ? 16 : 10;
    } while (u || (hex && n < 8));
    while (n && k < TEXT_MAX - 1)
        o[k++] = d[--n];
    return k;
}

/* "FILMLOOK <file> CRC <crc> [E [t=Sh,Mid,Hi] [v=12 shifts] [l=filter,level] [g=tile,strength] [o=bloom,halation]]
 * [F <matrix by rows>] '<title>'": the edits
 * right after the CRC, so a long name cuts the matrix or the title rather than them; a text cut to EXIF_MAX ends in '~' */
static void exif_text(const u8 *ispb)
{
    char t[TEXT_MAX];
    u32 k = 0, i;
    preset pt;
    const preset *p = live(&pt, &i);        /* what is in force: a favourite's preset and edits while one is */

    if (!exif || !p)
        return;
    k = put_str(t, k, "FILMLOOK ");
    for (i = 0; p->file[i] && k < TEXT_MAX - 1; i++)     /* the fields are split at spaces: none in the name */
        t[k++] = p->file[i] == ' ' ? '_' : p->file[i];
    k = put_str(t, k, " CRC ");
    k = put_num(t, k, (s32)p->crc, 1);
    if (edits_changed(&p->e)) {  /* the edits: the model gets them too */
        k = put_str(t, k, " E");
        if (p->e.tone[0] || p->e.tone[1] || p->e.tone[2])
            for (i = 0; i < 3; i++) {
                k = put_str(t, k, i ? "," : " t=");
                k = put_num(t, k, p->e.tone[i], 0);
            }
        if (p->e.vivid_set)
            for (i = 0; i < 12; i++) {      /* all 12 shifts in order */
                k = put_str(t, k, i ? "," : " v=");
                k = put_num(t, k, p->e.vivid[i], 0);
            }
        if (p->e.filter) {
            k = put_str(t, k, " l=");
            k = put_num(t, k, p->e.filter, 0);
            k = put_str(t, k, ",");
            k = put_num(t, k, p->e.level, 0);
        }
        if (p->e.grain && tile_of(p) >= 0) {  /* the grain: its container (without .GRN) and strength */
            k = put_str(t, k, " g=");
            for (i = 0; tiles[tile_of(p)][i] && tiles[tile_of(p)][i] != '.' && k < TEXT_MAX - 1; i++)
                t[k++] = tiles[tile_of(p)][i];
            k = put_str(t, k, ",");
            k = put_num(t, k, p->e.grain, 0);
        }
        if (p->e.optics[OMK_OPTICS_BLOOM] || p->e.optics[OMK_OPTICS_HALATION]) {   /* the optics rows' strengths */
            k = put_str(t, k, " o=");
            k = put_num(t, k, p->e.optics[OMK_OPTICS_BLOOM], 0);
            k = put_str(t, k, ",");
            k = put_num(t, k, p->e.optics[OMK_OPTICS_HALATION], 0);
        }
    }
    if (nltypes) {                          /* the lens (edited or the default), when not Off */
        u32 v;
        s32 lt = lens_of(p, &v);

        if (lt >= 0 && v) {
            k = put_str(t, k, " L=");
            k = put_str(t, k, ltypes[lt]);
            k = put_str(t, k, ",");
            k = put_num(t, k, (s32)v, 0);
        }
    }
    if (ispb && (get16(ispb + 2) & 1)) {    /* the matrix present */
        k = put_str(t, k, " F");
        for (i = 0; i < 9; i++) {
            k = put_str(t, k, i % 3 ? "," : " ");
            k = put_num(t, k, (s16)get16(ispb + 8 + 2 * i), 0);
        }
    }
    k = put_str(t, k, " '");
    k = put_str(t, k, p->title);
    k = put_str(t, k, "'");
    if (k > EXIF_MAX) {
        k = EXIF_MAX;
        t[k - 1] = '~';
    }
    t[k] = 0;
    api->exif_comment(self, t);
}

/* What the editors show for the state in force (its block in base, the edited one in work): the working set's, a
 * favourite's while one is in force (the owner: the rows show what the shot gets) */
static void show(void)
{
    omk_look_edits st;
    preset t;
    const preset *p;
    u32 parts = get16(base + OMK_ISPB_PRESENT), groups = 0, k;
    int rc;

    if (!(p = live(&t, &k)))
        return;

    /* an editor only where it can act: the curve needs the gamma and the tone; the filter row a black-and-white preset
     * (the file's own block, as core was told by look_flags). Color/Vivid is taken out until one scheme for the sector
     * editors (with hue and luminosity) is decided; edits.c keeps its arithmetic */
    if ((parts & PART_CURVE) == PART_CURVE)
        groups |= 1u << OMK_EDIT_TONE;
    if (filter_on && p->mono)
        groups |= 1u << OMK_EDIT_LEVEL;     /* API 26: the Color + Level row (with core before 26: Color/Level on 5374) */
    if (ntiles)
        groups |= 1u << OMK_EDIT_GRAIN;     /* the grain item: whatever the preset */
    if (optics_on)
        groups |= 1u << OMK_EDIT_OPTICS;    /* the optics rows: whatever the preset */
    if (nltypes)
        groups |= 1u << OMK_EDIT_LENS;      /* the lens item: whatever the preset */
    if (favs)
        groups |= 1u << OMK_EDIT_FAV;       /* the favourites' hints and row */

    edits_show(base, work, &p->e, groups, &st);
    st.entry = k;
    rc = api->look_edits(self, &st);
    if (rc && groups && !edits_warned) {
        edits_warned = 1;
        api->log(self, OMK_LOG_WARN, "the editors are not shown, code %d", rc);
    }
}

/* What became of the chosen preset's filter (edits_apply), told once a preset: a matrix the filter cannot take (a log
 * line of the release), a colour preset's filter (a record made before its file was replaced: a debug line) */
static void filter_told(int rc, u32 k)
{
    if (rc == EDITS_FILTER_ON)              /* a debug build: the row written, for a check against the host model */
        OMK_LOG_D(api, self, "preset %u: filter row %d %d %d", k + 1, (s16)omk_ispb_u16(work, OMK_ISPB_MATRIX),
                  (s16)omk_ispb_u16(work, OMK_ISPB_MATRIX + 2), (s16)omk_ispb_u16(work, OMK_ISPB_MATRIX + 4));
    if (rc != EDITS_FILTER_COLOUR && rc != EDITS_FILTER_RANGE) {
        if (rc == EDITS_FILTER_NONE && filter_said == k + 1)
            filter_said = 0;
        return;
    }
    if (filter_said == k + 1)
        return;
    filter_said = k + 1;
    if (rc == EDITS_FILTER_RANGE)
        api->log(self, OMK_LOG_WARN, "%s: filter not applied: matrix out of range", presets[k].file);
    else
        OMK_LOG_D(api, self, "%s: filter not applied: a colour preset", presets[k].file);
}

/* The tables in force, with their edits, to the ISP service: the chosen preset's (the working set), or a favourite's
 * preset with the slot's edits while one is in force (live). A preset's block is read from the card once, when it comes
 * into force (at power-on restore_early has read it already); an edit only changes the copy. The preset's "on" line
 * (fresh) is kept over a refusal as too soon (-2), when the tables go at a later tick. 0, or the service's code (-2: too
 * soon, again at the next tick) */
static int apply(void)
{
    const u8 *ispb;
    const char *why;
    preset t;
    const preset *p;
    u32 n, ispb_n, k;
    int rc;

    if (!(p = live(&t, &k)))
        return -1;
    if (base_of != k) {
        n = load(p->file);
        why = !n ? "cannot open" : n >= MAX_FILE ? "too large" : isp_check(buf, n, &ispb, &ispb_n, 0, 0);
        if (!why && ispb_n != ISPB_SIZE)
            why = "the ISPB section is not of the OM5M2 layout";
        if (why) {
            api->log(self, OMK_LOG_ERROR, "%s: %s, the camera's own tables stay", p->file, why);
            return -1;
        }
        copy_block(base, ispb, ISPB_SIZE);
        base_of = k;
        fresh = 1;
    }
    copy_block(work, base, ISPB_SIZE);
    {
        edits_t e = p->e;

        if (!filter_on)                     /* no row to take it off: a stored filter waits for one */
            e.filter = e.level = 0;
        filter_told(edits_apply(work, &e), k);
    }
    rc = api->isp_override(self, work, ISPB_SIZE);
    if (rc == -2)
        return rc;
    if (rc)
        api->log(self, OMK_LOG_ERROR, "%s: tables refused, code %d", p->file, rc);
    else if (fresh)
        api->log(self, OMK_LOG_INFO, "preset %u '%s' (%s, CRC %08x) on%s%s, %s", k + 1, p->title, p->file, p->crc,
                 edits_changed(&p->e) ? ", edited" : "", p == &presets[k] ? "" : ", a favourite's edits",
                 edits_mono(work) ? "black and white (no colour grain)" : "colour");
    fresh = 0;                              /* told, or refused for good (logged above) */
    if (!rc) {
        exif_text(work);
        show();
        grain_publish();
        optics_publish(0);
        lens_publish();
        favs_publish();
    }
    return rc;
}

/* A preset's edits into the store, or out of it when there are none left. Every change: the store writes the file a few
 * seconds after the last one */
static void save_edits(u32 i)
{
    preset *p = &presets[i];
    edit_rec r;
    u32 k, j;

    fav_cell(i);                            /* every edit of a preset comes here: its hash and match_of anew */
    if (!store || !edits_save)
        return;
    if (!edits_changed(&p->e)) {
        if (p->key) {
            api->store_del(store, (u16)p->key);
            keys_used[(p->key - KEY_EDIT) / 32] &= ~(1u << (p->key - KEY_EDIT) % 32);
            p->key = 0;
        }
        return;
    }
    if (!p->key) {
        for (k = 0; k < OMK_LOOK_MAX && keys_used[k / 32] >> k % 32 & 1; k++)
            ;
        if (k == OMK_LOOK_MAX) {            /* every key taken: one of them by a file that is not on the card now
                                               (load_edits keeps such records) - the first of those gives way */
            for (k = 0; k < OMK_LOOK_MAX; k++) {
                for (j = 0; j < count && presets[j].key != KEY_EDIT + k; j++)
                    ;
                if (j == count)
                    break;
            }
            if (k == OMK_LOOK_MAX) {
                api->log(self, OMK_LOG_WARN, "%s: no room for its edits in the store", p->file);
                return;
            }
            api->store_del(store, (u16)(KEY_EDIT + k));
            api->log(self, OMK_LOG_INFO, "%s: its edits take the place of a preset's that is not on the card", p->file);
        }
        keys_used[k / 32] |= 1u << k % 32;
        p->key = KEY_EDIT + k;
    }
    favs_rec(&r, p->file, p->crc, &p->e);   /* the record goes to the card whole: no stack bytes after the name's end or
                                               in the padding */
    if (api->store_set(store, (u16)p->key, &r, sizeof(r), OMK_STORE_PERSIST))
        api->log(self, OMK_LOG_WARN, "%s: edits not stored", p->file);
}

/* The record of store key KEY_EDIT + k into r: 1, or 0 - none there (or not a record of this layout or of format 1) */
static int rec_get(u32 k, edit_rec *r)
{
    u32 i;
    int n;

    for (i = 0; i < sizeof(*r); i++)
        ((u8 *)r)[i] = 0;
    n = api->store_get(store, (u16)(KEY_EDIT + k), r, sizeof(*r));
    if (n != (int)sizeof(*r) && !(n == EDIT_REC_V3 && r->e.format >= 2 && r->e.format <= 3) &&
        !(n == EDIT_REC_V1 && r->e.format == 1))
        return 0;                           /* format 1 (no grain): its fields as they are, the grain 0 - Off; formats 2
                                               and 3: no lens (the bytes past them zero) - not edited */
    if (r->e.format < 5)                    /* formats 1..4: the filter of an earlier meaning (taken out at load since
                                               FILMLOOK 1.4) - none */
        r->e.filter = r->e.level = 0;
    if (r->e.format < 4) {
        for (i = 0; i < LENS_TYPE; i++)
            r->e.lens[i] = 0;
        r->e.lens_v = 0;
    }
    if (r->e.format < 3)                    /* formats 1, 2: no optics strengths (2: the padding there) - 0, off */
        for (i = 0; i < OMK_OPTICS_ROWS; i++)
            r->e.optics[i] = 0;
    r->file[sizeof(r->file) - 1] = 0;
    return 1;
}

/* A record's edits as they are taken: what the editors can set - a damaged record must not go further */
static void rec_clean(edits_t *e)
{
    u32 n;

    e->tile[GRAIN_FILE - 1] = 0;
    if (e->grain > 3)
        e->grain = 0;
    for (n = 0; n < 3; n++)
        e->tone[n] = e->tone[n] < -7 ? -7 : e->tone[n] > 7 ? 7 : e->tone[n];
    for (n = 0; n < OMK_OPTICS_ROWS; n++)
        if (e->optics[n] > OMK_OPTICS_MAX)
            e->optics[n] = 0;
    e->lens[LENS_TYPE - 1] = 0;
    if (e->lens_v > OMK_LENS_VARIANTS)
        e->lens_v = 0;
    if (e->filter > 8)
        e->filter = 0;
    if (!e->filter)
        e->level = 0;
    else if (e->level < 1 || e->level > 3)
        e->level = 2;
    edits_canon(e);                         /* records stored by earlier builds: names' tails, padding */
}

/* The stored edits back: by the file name, if the file is the same (CRC); a changed file drops them. Records of files not
 * on the card now stay (the preset may come back), until save_edits needs a key and none is free */
static void load_edits(void)
{
    edit_rec r;
    u32 k, i, got = 0;

    for (k = 0; k < OMK_LOOK_MAX; k++) {
        if (!rec_get(k, &r))
            continue;
        keys_used[k / 32] |= 1u << k % 32;
        for (i = 0; i < count && !same(presets[i].file, r.file); i++)
            ;
        if (i == count)
            continue;
        if (r.e.format < 1 || r.e.format > EDITS_FORMAT) {    /* FILMLOOK 1.2 kept Color/Vivid as values in place of the
                                                                   preset's (format 0) */
            api->log(self, OMK_LOG_INFO, "%s: edits of an older FILMLOOK dropped", presets[i].file);
            api->store_del(store, (u16)(KEY_EDIT + k));
            keys_used[k / 32] &= ~(1u << k % 32);
            continue;
        }
        if (r.crc != presets[i].crc) {
            api->log(self, OMK_LOG_INFO, "%s: the file changed, its edits dropped", presets[i].file);
            api->store_del(store, (u16)(KEY_EDIT + k));
            keys_used[k / 32] &= ~(1u << k % 32);
            continue;
        }
        rec_clean(&r.e);
        presets[i].e = r.e;
        presets[i].key = KEY_EDIT + k;
        if (edits_changed(&r.e) & 1u << OMK_EDIT_VIVID) {   /* the editor taken out (see show) */
            edits_reset(&presets[i].e, OMK_EDIT_VIVID);
            api->log(self, OMK_LOG_INFO, "%s: Color/Vivid edits dropped", presets[i].file);
            save_edits(i);
            if (!presets[i].key)
                continue;
        }
        got++;
    }
    if (got)
        api->log(self, OMK_LOG_INFO, "edits of %u presets restored", got);
}

/* Power-on, the look was on: the stored preset's tables to the ISP service before the other presets are read (a few
 * dozen files, about a second) - a picture taken meanwhile has the look's colours. Only what does not need the list: the
 * look on (core checks the stored picture mode) and the tables with the preset's stored edits; the entry, the editors'
 * values, the grain and the EXIF text follow at the first tick, as ever (apply). The file is read once more by scan()
 * with all the others: one open, and add() stays the only place a preset comes from. Anything wrong here (the file gone
 * or damaged, not in `presets =`) is left to the usual way after the list: this function reports nothing then.
 * look_tried / look_rc: look_set was called here, and its answer - module_init does not ask twice */
static u32 look_tried, early, early_crc;    /* early: the tables of early_file (its CRC early_crc) are in force */
static int look_rc;
static char early_file[OMK_NAME_MAX];

static void restore_early(const char *saved)
{
    const u8 *ispb;
    edit_rec r, f;
    edits_t e;
    u32 n, k, ispb_n, fav = 0;

    /* a favourite in force at power-off (the cursor on its row, KEY_FAVON): its preset with its edits, not the working
     * set's - the slot is checked against the list after it (fav_restore), apply() puts any difference right */
    if (store && api->version >= 26 && api->store_get(store, KEY_FAVON, &f, sizeof(f)) == (int)sizeof(f) &&
        f.e.format == EDITS_FORMAT) {
        f.file[sizeof(f.file) - 1] = 0;
        fav = f.file[0] && listed(f.file);
    }
    if (fav)
        saved = f.file;
    if (!saved[0] || !listed(saved))
        return;
    copy(early_file, saved, OMK_NAME_MAX);
    n = load(saved);
    if (!n || n >= MAX_FILE || isp_check(buf, n, &ispb, &ispb_n, 0, 0) || ispb_n != ISPB_SIZE)
        return;
    look_tried = 1;
    look_rc = api->look_set(self, 1);
    if (look_rc)                            /* the picture mode was changed without OMKit: said after the list */
        return;
    early_crc = isp_crc32(0, buf, n);
    copy_block(base, ispb, ISPB_SIZE);
    copy_block(work, base, ISPB_SIZE);
    for (n = 0; n < sizeof(e); n++)
        ((u8 *)&e)[n] = 0;
    /* the preset's edits as load_edits will take them: the same file (name and CRC), a format still read, without the
     * editor taken out. Should the two ever differ, apply() puts it right at the first tick */
    for (k = 0; !fav && store && edits_save && k < OMK_LOOK_MAX; k++)
        if (rec_get(k, &r) && same(r.file, saved) && r.crc == early_crc && r.e.format >= 1 && r.e.format <= EDITS_FORMAT) {
            rec_clean(&r.e);
            e = r.e;
            edits_reset(&e, OMK_EDIT_VIVID);
            if (api->version < 26)          /* no filter row (apply() asks filter_on, known later) */
                e.filter = e.level = 0;
        }
    if (fav && f.crc == early_crc) {
        rec_clean(&f.e);
        e = f.e;
    }
    edits_apply(work, &e);
    if (api->isp_override(self, work, ISPB_SIZE))   /* core logs a refusal; apply() tries again and says more */
        return;
    early = 1;
    api->log(self, OMK_LOG_INFO, "%s (CRC %08x): its tables are on, before the presets are read", saved, early_crc);
}

static void remember(void)
{
    if (!store)
        return;
    api->store_set(store, KEY_ACTIVE, &active, sizeof(active), OMK_STORE_PERSIST);
    if (current < count)
        api->store_set(store, KEY_PRESET, presets[current].file, slen(presets[current].file) + 1, OMK_STORE_PERSIST);
}

/* ---- the favourites (API 26) ---- */
static u32 preset_of(const char *file)      /* its index, count - none */
{
    u32 i;

    for (i = 0; i < count && !same(presets[i].file, file); i++)
        ;
    return i;
}

/* The summary of preset i with edits e: the values in effect - the defaults resolved, what is off or not shown left out */
static void fav_sum(u32 i, const edits_t *e, char *out)
{
    favs_sum_in in;
    preset t;
    s32 lt;
    u32 v = 0;

    t.e = *e;
    lt = nltypes ? lens_of(&t, &v) : -1;
    in.lens = lt >= 0 ? v : 0;
    in.code = lt >= 0 ? lcodes[lt] : 0;
    in.bloom = optics_on ? e->optics[OMK_OPTICS_BLOOM] : 0;
    in.halation = optics_on ? e->optics[OMK_OPTICS_HALATION] : 0;
    in.grain = ntiles && tile_of(&t) >= 0 ? e->grain : 0;
    in.filter = filter_on && i < count && presets[i].mono ? e->filter : 0;
    in.level = e->level;
    in.curve = edits_changed(e) >> OMK_EDIT_TONE & 1;
    favs_sum(out, &in);
}

/* Preset k's cell after its edits changed: its record's hash anew, the slot equal to it (hash first, the bytes on a hit) */
static void fav_cell(u32 k)
{
    edit_rec r;

    if (!favs || k >= count)
        return;
    favs_rec(&r, presets[k].file, presets[k].crc, &presets[k].e);
    fav_ph[k] = favs_hash(&r);
    fav_mo[k] = (u8)favs_find_h(favs, &r, fav_ph[k]);
}

/* The whole match_of after the slots changed (an add, a removal), from the presets' hashes kept: a preset's record is
 * made and compared only when a slot has its hash */
static void fav_table(void)
{
    edit_rec r;
    u32 k, i;

    for (k = 0; k < count; k++) {
        for (i = 0; i < favs->count && favs->hash[i] != fav_ph[k]; i++)
            ;
        fav_mo[k] = 0;
        if (i < favs->count) {
            favs_rec(&r, presets[k].file, presets[k].crc, &presets[k].e);
            fav_mo[k] = (u8)favs_find_h(favs, &r, fav_ph[k]);
        }
    }
}

/* The slots to core: the row, its summaries and the hints (match: the chosen preset as it is now; match_of: every
 * preset's, for a dial's step). Only when it changed: apply() and the edits that go without one (grain, optics, lens)
 * call it at every edit, so the hints follow the edits. 0, or core's code */
static int favs_publish(void)
{
    omk_look_favs o;
    u32 i, k, n;
    int rc;

    if (!favs)
        return 0;
    for (i = 0; i < sizeof(o); i++)
        ((u8 *)&o)[i] = 0;
    o.count = favs->count;
    o.max = (u8)fav_max;
    o.last = fav_last <= favs->count ? (u8)fav_last : 0;
    o.on = fav_on <= favs->count ? (u8)fav_on : 0;
    for (k = 0; k < count; k++)
        o.match_of[k] = fav_mo[k];
    if (o.on)
        o.match = o.on;                     /* the look's state is the slot in force */
    else if (current < count)
        o.match = fav_mo[current];
    for (i = 0; i < favs->count; i++) {
        k = preset_of(favs->slot[i].file);  /* there: favs_init and favs_add keep only slots of the presets */
        o.slot[i].entry = (u8)(k < count ? k : 0);
        for (n = 0; n < OMK_OPTICS_ROWS; n++)
            o.slot[i].optics[n] = favs->slot[i].e.optics[n];
        fav_sum(k, &favs->slot[i].e, o.slot[i].sum);
    }
    for (i = 0; i < sizeof(o) && ((u8 *)&o)[i] == ((u8 *)&fav_out)[i]; i++)
        ;
    if (i == sizeof(o))
        return 0;
    rc = api->look_favs(self, &o);
    if (!rc)
        fav_out = o;
    else
        api->log(self, OMK_LOG_WARN, "favourites not given to core, code %d", rc);
    return rc;
}

static void favs_store(void)
{
    int rc = favs->count ? api->store_set(store, KEY_FAVS, favs, FAVS_SIZE(favs->count), OMK_STORE_PERSIST) :
             api->store_del(store, KEY_FAVS);

    if (rc && favs->count)
        api->log(self, OMK_LOG_WARN, "favourites not stored");
}

/* The working set back (OMK_FAV_LEAVE: the cursor left the favourites row, or the slot in force was the last one removed;
 * or an event of the working set while a slot was in force - the cursor has left the row then): no slot in force, none
 * stored; the slot's preset gets its own optics
 * strengths in core's rows again (the slot's were given as its). The tables at the next apply. 1 - a slot was in force */
static int fav_back(void)
{
    preset t;
    u32 k = count;

    if (!fav_on && !fav_gone)
        return 0;
    if (fav_on)
        live(&t, &k);
    fav_on = fav_gone = 0;
    if (store)
        api->store_del(store, KEY_FAVON);
    if (optics_on && k < count && k != current)
        api->look_optics(self, k, presets[k].e.optics, OMK_OPTICS_ROWS);
    if (current < count)
        api->log(self, OMK_LOG_INFO, "working set back: preset %u %s", current + 1, presets[current].file);
    return 1;
}

/* An OMK_EDIT_FAV event: 1 - the state in force changed (apply it), 0 - nothing more to do. A slot is an overlay (the
 * owner, 2026-12-14): choosing one puts it in force while the cursor is on its row, with neither the chosen preset nor
 * any preset's edits changed; the cursor leaving the row brings the working set back */
static int fav_event(u32 arg)
{
    s32 v = OMK_EDIT_VALUE_OF(arg);
    char sum[OMK_FAV_SUM];
    edit_rec r;
    u32 k;
    int n;

    switch (OMK_EDIT_INDEX_OF(arg)) {
    case OMK_FAV_CHOSEN:
        if (v < 1 || v > favs->count || preset_of(favs->slot[v - 1].file) >= count)
            return 0;
        fav_on = fav_last = (u32)v;
        fav_gone = 0;
        if (store && api->store_set(store, KEY_FAVON, &favs->slot[v - 1], sizeof(edit_rec), OMK_STORE_PERSIST))
            api->log(self, OMK_LOG_WARN, "the favourite in force not stored");
        api->log(self, OMK_LOG_INFO, "favourite %d in force: %s", v, favs->slot[v - 1].file);
        break;
    case OMK_FAV_LEAVE:                     /* the tables of the working set in any case: a removal of the slot in force
                                               left them as they were */
        fav_back();
        favs_publish();
        return 1;
    case OMK_FAV_ADD:                       /* value: the entry the UI shows (its OMK_LOOK_ENTRY may come later) */
        k = v >= 0 && (u32)v < count ? (u32)v : current;
        if (k >= count)
            return 0;
        favs_rec(&r, presets[k].file, presets[k].crc, &presets[k].e);
        n = favs_add(favs, &r, fav_max);
        if (!n) {
            api->log(self, OMK_LOG_INFO, "favourites full (%u), not added", fav_max);
        } else if (n < 0) {
            api->log(self, OMK_LOG_INFO, "already favourite %d", -n);
        } else {
            favs_store();
            fav_table();
            fav_sum(k, &presets[k].e, sum);
            api->log(self, OMK_LOG_INFO, "favourite %d added: %s (%s)", n, presets[k].file, sum[0] ? sum : "no edits");
        }
        break;
    case OMK_FAV_REMOVE:
        if (v < 1 || !favs_remove(favs, (u32)v))
            return 0;
        fav_last = favs_shift(fav_last, (u32)v);    /* the same slot, shifted; core puts the one after it in force with
                                                       its own event (OMK_FAV_CHOSEN), or the working set back with the
                                                       last one gone (OMK_FAV_LEAVE): the tables wait for it */
        if (fav_on == (u32)v) {             /* its tables in force until the next slot or the working set */
            fav_gone = 1;
            if (store)
                api->store_del(store, KEY_FAVON);
        }
        fav_on = favs_shift(fav_on, (u32)v);
        favs_store();
        fav_table();
        api->log(self, OMK_LOG_INFO, "favourite %d removed, %u left", v, favs->count);
        break;
    default:
        return 0;
    }
    favs_publish();
    return OMK_EDIT_INDEX_OF(arg) == OMK_FAV_CHOSEN;
}

/* Power-on: the favourite in force at power-off (KEY_FAVON: the cursor was on its row) - in force again if a slot is
 * still that record (checked as the slots are); else the working set, the record dropped */
static void fav_restore(void)
{
    edit_rec r, q;
    u32 i = 0;

    if (api->store_get(store, KEY_FAVON, &q, sizeof(q)) != (int)sizeof(q))
        return;
    q.file[sizeof(q.file) - 1] = 0;
    if (q.e.format == EDITS_FORMAT) {       /* as the slots were checked (rec_clean), made again as favs_rec makes one */
        rec_clean(&q.e);
        favs_rec(&r, q.file, q.crc, &q.e);
        i = favs_find(favs, &r);
    }
    if (i) {
        fav_on = fav_last = i;
        return;
    }
    api->store_del(store, KEY_FAVON);
    api->log(self, OMK_LOG_INFO, "the favourite in force at power-off is not among the slots: the working set");
}

/* After look_list: the favourites from the store, each slot checked against the presets - a file not among them (gone,
 * or left out by `presets =`) or changed (another CRC) removes its slot, as the presets' edits; with `favorites` lowered
 * below the slots kept, the last ones added are removed. Then the row to core: a core without it (-2) leaves the
 * favourites off and the store as it is */
static void favs_init(int list_rc)
{
    int want, n, rc;
    u32 i, k, no, dropped = 0, changed = 0;

    want = api->cfg_int(self, "favorites", FAVS_DEFAULT);
    if (api->version < 26 || api->size < sizeof(*api) || list_rc || !count || want <= 0 || !store) {
        api->log(self, OMK_LOG_INFO, "favourites: %s", api->version < 26 ? "core before API 26" :
                 want <= 0 ? "off (favorites = 0)" : !store ? "no store" : "no presets");
        if (store)
            api->store_del(store, KEY_FAVON);   /* no row to be on: the working set (the slots stay) */
        return;
    }
    if (want > OMK_FAV_MAX) {
        api->log(self, OMK_LOG_WARN, "favorites = %d: at most %u", want, OMK_FAV_MAX);
        want = OMK_FAV_MAX;
    }
    favs = api->alloc(self, sizeof(*favs));
    if (!favs)
        return;
    for (i = 0; i < sizeof(*favs); i++)
        ((u8 *)favs)[i] = 0;
    fav_max = (u32)want;
    n = api->store_get(store, KEY_FAVS, favs, FAVS_SIZE(OMK_FAV_MAX));   /* the record: not the hashes after it */
    if (n > 0 && !favs_take(favs, n, &dropped) && !dropped && n != FAVS_HEAD) {
        api->log(self, OMK_LOG_WARN, "favourites: the stored list is damaged, dropped");
        changed = 1;
    }
    if (n <= 0)
        favs->count = 0;
    favs->format = FAVS_FORMAT;
    if (dropped) {
        api->log(self, OMK_LOG_INFO, "favourites: %u of another format dropped", dropped);
        changed = 1;
    }
    for (i = 0, no = 1; i < favs->count; no++) {
        k = preset_of(favs->slot[i].file);
        if (k == count || favs->slot[i].crc != presets[k].crc) {
            api->log(self, OMK_LOG_INFO, "favourite %u: %s %s, removed", no, favs->slot[i].file, k == count ?
                     "not among the presets" : "changed");
            favs_remove(favs, i + 1);
            changed = 1;
            continue;
        }
        rec_clean(&favs->slot[i].e);
        i++;
    }
    if (favs->count > fav_max) {            /* favorites lowered: the first ones added stay */
        api->log(self, OMK_LOG_INFO, "favourites: %u beyond favorites = %u, removed", favs->count - fav_max, fav_max);
        while (favs->count > fav_max)
            favs_remove(favs, favs->count);
        changed = 1;
    }
    favs_rehash(favs);                      /* the slots as checked (rec_clean changed them in place) */
    for (k = 0; k < count; k++)
        fav_cell(k);
    fav_restore();
    rc = favs_publish();
    if (rc) {
        api->log(self, OMK_LOG_WARN, "favourites not available, code %d", rc);
        api->free(self, favs);
        favs = 0;
        return;
    }
    if (changed)
        favs_store();
    api->log(self, OMK_LOG_INFO, "favourites: %u of %u restored", favs->count, fav_max);
    if (fav_on)                             /* core keeps the cursor on the row, or answers OMK_FAV_LEAVE */
        api->log(self, OMK_LOG_INFO, "favourite %u in force: %s (the cursor on its row at power-off)", fav_on,
                 favs->slot[fav_on - 1].file);
}

/* Core task, about every TICK_MS: what the events asked for */
static void tick(void *ctx)
{
    u32 since;
    int rc;

    (void)ctx;
    if (pending == NOTHING)
        return;
    /* An edit sooner than FAST_MS after the tables went last: the ISP service would refuse it as too soon (-2), so the
     * wait comes first and the tables are built and given once - not built, refused, and built again after the wait.
     * The edit goes 40 ms after the one before, not at the next loop */
    if (pending == APPLY && edit_only) {
        since = api->ms() - applied_ms;
        if (since < FAST_MS)
            api->sleep(FAST_MS - since);
    }
    rc = pending == APPLY ? apply() : api->isp_override(self, 0, 0);
    if (rc != -2) {
        if (pending == STOCK && exif)
            api->exif_comment(self, 0);     /* not while the look's tables are still on the pictures (-2) */
        pending = NOTHING;
        edit_only = 0;
        applied_ms = api->ms();
    }
}

/* The user chose the look, left it, or a dial chose another preset (core task) */
static void on_look(u32 event, u32 arg, void *ctx)
{
    (void)ctx;
    switch (event) {
    case OMK_LOOK_ON:
        edit_only = 0;
        active = 1;
        current = arg < count ? arg : 0;
        pending = count ? APPLY : NOTHING;
        api->log(self, OMK_LOG_INFO, "look on, preset %u of %u", current + 1, count);
        break;
    case OMK_LOOK_OFF:
        active = 0;
        pending = STOCK;
        api->log(self, OMK_LOG_INFO, "look off");
        break;
    case OMK_LOOK_ENTRY:                    /* a dial on the look's item: the working set's preset (a slot never sends
                                               one; a slot still in force here - the cursor has left its row) */
        if (arg < count) {
            fav_back();
            if (!edits_save && current < count && arg != current) {
                edits_reset(&presets[current].e, OMK_EDIT_GROUPS);    /* an edit lasts while its preset stays chosen */
                fav_cell(current);
                optics_publish(0);          /* the rows keep its strengths (now 0) for a dial's way back to it */
            }
            current = arg;
            pending = APPLY;
            edit_only = 0;
        }
        break;
    case OMK_LOOK_EDIT:                     /* one or many in a row: applied once, at the tick after them. Color/Vivid
                                               is not shown (see show) */
        if (OMK_EDIT_GROUP_OF(arg) != OMK_EDIT_FAV && fav_back()) {
            edit_only = 0;                  /* an edit of the working set with a slot in force: the cursor has left the
                                               favourites row (its OMK_FAV_LEAVE lost) - the working set's tables */
            pending = APPLY;
            favs_publish();
        }
        if (current < count && OMK_EDIT_GROUP_OF(arg) == OMK_EDIT_GRAIN && ntiles) {
            preset *p = &presets[current];
            s32 v = OMK_EDIT_VALUE_OF(arg);

            if (OMK_EDIT_INDEX_OF(arg) == 0 && v >= 0 && (u32)v < ntiles)
                copy(p->e.tile, tiles[v], GRAIN_FILE);
            else if (OMK_EDIT_INDEX_OF(arg) == 1 && v >= 0 && v <= 3)
                p->e.grain = (u8)v;
            else
                return;
            api->log(self, OMK_LOG_INFO, "preset %u: grain %s, strength %u", current + 1, tile_of(p) >= 0 ?
                     tiles[tile_of(p)] : "(none)", p->e.grain);
            save_edits(current);
            grain_publish();
            favs_publish();             /* match: no apply() follows this edit */
            if (base_of == current)
                exif_text(work);
            return;
        }
        if (optics_on && current < count && OMK_EDIT_GROUP_OF(arg) == OMK_EDIT_OPTICS) {
            preset *p = &presets[current];
            s32 v = OMK_EDIT_VALUE_OF(arg);
            u32 i = OMK_EDIT_INDEX_OF(arg);

            if (i >= OMK_OPTICS_ROWS || v < 0 || v > OMK_OPTICS_MAX || p->e.optics[i] == (u8)v)
                return;
            p->e.optics[i] = (u8)v;
            api->log(self, OMK_LOG_INFO, "preset %u: %s %d", current + 1, i == OMK_OPTICS_BLOOM ? "bloom" : "halation", v);
            save_edits(current);
            optics_publish(0);
            favs_publish();
            if (base_of == current)
                exif_text(work);
            return;
        }
        if (current < count && OMK_EDIT_GROUP_OF(arg) == OMK_EDIT_LENS && nltypes) {
            preset *p = &presets[current];
            s32 v = OMK_EDIT_VALUE_OF(arg), lt;
            u32 cv;

            lt = lens_of(p, &cv);
            if (OMK_EDIT_INDEX_OF(arg) == 0 && v >= 0 && (u32)v < nltypes)
                lt = v;                     /* the type: its variant kept */
            else if (OMK_EDIT_INDEX_OF(arg) == 1 && v >= 0 && v <= OMK_LENS_VARIANTS)
                cv = (u32)v;                /* the variant of the type shown (a long OK: Off) */
            else
                return;
            if (lt < 0)
                lt = 0;                     /* its type is gone from core: the first one */
            copy(p->e.lens, ltypes[lt], LENS_TYPE);   /* an edit names the type: the default no longer applies */
            p->e.lens_v = (u8)cv;
            api->log(self, OMK_LOG_INFO, "preset %u: lens %s, variant %u", current + 1, ltypes[lt], cv);
            save_edits(current);
            lens_publish();
            favs_publish();
            if (base_of == current)
                exif_text(work);
            return;
        }
        if (filter_on && current < count && OMK_EDIT_GROUP_OF(arg) == OMK_EDIT_LEVEL) {
            static const char *const fname[9] = {"none", "Ye", "Or", "R", "G", "GY", "M", "B", "C"};
            preset *p = &presets[current];

            if (!p->mono || !edits_event(&p->e, arg))
                return;                     /* a colour preset has no row: an event of the one before, dropped */
            api->log(self, OMK_LOG_INFO, "preset %u: filter %s, level %u", current + 1, fname[p->e.filter < 9 ?
                     p->e.filter : 0], p->e.filter ? p->e.level : 0u);
            save_edits(current);
            if (pending == NOTHING)
                edit_only = 1;
            pending = APPLY;
            return;
        }
        if (favs && OMK_EDIT_GROUP_OF(arg) == OMK_EDIT_FAV) {
            if (!fav_event(arg) || !active)
                return;                     /* the look off meanwhile: the state is kept right, its tables come with
                                               OMK_LOOK_ON */
            edit_only = 0;
            pending = APPLY;
            tick(0);                        /* a slot in force or the working set back: applied at once (the working
                                               preset and its edits stay as stored: nothing to remember) */
            return;
        }
        if (current >= count || OMK_EDIT_GROUP_OF(arg) != OMK_EDIT_TONE ||
            !edits_event(&presets[current].e, arg))
            return;
        save_edits(current);
        if (pending == NOTHING)
            edit_only = 1;
        pending = APPLY;
        return;
    default:
        return;
    }
    remember();
    tick(0);                                /* at once if the ISP service takes it now, otherwise at the next tick */
}

/* API 26: which presets are black and white (their file's block) to core, so that the UI shows their filter row at a
 * dial's step at once; the row is then shown for them (show). Not with a list core refused */
static void filter_init(int list_rc)
{
    u8 flags[OMK_LOOK_MAX];
    u32 i, n = 0;
    int rc;

    if (api->version < 26 || api->size < sizeof(*api) || list_rc || !count) {
        api->log(self, OMK_LOG_INFO, "filter row: %s", api->version < 26 ? "core before API 26" : "no presets");
        return;
    }
    for (i = 0; i < count; i++) {
        flags[i] = presets[i].mono ? OMK_LOOK_FLAG_MONO : 0;
        n += presets[i].mono;
    }
    rc = api->look_flags(self, flags, count);
    if (rc) {
        api->log(self, OMK_LOG_WARN, "filter row not available, code %d", rc);
        return;
    }
    filter_on = 1;
    api->log(self, OMK_LOG_INFO, "filter row: on, %u black-and-white presets", n);
}

/* The grain tiles core has (API 17): the grain item and the look's grain; the default tile of a preset not edited */
static void grain_init(void)
{
    const char *def;
    char want[GRAIN_FILE];
    u32 i, k;

    if (api->version < 17 || !api->cfg_bool(self, "grain", 1)) {
        api->log(self, OMK_LOG_INFO, "grain: %s", api->version < 17 ? "core before API 17" : "off (grain = off)");
        return;
    }
    tiles = api->alloc(self, OMK_GRAIN_TILES * 13);
    if (!tiles)
        return;
    ntiles = api->grain_list(self, tiles, OMK_GRAIN_TILES);
    if (!ntiles) {
        api->log(self, OMK_LOG_INFO, "grain: no tiles from core");
        return;
    }
    def = api->cfg_str(self, "grain_tile", "");
    for (k = 0; def[k] && def[k] != '.' && k < 8; k++)
        want[k] = def[k];
    want[k] = 0;
    for (i = 0; k && i < ntiles; i++) {     /* by the base name, with or without .GRN */
        for (k = 0; want[k] && upper(want[k]) == upper(tiles[i][k]); k++)
            ;
        if (!want[k] && tiles[i][k] == '.')
            break;
        k = 1;
    }
    tile_default = def[0] && i < ntiles ? i : 0;
    if (def[0] && i == ntiles)
        api->log(self, OMK_LOG_WARN, "grain_tile = %s: no such tile, the first one is the default", def);
    api->log(self, OMK_LOG_INFO, "grain: %u tiles, the default %s", ntiles, tiles[tile_default]);
}

/* The lens types core has (API 21) and the default lens of a preset not edited (lens_default = type,variant) */
static void lens_init(void)
{
    const char *def;
    char want[OMK_LENS_NAME];
    u32 i, k;

    if (api->version < 21 || api->size < sizeof(*api) || !api->cfg_bool(self, "lens", 1)) {
        api->log(self, OMK_LOG_INFO, "lens: %s", api->version < 21 ? "core before API 21" : "off (lens)");
        return;
    }
    ltypes = api->alloc(self, OMK_LENS_TYPES * OMK_LENS_NAME);
    if (!ltypes)
        return;
    nltypes = api->lens_list(self, ltypes, OMK_LENS_TYPES);
    if (!nltypes) {
        api->log(self, OMK_LOG_INFO, "lens: no lens types from core");
        return;
    }
    if (api->version >= 26 && api->lens_codes(self, lcodes, OMK_LENS_TYPES) != nltypes)
        api->log(self, OMK_LOG_WARN, "lens: no codes from core: the favourites' summary shows the lens as L and its variant");
    def = api->cfg_str(self, "lens_default", "");
    for (k = 0; def[k] && def[k] != ',' && k < OMK_LENS_NAME - 1; k++)
        want[k] = def[k];
    want[k] = 0;
    for (i = 0; want[0] && i < nltypes && !same(ltypes[i], want); i++)
        ;
    if (want[0] && i < nltypes && def[k] == ',' && def[k + 1] >= '1' && def[k + 1] <= '0' + OMK_LENS_VARIANTS &&
        !def[k + 2]) {
        ldef_type = (s32)i;
        ldef_v = (u32)(def[k + 1] - '0');
    } else if (def[0]) {
        api->log(self, OMK_LOG_WARN, "lens_default = %s: not a type of core and a variant 1..%u - Off", def,
                 OMK_LENS_VARIANTS);
    }
    api->log(self, OMK_LOG_INFO, "lens: %u types (the first %s), a preset not edited: %s", nltypes, ltypes[0],
             ldef_type >= 0 ? ltypes[ldef_type] : "Off");
}

/* One picture from the module file to core. 1 set, 0 none in the file, -1 refused */
static int load_picture(u32 pic, u8 *px)
{
    u32 w, h, size, rw, rh;
    int rc;

    if (api->look_picture_size(pic, &w, &h))
        return 0;
    api->res(self, RES_PICTURE, pic, &size);
    if (!size)
        return 0;
    if (size < 4 || size > PIC_MAX || api->res_read(self, RES_PICTURE, pic, 0, px, size) != size)
        return -1;
    rw = px[0] | px[1] << 8;
    rh = px[2] | px[3] << 8;
    if (size != 4 + (rw + 1) / 2 * rh || rh != h || rw > w) {
        api->log(self, OMK_LOG_WARN, "picture %u: %u x %u in the file, the camera takes %u x %u", pic, rw, rh, w, h);
        return -1;
    }
    rc = api->look_picture(self, pic, rw, rh, px + 4);
    return rc ? -1 : 1;
}

static void load_pictures(void)
{
    u8 *px = api->alloc(self, PIC_MAX);
    u32 pic, set = 0, missing = 0, failed = 0;
    int r;

    if (!px)
        return;
    for (pic = 0; pic < OMK_LOOK_PICTURES; pic++) {
        r = load_picture(pic, px);
        set += r > 0;
        missing += r == 0;
        failed += r < 0;
    }
    api->free(self, px);
    if (failed)
        api->log(self, OMK_LOG_WARN, "%u pictures set, %u not in the module file, %u failed", set, missing, failed);
    else
        OMK_LOG_D(api, self, "%u pictures set, %u not in the module file, %u failed", set, missing, failed);
}

/* The order: the store and the two services first (their hooks go in at isp_scope and look_enable), so that a look that
 * was on at power-off gets its tables at once (restore_early) and the presets' cassette pictures can go to core while
 * each file is read (add); then the presets, their stored edits, the grain tiles, the pictures and the list */
int module_init(const omk_api *a, omk_mod *m)
{
    char saved[OMK_NAME_MAX];
    const char *slot, *sc;
    u32 scope, i;
    int rc;

    if (a->version < 16 || a->size < sizeof(*a))
        return 1;
    api = a;
    self = m;
    OMK_MODULE_KIND(api, self);
    presets = api->alloc(self, OMK_LOOK_MAX * sizeof(preset));
    if (!presets)
        return 2;
    for (i = 0; i < OMK_LOOK_MAX * sizeof(preset); i++)
        ((u8 *)presets)[i] = 0;
    edits_save = api->cfg_bool(self, "save_preset_edits", 1);
    arts_on = api->cfg_bool(self, "art", 1);   /* art = off: the rectangle with the name for every preset */
    store = api->store_open(self, STORE_SIZE);
    saved[0] = 0;
    if (store) {
        api->store_get(store, KEY_ACTIVE, &active, sizeof(active));
        if (api->store_get(store, KEY_PRESET, saved, sizeof(saved)) > 0)
            saved[sizeof(saved) - 1] = 0;
        else
            saved[0] = 0;
    }
    sc = api->cfg_str(self, "scope", "both");
    scope = same(sc, "stills") ? OMK_ISP_STILLS : same(sc, "live") ? OMK_ISP_LIVE : OMK_ISP_LIVE | OMK_ISP_STILLS;
    if (!same(sc, "stills") && !same(sc, "live") && !same(sc, "both"))
        api->log(self, OMK_LOG_WARN, "scope = %s: not both, stills or live - both", sc);
    rc = api->isp_scope(self, scope);       /* the first call of the ISP service: its hooks go in now */
    if (rc) {
        api->log(self, OMK_LOG_ERROR, "the ISP service is not available, code %d (another module may hold it)", rc);
        return 3;
    }
    slot = api->cfg_str(self, "slot", "ienhance");
    rc = api->look_enable(self, slot, on_look, 0);
    if (rc) {
        api->log(self, OMK_LOG_ERROR, "the film look is not available in slot %s, code %d", slot, rc);
        return 4;
    }
    if (active)
        restore_early(saved);
    scan();
    api->log(self, count ? OMK_LOG_INFO : OMK_LOG_WARN, "%u presets in OMKIT\\FILMLOOK\\", count);
    if (arts_on)
        api->log(self, OMK_LOG_INFO, "%u cassette pictures, %u presets without one", arts, count - arts);
    else
        api->log(self, OMK_LOG_INFO, "art = off: no cassette pictures");
    for (i = 0; i < count; i++) {
        if (same(presets[i].file, saved))
            current = i;
        if (early && same(presets[i].file, early_file) && presets[i].crc == early_crc) {
            base_of = i;                    /* base holds this preset's block already: apply() does not read the file */
            fresh = 1;
        }
    }
    if (store && edits_save)
        load_edits();
    grain_init();
    optics_on = api->version >= 20 && api->cfg_bool(self, "optics", 1);
    api->log(self, OMK_LOG_INFO, "optics rows: %s", optics_on ? "on" : api->version < 20 ? "core before API 20" :
             "off (optics = off)");
    lens_init();
    load_pictures();
    rc = api->look_name(self, api->cfg_str(self, "name", "Film Look"));
    if (rc)
        api->log(self, OMK_LOG_WARN, "the look's name not set, code %d", rc);
    exif = api->cfg_bool(self, "exif", 0);
    rc = api->look_list(self, names, count, current);
    if (rc)
        api->log(self, OMK_LOG_WARN, "presets not given to the editor, code %d", rc);
    filter_init(rc);
    optics_publish(1);                      /* now, not at the first apply: the column the UI builds when the user steps
                                               onto the look has the optics rows only once core has had their values.
                                               Before favs_init: every preset's own strengths, before a slot in force
                                               (core shows a slot's as such, never as its preset's own) */
    favs_init(rc);
    if (active && count) {
        rc = look_tried ? look_rc : api->look_set(self, 1);
        if (rc) {                           /* the picture mode was changed without OMKit: the look is off */
            api->log(self, OMK_LOG_INFO, "look not restored, code %d", rc);
            active = 0;
            remember();
        } else if (look_tried && !api->look_get()) {
            /* on since restore_early, and off again by now: the user left the look in the picture mode screen while the
             * presets were read. No event comes for it (the list above took the look's state as seen) */
            api->log(self, OMK_LOG_INFO, "look turned off while the presets were read");
            active = 0;
            pending = early ? STOCK : NOTHING;
            remember();
        } else {
            pending = APPLY;
            api->log(self, OMK_LOG_INFO, "look restored, preset %u '%s'", current + 1, presets[current].title);
        }
    } else if (active) {
        if (look_tried && !look_rc)         /* on since restore_early, and no preset made it into the list */
            api->look_set(self, 0);
        pending = early ? STOCK : NOTHING;
        active = 0;
        remember();
    }
    api->every(self, TICK_MS, tick, 0);
    return 0;
}
