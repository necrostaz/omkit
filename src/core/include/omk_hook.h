/* The hook broker: the one door through which firmware is changed, by core and by the platform's extensions.
 *
 * A claim is one owner's set of sites, changed together or not at all: a jump at a code site (the driver's jump, as
 * drv_code_jump writes it), a data word (a firmware table's entry), or a region of firmware RAM the owner writes later
 * word by word. hook_commit first checks every site - the driver's rules (drv_code_may: an instruction cache line, an
 * alignment, the firmware memory the broker may change), the stock bytes, and that no other owner holds any of its
 * bytes - and then has the driver write them all under one lock, words before jumps (drv_code_commit). A claim that
 * went in is never taken back out, whole or not. Core's own sites - every jump and every firmware table or word it
 * replaces, at start or later (the driver's list, drv_core_site) - are noted as the owner "core" before the first
 * extension loads, so an extension never patches bytes core changes. A region may span core's data; those words stay
 * core's and hook_word_set refuses them. Refusals name both owners in the log; one line per claim committed.
 *
 * Rules (docs/platform/<platform>/memory.md, "What the broker may change"): one owner per byte - a site another owner
 * holds is refused, never chained (sharing goes through named events). Every owner but core declares every site and
 * region in its file (hook_declare, before its init) and may claim only those; an owner that declared nothing may claim
 * nothing. Words and regions never on settings the camera saves to flash itself (drv_saved_cells), and only in memory
 * no task of CPU 1 or 2 writes through its cache (the driver's word write drops this CPU's line only). Claims are made
 * in the owner's init and committed as its last step; a committed claim stays in until power-off (hook_release refuses
 * it: a task of another CPU may be inside a displaced instruction or the owner's code); its words switch with
 * hook_word_set. If the firmware puts stock bytes back over a claim's sites (sections it unpacks again), hook_service
 * writes them again. Other loaders' claims (hook_foreign) are refused by name. If core's own site list overflows, every
 * claim is refused. */
#ifndef OMK_HOOK_H
#define OMK_HOOK_H

#include "omk_types.h"

#define HOOK_CLAIMS 16
#define HOOK_SITES 96
#define HOOK_NOTES 128                      /* core's own sites, for the census and the overlap check */
#define HOOK_STOCK_MAX 8                    /* a jump site's stock bytes at most: all the instructions it displaces */
#define HOOK_DECLS 64
enum { HOOK_DECL_JUMP = 1, HOOK_DECL_WORD = 2, HOOK_DECL_REGION = 3 };  /* the claims resource's kinds (omk_mod.h) */

int hook_begin(const char *owner);          /* a new claim: its number (>= 0); -1 no room, -3 bad */
int hook_jump(int claim, u32 site, const u8 *stock, u32 len, void *target);
int hook_word(int claim, u32 addr, u32 stock, u32 value);   /* value == stock: reserved for hook_word_set */
int hook_region(int claim, u32 addr, u32 len);  /* firmware RAM the owner writes with hook_word_set: nothing written */
int hook_commit(int claim);                 /* 0 all in; -1 bad claim; -2 a site differs from its stock (the log names it),
                                               nothing written; -3 another owner holds it; -4 the driver's rules, core's
                                               site list full, or a word not read back after the writes (the claim then
                                               stays in, held) */
int hook_release(int claim);                /* an uncommitted claim dropped (nothing of it was written): 0; -1 bad claim;
                                               -3 committed (stays) */
int hook_word_set(int claim, u32 addr, u32 expect, u32 value);  /* CPU 0: 0; -1 not the claim's; -2 not expect */
u32 hook_init_done(const char *owner);      /* after its init: uncommitted claims dropped; the committed ones counted */
int hook_declare(const char *owner, u32 kind, u32 addr, u32 len, const u8 *stock);  /* before its init: 0, -2, -3, -4 */
void hook_undeclare(const char *owner);
void hook_foreign(const char *owner, u32 site, u32 len);   /* another loader's claim, by its name */
void hook_note(const char *owner, u32 site, u32 len);   /* a site another path changed (core's drv_code_jump) */
void hook_core_sites(void);                 /* core's whole site list (drv_core_site), noted before any extension loads */
int hook_core_word(u32 which, u32 addr);    /* core's word found at run time: 0 noted, core may write; -3 another's word */
int hook_census(void);                      /* core's log: one line per owner with its sites; the number of owners */
int hook_service(u32 now);                  /* core loop: claimed sites the firmware put back to stock written again */

#endif
