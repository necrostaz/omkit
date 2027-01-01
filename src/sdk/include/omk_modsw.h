/* The service "core.modules" (core, version 2): the switches of [modules] in OMKIT.INI, and since version 2 the settings
 * that the running modules name for a menu page (res/settings.txt, docs/modules.md). A change is for
 * the next start: nothing is loaded or unloaded in this run. Core saves it by itself, 1.5 s after the last change (at the
 * latest 12 s after the first), or at the power-off; there is nothing for the page to save or to discard.
 * The first save on a card makes the journal, and that is not done at a power-off: with the camera switched off before it,
 * the choice is lost.
 * Found with svc_find(self, OMK_MODSW_SVC, OMK_MODSW_VERSION, ...). Any task on CPU 0; no call touches the card or waits.
 *
 * count(): rows. Row 0 is `enabled` of [modules] (whether any module loads), the others are the modules named there, in
 *   the file's order. 0: the section cannot be shown, why() says why in words.
 * why(out): 0, *out the reason in words; -1 there are rows, *out is left alone.
 * row(i, out): 0, or -1 no such row.
 * set(i, on): the row's switch at the next start. 0; -1 no such row, or no switch to set (row.fixed), or no save can be
 *   made in this run (state).
 * state(out): 0, *out: bits 0-7 OMK_MODSW_* below 256, the reason no save can be made (0 none; core puts the choices back
 *   to what the card has); OMK_MODSW_PENDING; OMK_MODSW_FAILED; bits 16-31 a count that goes up when core itself changed a
 *   row or these bits: the page on the screen is old then
 * settings(i): version 2. How many settings row i has, 0 or more; -1 no such row. Only a module that runs has any: they
 *   are in its file, and come as the modules load, after the extensions.
 * setting(i, j, out): 0, or -1 no such setting.
 * setting_set(i, j, on): as set(), for the line of the setting in the module's own section */
#ifndef OMK_MODSW_H
#define OMK_MODSW_H
#include "omk_types.h"

#define OMK_MODSW_SVC "core.modules"
#define OMK_MODSW_VERSION 2

/* Why no save can be made in this run. OMK_MODSW_CHANGED: the next start sorts it out; the others are to be put right on a
 * computer */
enum {
    OMK_MODSW_OK,
    OMK_MODSW_NONE,                         /* no OMKIT.INI was read, or an empty one */
    OMK_MODSW_LONG,                         /* longer than the 8 KB core reads */
    OMK_MODSW_SWITCH,                       /* a switch in it is not on, off or another word for them */
    OMK_MODSW_CHANGED                       /* changed on the card since the start */
};
#define OMK_MODSW_BLOCK(state) ((state) & 0xff)
#define OMK_MODSW_PENDING 0x100             /* the card is not sure to have the choices yet */
#define OMK_MODSW_FAILED 0x200              /* ... and will not be soon: the card is away or the tries failed */
#define OMK_MODSW_NEWS(state) ((state) >> 16)

typedef struct {
    char name[9];                           /* in upper case; row 0: "ENABLED" */
    u8 on;                                  /* the choice: at the next start */
    u8 start;                               /* as this start read it */
    u8 fixed;                               /* 1 - no line in the file to set (row 0 without one: on) */
    u8 runs;                                /* 1 - the module runs now */
} omk_modsw_row;

/* Why a setting cannot be changed in the camera: core changes a word in OMKIT.INI, it adds no line */
enum { OMK_MODSW_SETTABLE, OMK_MODSW_NO_LINE, OMK_MODSW_ODD };   /* ODD: the word is neither on nor off */

typedef struct {
    char key[16], label[20];
    u8 on, start;                           /* as in omk_modsw_row; without a line, or with an odd word, the default */
    u8 fixed;                               /* OMK_MODSW_SETTABLE and so on */
    u8 reserved;
} omk_modsw_setting;

/* A newer version adds functions at the end and changes none of these */
typedef struct {
    u32 version, size;
    int (*count)(void);
    int (*why)(const char **out);
    int (*row)(u32 i, omk_modsw_row *out);
    int (*set)(u32 i, int on);
    int (*state)(u32 *out);
    /* version 2 */
    int (*settings)(u32 i);
    int (*setting)(u32 i, u32 j, omk_modsw_setting *out);
    int (*setting_set)(u32 i, u32 j, int on);
} omk_modsw;

#endif
