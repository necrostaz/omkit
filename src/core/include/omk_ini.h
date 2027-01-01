/* The switches of OMKIT.INI set by core for the next start (ini.c), and a save the power cut short finished at the next
 * start. The file is rewritten in place, the same length, after its new text is in a journal on the card. */
#ifndef OMK_INI_H
#define OMK_INI_H

#include "omk_types.h"

/* Why core makes no save in this run (ini_block); a failure that another try may get past is none of these */
enum {
    INI_OK,
    INI_NONE,                               /* no OMKIT.INI was read, or an empty one */
    INI_LONG,                               /* longer than core reads */
    INI_SWITCH,                             /* a switch in it is not one of cfg_bool's words */
    INI_CHANGED,                            /* not the file the start read: the next start reads the new one */
    INI_BLOCKS
};

void ini_start(void);                       /* cfg_load, before the file is read: a save the power cut short is finished */

/* value: the switch's word in the config table (cfg_str), on: what it is to be */
typedef struct {
    const char *value;
    int on;
} ini_switch;
#define INI_SWITCHES 17                     /* at most so many in one save */

/* The switches written to OMKIT.INI on the card, for the next start; the config table stays as it is. One task at a time,
 * one that may use the card: the core task while the camera leaves the card alone, or the card-off gate. 0 - saved, or
 * the card had them already; else why not, in words. last: the save of a power-off, which writes in place alone: without a
 * journal on the card it is not made */
const char *ini_save(const ini_switch *sw, u32 count, int last);
int ini_block(void);                        /* INI_*, as the start or the last save found it */
int ini_open(void);                         /* 1 - a save failed and may still take effect at the next start: ini_save once more */

/* modsw.c, the service "core.modules" (omk_modsw.h) over it */
void modsw_offer(void);                     /* before any extension or module loads */
struct omk_mod;
void modsw_module(const struct omk_mod *m); /* a module runs now: its settings (OMK_RES_SETTINGS) */
void modsw_service(u32 now_ms);             /* the service loop, while core may write to the card */
void modsw_save_now(void);                  /* beside store_save_all: the last save before the card goes */

#endif
