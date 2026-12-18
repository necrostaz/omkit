/* The hook broker: the one door through which firmware is changed, by core and by the platform's extensions.
 *
 * A claim is one owner's set of sites, changed together or not at all: a jump at a code site (the driver's jump, as
 * drv_code_jump writes it) or a data word (a firmware table's entry). hook_commit checks every site of the claim first -
 * its stock bytes, the driver's own rules (an instruction cache line, the protected range) and that no other owner holds
 * any of its bytes - and only then writes them all, the driver's way (uncached, under the lock). hook_release puts the
 * stock bytes back. Core's own hooks are noted as the owner "core" when they go in (drv_code_jump), so an extension can
 * never patch bytes core changed. Refusals name both owners in the log; core logs one line per claim committed.
 *
 * Rules (docs/extensions.md, section "The broker's rules"): one owner per byte - a site another owner holds is refused,
 * never chained (sharing goes through named events); an extension claims in its ext_init only and commits as the last
 * step of it; a committed claim stays in until power-off (hook_release refuses it: a task of another CPU may be inside
 * a displaced instruction or the owner's code); its words switch with hook_word_set. An extension declares every site
 * and RAM region in its file (hook_declare, before its ext_init) and may claim only those. Other loaders' claims
 * (hook_foreign) and sections loaded after boot (drv_code_ready) are refused by name. */
#ifndef OMK_HOOK_H
#define OMK_HOOK_H

#include "omk_types.h"

#define HOOK_CLAIMS 16
#define HOOK_SITES 96
#define HOOK_NOTES 96                       /* core's own sites, for the census and the overlap check */
#define HOOK_STOCK_MAX 8                    /* bytes of a jump site's stock instruction(s) checked */
#define HOOK_DECLS 64
enum { HOOK_DECL_JUMP = 1, HOOK_DECL_WORD = 2, HOOK_DECL_REGION = 3 };  /* the claims resource's kinds (omk_mod.h) */

int hook_begin(const char *owner);          /* a new claim: its number (>= 0); -1 no room, -3 bad */
int hook_jump(int claim, u32 site, const u8 *stock, u32 len, void *target);
int hook_word(int claim, u32 addr, u32 stock, u32 value);   /* value == stock: reserved for hook_word_set */
int hook_region(int claim, u32 addr, u32 len);  /* firmware RAM the owner writes with hook_word_set: nothing written */
int hook_commit(int claim);                 /* 0 all in; -1 bad claim; -2 a site differs from its stock (the log names it);
                                               -3 another owner holds it; -4 the driver refused it (a line, a range) */
int hook_release(int claim);                /* an uncommitted claim dropped: 0; -1 bad claim; -3 committed (stays) */
int hook_word_set(int claim, u32 addr, u32 expect, u32 value);  /* CPU 0: 0; -1 not the claim's; -2 not expect */
u32 hook_init_done(const char *owner);      /* after its init: uncommitted claims dropped; the committed ones counted */
int hook_declare(const char *owner, u32 kind, u32 addr, u32 len, const u8 *stock);  /* before its init: 0, -2, -3, -4 */
void hook_undeclare(const char *owner);
void hook_foreign(const char *owner, u32 site, u32 len);   /* another loader's claim, by its name */
void hook_note(const char *owner, u32 site, u32 len);   /* a site another path changed (core's drv_code_jump) */
int hook_census(void);                      /* core's log: one line per owner with its sites; the number of owners */

#endif
