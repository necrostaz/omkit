/* Core's sites in firmware memory, one list for the hook broker (omk_drv.h drv_core_site): every code site core jumps
 * from and every firmware table, record or pointer word core replaces, whether it is set at start, from a service's
 * module_init or later. The broker notes them all before the first extension loads, so no claim can take one, and the
 * census counts them.
 *
 * What is listed: what core patches - code, the firmware's tables and records, the pointers it replaces. What is not:
 * RAM state core sets the way the firmware itself does (an allocator's mode, a request entry, a setting through the
 * settings server); such memory is not the broker's to give out either (docs/platform/om5m2/memory.md, "What the broker
 * may change").
 *
 * Addresses are the cached alias (an uncached one less DRV_UNCACHED). A jump's length is every byte its trampoline stands
 * in for, not the DRV_JUMP_LEN bytes of the jump alone: whole instructions, up to where the trampoline goes back to (fw.ld's
 * *_back less the site). A jump of someone else's in that tail would be cut in two by the way back. Data is a range that
 * covers every word core may write there - a region may span it, a word in it is refused (omk_hook.h).
 * tests/test_sites.py checks the jump sites and their lengths against this platform's sources and fw.ld */
#include "omk_drv.h"

typedef struct {
    u32 addr, len;
} span_t;

#define J(a, len) {a, len}

static const span_t jumps[] = {
    /* drv.c: the event hooks (hooks[]), the power hooks (power_hooks[]), USB */
    J(0x602d7964, 5), J(0x60323a64, 6),
    J(0x6089e774, 5), J(0x601b3267, 6), J(0x6089e863, 5), J(0x60325f80, 7), J(0x60898419, 5),
    J(0x60d15549, 5),
    /* graindrv.c */
    J(0x603ecda1, 7), J(0x6036fc74, 5), J(0x603a5314, 5), J(0x6038a5d0, 6), J(0x6038a531, 6), J(0x6036fbbb, 5),
    /* import.c */
    J(0x6160a694, 6), J(0x6160a7b7, 6), J(0x6160a087, 6),
    /* ispdrv.c */
    J(0x603e8fba, 5), J(0x6037c519, 6),
    /* nddrv.c: Live ND, then the pictures' merge */
    J(0x6023c858, 10), J(0x6023bcc4, 5), J(0x6023c8c4, 6), J(0x6023c944, 6), J(0x6023dd27, 13),
    J(0x6067c8c9, 5), J(0x6067ceea, 5), J(0x6067cda6, 5), J(0x6067ce45, 5), J(0x604125b2, 8),
    /* pictprof.c: the shot, the allocator, live view, the Color Creator renderer, then row_hooks[] */
    J(0x602c8ad6, 5), J(0x60426675, 7), J(0x6034f966, 11), J(0x6033e131, 8), J(0x60ccf4f7, 7),
    J(0x60e49d6b, 10), J(0x60e4a1a2, 8), J(0x60e3ca64, 5), J(0x60e2c46a, 5), J(0x60e2c637, 8), J(0x60e4b043, 6),
    J(0x60e4b0b4, 6), J(0x60d52edb, 8), J(0x60e49d90, 6), J(0x60e4a5a4, 8), J(0x60e3caa4, 5), J(0x60e3c4b2, 12),
    /* pictprof.c: core.draw's whole-screen renderer and the dial hints */
    J(0x60ccfaa7, 7), J(0x60dad513, 5),
    /* ptp.c */
    J(0x614ba920, 6),
};

static const span_t data[] = {
    {0x61e3aee0, 4},                        /* dspdrv.c TABLE13: job 13's setter */
    {0x610c1740, 0x2c0},                    /* editor.c: the Color Creator layout's states, dial labels, pictograms,
                                               samples and the picture words after them (0x610c1740..0x610c1a00) */
    {0x6051485c, 16},                       /* nddrv.c REC_ND, REC_CP: the range records' values and size */
    {0x60515694, 16},
    {0x611943a4, 12},                       /* nddrv.c CP_ENTRY: the CP Button Settings screen's list and count */
    {0x610eaacc, 16 * (4 + 2)},             /* nddrv.c LV_LIST: the live view choices' pictures */
    {0x60bb6ad0, 40},                       /* pictprof.c UI_VT: the UI settings object's methods (+0..+36) */
    {0x604785a8, 4},                        /* pictprof.c AVAIL_SLOT: the handler of 111 */
    {0x61199b58, 12},                       /* pictprof.c LISTS: the colour tone list, its count, its entries */
    {0x611b7a60, 0x18},                     /* pictprof.c ITEM_LEVEL/VIVID/CURVE_KEY: the items' handlers */
    {0x611b7aa0, 8},                        /* pictprof.c ITEM_CC_KEY */
    {0x6119cee0, 8 * 32},                   /* pictprof.c COLUMN_TABLE: the item columns' jump table */
    {0x605756d0, 8 * 32},                   /* pictprof.c MF_TABLE: the methods of the picture modes */
    {0x610c3b64, 0x1104},                   /* pictprof.c SIGN_LIST, SHADE_VALUE, SHADE_ICON, SIGN_REC: the left column's
                                               sign lists, rectangles and layout records (0x610c3b64..0x610c4c68) */
    {0x611b4ce0, 4},                        /* pictprof.c REC_VIVID_PIC: item 5374's picture number */
    {0x611a0618, 0x400},                    /* pictprof.c row_tabs[]: the item switch tables 0x611a0618..0x611a0a18 */
    {0x611a0a98, 8 * 32},
    {0x611b79a8, 8 * 32},
    {0x611b7aa8, 8 * 16},
    {0x611b7b28, 8 * 32},
    {0x63435ccc, 4 * 17006},                /* pictprof.c, nddrv.c IMG_TABLE: the picture table's entries */
    {0x611b79f0, 8},                        /* pictprof.c ITEM_STRIP_KEY: the picture mode strip's handler (core.draw) */
    {0x6051cccc, 4},                        /* editor.c kt[]: mode 1's entry of the five drawing kind tables */
    {0x6051ccf8, 4},
    {0x6051cd24, 4},
    {0x6051cd50, 4},
    {0x6051cd7c, 4},
};

#define NJUMPS (sizeof(jumps) / sizeof(jumps[0]))
#define NDATA (sizeof(data) / sizeof(data[0]))

int drv_look_text_site(u32 k, u32 *addr);   /* pictprof.c: the look slots' names in the loaded string table */

int drv_core_site(u32 i, u32 *addr, u32 *len, u32 *kind)
{
    const span_t *s;
    int rc;

    if (i < NJUMPS) {
        s = &jumps[i];
        *kind = DRV_OP_JUMP;
    } else if (i - NJUMPS < NDATA) {
        s = &data[i - NJUMPS];
        *kind = DRV_OP_REGION;
    } else {                                /* the look slots' name entries move with the loaded language's table */
        rc = drv_look_text_site(i - NJUMPS - NDATA, addr);
        *len = 4;
        *kind = DRV_OP_REGION;
        return rc;
    }
    *addr = s->addr;
    *len = s->len;
    return 0;
}
