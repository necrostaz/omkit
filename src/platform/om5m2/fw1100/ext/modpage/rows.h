/* The texts of MODPAGE's rows, from the service core.modules: plain C, no firmware (tests/host/test_modpage.c) */
#ifndef ROWS_H
#define ROWS_H
#include "omk_modsw.h"

#define ROW_TEXT 40                         /* a row's text and its zero */
#define ROW_FIT 26                          /* characters a Gear row shows before the firmware clips it (emulator) */
#define LIST_MAX 16                         /* modules core takes (MOD_MAX) */
#define SET_MAX 8                           /* settings of a module at most (core) */
#define PAGE_MAX 5                          /* rows of the page at most: with a diagnostic */

/* The page's rows. Without switches to show: ROW_SAY, then the reason in the rows under it */
enum { ROW_SAY, ROW_START, ROW_CHOOSE, ROW_MODS, PAGE_ROWS };

typedef struct {
    const char *why;                        /* the service's: no switches to show */
    u32 state;                              /* the service's */
    u32 nlist;
    omk_modsw_row row[1 + LIST_MAX];        /* row 0: whether any module loads */
    u32 nmods, nset;
    u8 mods[LIST_MAX];                      /* the service's rows of the modules that have settings */
    omk_modsw_setting set[SET_MAX];         /* of the chosen one */
    char chosen[9];                         /* its name */
    u8 changed;                             /* a setting of any module is another at the next start */
} rows_in;

typedef struct {
    u32 npage;
    char page[PAGE_MAX][ROW_TEXT], list[LIST_MAX][ROW_TEXT], mods[LIST_MAX][ROW_TEXT], sets[SET_MAX][ROW_TEXT];
    char title[ROW_TEXT];                   /* of the settings: their module */
} rows_out;

/* Everything the rows say, from the service. in is the caller's memory; chosen: the service's row of the module whose
 * settings are shown, 0 - none yet */
void rows_read(const omk_modsw *svc, rows_in *in, u32 chosen);
void rows_text(const rows_in *in, rows_out *out);
/* 1 - OK does something on the row: it switches it, or opens the list */
int rows_page_ok(const rows_in *in, u32 row);
int rows_list_ok(const rows_in *in, u32 i);
int rows_set_ok(const rows_in *in, u32 i);
#endif
