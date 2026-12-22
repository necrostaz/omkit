/* OMKit platform extensions: the driver table an extension gets besides the module API (docs/extensions.md).
 *
 * An extension is a card file OMKIT\EXT\NAME.OMX, built for one platform and firmware (its tag: the driver's name, for
 * example "om5m2 fw1100"), loaded by core after its own hooks and before any module, in the order OMKIT.INI's
 * [extensions] names them. It is a module in every other way - its name, config section, store, folder, memory, the
 * whole module API - and it may know firmware addresses: it is part of the platform layer. It changes firmware only
 * through the broker below, so core keeps every rule of architecture.md section 6 in one place. Taking the card out
 * gives the stock camera: nothing is flashed.
 *
 * Its file declares every site it will claim and every RAM region it will write (the claims resource, mkmod.py from
 * res/claims.txt; docs/extensions.md): core checks them all - stock bytes, no other owner, no other loader's claim
 * (OMKIT\CLAIMS.TXT) - before ext_init runs, and refuses any claim outside them. Joining what core or another owner holds
 * goes through events (core's driver declares its own, docs/platform/<platform>/events.md), never a shared site.
 *
 * Entry: int ext_init(const omk_api *api, omk_mod *self, const omk_ext_api *x). Claims are made there only, and
 * committed as its last step. 0 runs; otherwise core withdraws its services and events and drops the claims it did not
 * commit - committed ones stay in until power-off (with the extension's memory: its hooks may still run), and the log
 * says so. */
#ifndef OMK_EXT_H
#define OMK_EXT_H

#include "omk_api.h"

/* The table's level is the platform's own (its driver table only grows, as the module API: om5m2 fw1100's is
 * OM5M2_EXT_LEVEL in omk_om5m2.h), written into the extension's header by its build (mkmod.py --ext-level) and given as
 * x->version. Core refuses an extension built for a level above its platform's; every level from OMK_EXT_MIN is served.
 * An extension built outside OMKit's tree is logged as third-party, with its level (OMX_THIRD_PARTY in the header) */
#define OMK_EXT_MIN 1

typedef void (*omk_ev_orig)(void *data, void *ctx);  /* the firmware's own function, called with the event's data */

typedef struct omk_ext_api {
    u32 version, size;

    /* The broker (core/hook.c, omk_hook.h in core): a claim is the extension's set of sites, checked as a whole and
     * written all or nothing, each inside what its file declared. hook_begin: a claim's number (>= 0), -1 none free, -3
     * not from ext_init. hook_jump: a jump at site to target; stock - the bytes there now, len >= the platform's jump (5
     * on om5m2), the rest checked as context (the instructions it displaces). hook_word: a firmware word from stock to
     * value (value == stock: kept for word_set). hook_region: firmware RAM the extension writes later with word_set.
     * hook_commit: 0 all in; -2 a site is not its stock; -3 another owner (core, another loader) holds one of its bytes;
     * -4 the driver refused (a cache line, a section, the range...): nothing written in each case. -4 also when a site
     * did not read back after the writes: that claim stays in, held (hook_release answers -3). hook_release: a claim
     * not committed dropped; -3 committed (it stays until power-off). word_set: a word of a committed claim (a word, or
     * inside a region) from expect to value, past the cache - 0; -1 not the claim's; -2 not expect. CPU 0 */
    int (*hook_begin)(omk_mod *x);
    int (*hook_jump)(int claim, u32 site, const u8 *stock, u32 len, void *target);
    int (*hook_word)(int claim, u32 addr, u32 stock, u32 value);
    int (*hook_region)(int claim, u32 addr, u32 len);
    int (*hook_commit)(int claim);
    int (*hook_release)(int claim);
    int (*word_set)(int claim, u32 addr, u32 expect, u32 value);
    /* The platform's primitives, as the driver uses them */
    u32 (*lock)(void);                      /* the firmware lock: no task switch on this CPU; keep it short */
    void (*unlock)(u32 state);
    u32 (*cpu)(void);                       /* the CPU the caller runs on (0 - the UI's, core's and the modules') */
    u32 (*ticks)(void);                     /* microseconds, 30 bits (wraps every ~1073 s) */
    int (*task_current)(u32 cpu);           /* the firmware task running on cpu (0 only), -1 unknown */
    int (*code_read)(u32 addr, u8 *out, u32 len);   /* firmware memory as it is, past the cache: 0, -1 not firmware */
    int (*ui_state)(u32 *app, u32 *keys);   /* the application's state (the driver's drv_ui_state) */
    int (*ui_held)(void);                   /* 1 - a half-press, a passing state or just after: core holds card writes */
    /* Named events: ev_declare, only from ext_init - name "<extension>.<event>" (lower case; at most 31 characters;
     * copied), the phases handlers may take (OMK_PH_*), the size of the data (at most 64: the notifications get a copy)
     * and optionally install(id), called once after the modules loaded if any handler exists (0 - in). install can make
     * no new claim (hook_begin works only in ext_init): it switches a word the extension claimed and committed there,
     * with word_set - typically the jump's target or a table entry reserved at its stock value. Without install the hook
     * is the extension's own business. *id: what ev_raise takes. ev_raise, from the extension's hook: on CPU 0 the
     * handlers in their phases around orig(data, ctx), the firmware's own function (the REPLACE chain may skip it), 1 -
     * orig was called; on CPU 1 or 2 orig only (1); orig 0 - nothing called, -1. Modules (and extensions) register with on_named; the
     * platform's own events and core's services for it (omk_om5m2.h, omk_draw.h) are found the same way.
     * ev_declare: 0; -1 bad; -2 the name exists; -3 not from ext_init; -4 no room (16).
 * No cache primitive: the broker alone writes past the cache and handles the lines (word_set) */
    int (*ev_declare)(omk_mod *x, const char *name, u32 phases, u32 data_size, int (*install)(u32 id), u32 *id);
    int (*ev_raise)(omk_mod *x, u32 id, void *data, omk_ev_orig orig, void *ctx);
} omk_ext_api;

/* Extension entry */
int ext_init(const omk_api *api, omk_mod *self, const omk_ext_api *x);

#endif
