/* The hook broker (omk_hook.h). Claims are made in the core task: at core's start, and by the extensions it loads,
 * from their ext_init only; words of committed claims are switched by their owner on CPU 0 (hook_word_set) */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_hook.h"
#include "omk_log.h"
#include "omk_mem.h"

enum { K_JUMP = 1, K_WORD, K_REGION };

typedef struct {
    u8 claim, kind, len, in;
    u32 site;
    u32 value;                              /* the jump's target, the word's value now; a region: its length */
    u8 stock[HOOK_STOCK_MAX];
} site_t;

typedef struct {
    const char *owner;
    u8 used, committed;
} claim_t;

typedef struct {
    const char *owner;
    u32 site, len;
    u8 foreign;                             /* another loader's claim (hook_foreign), not core's own site */
} note_t;

typedef struct {
    const char *owner;
    u8 kind, len;
    u32 addr;
    u8 stock[HOOK_STOCK_MAX];
} decl_t;

static claim_t claims[HOOK_CLAIMS];
static site_t sites[HOOK_SITES];
static u32 nsites;
static note_t notes[HOOK_NOTES];
static u32 nnotes, notes_lost;
static decl_t decls[HOOK_DECLS];
static u32 ndecls;
static const char *declared[HOOK_CLAIMS];   /* owners that declared their sites (hook_declare): held to them */

static int claim_ok(int c)
{
    return c >= 0 && c < HOOK_CLAIMS && claims[c].used;
}

static u32 site_len(const site_t *s)
{
    return s->kind == K_JUMP ? DRV_JUMP_LEN : s->kind == K_WORD ? 4 : s->value;
}

static int overlap(u32 a, u32 alen, u32 b, u32 blen)
{
    return a < b + blen && b < a + alen;
}

static int is_declarer(const char *owner)
{
    u32 i;

    for (i = 0; i < HOOK_CLAIMS; i++)
        if (declared[i] == owner)
            return 1;
    return 0;
}

/* An owner that declared its sites may claim only what it declared: the same kind, inside a declared range */
static int in_decls(const char *owner, u32 kind, u32 addr, u32 len)
{
    u32 i;

    if (!is_declarer(owner))
        return 1;
    for (i = 0; i < ndecls; i++)
        if (decls[i].owner == owner && decls[i].kind == kind && addr >= decls[i].addr &&
            addr + len <= decls[i].addr + (kind == K_REGION ? *(const u32 *)decls[i].stock : decls[i].len))
            return 1;
    return 0;
}

int hook_begin(const char *owner)
{
    int c;

    if (!owner || !*owner)
        return -3;
    for (c = 0; c < HOOK_CLAIMS; c++)
        if (!claims[c].used) {
            claims[c].owner = owner;
            claims[c].used = 1;
            claims[c].committed = 0;
            return c;
        }
    log_printf(OMK_LOG_ERROR, "hooks: %s: no claim free (%u)", owner, HOOK_CLAIMS);
    return -1;
}

static int add(int c, u32 kind, u32 site, const u8 *stock, u32 len, u32 value)
{
    site_t *s;
    u32 i;

    if (!claim_ok(c) || claims[c].committed || (kind != K_REGION && (!stock || !len || len > HOOK_STOCK_MAX)))
        return -1;
    if (!in_decls(claims[c].owner, kind, site, kind == K_REGION ? value : len)) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is not among its declared sites", claims[c].owner, site);
        return -1;
    }
    if (nsites == HOOK_SITES) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: no site free (%u)", claims[c].owner, HOOK_SITES);
        return -1;
    }
    s = &sites[nsites++];
    s->claim = (u8)c;
    s->kind = (u8)kind;
    s->len = (u8)(kind == K_REGION ? 0 : len);
    s->in = 0;
    s->site = site;
    s->value = value;
    for (i = 0; kind != K_REGION && i < len; i++)
        s->stock[i] = stock[i];
    return 0;
}

/* A jump at site to target: stock - the bytes there now (at least the jump's own length, drv_code_jump's 5 on this
 * platform; more are checked as context: the instructions the jump displaces), len their number */
int hook_jump(int claim, u32 site, const u8 *stock, u32 len, void *target)
{
    if (!target || len < DRV_JUMP_LEN)
        return -1;
    return add(claim, K_JUMP, site, stock, len, (u32)(uptr)target);
}

static void word_bytes(u8 *b, u32 w)
{
    b[0] = (u8)w;
    b[1] = (u8)(w >> 8);
    b[2] = (u8)(w >> 16);
    b[3] = (u8)(w >> 24);
}

static u32 bytes_word(const u8 *b)
{
    return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

/* A data word (firmware code's immediates, a table's entry): value may be its stock, the word then only reserved for
 * hook_word_set */
int hook_word(int claim, u32 addr, u32 stock, u32 value)
{
    u8 b[4];

    if (addr & 3)
        return -1;
    word_bytes(b, stock);
    return add(claim, K_WORD, addr, b, 4, value);
}

/* A range of firmware RAM the owner writes later, word by word (hook_word_set): nothing written at the commit */
int hook_region(int claim, u32 addr, u32 len)
{
    if ((addr & 3) || !len || addr + len < addr)
        return -1;
    return add(claim, K_REGION, addr, 0, 0, len);
}

/* The owner of a byte range other than claim c (committed claims, core's notes, other loaders' claims), or 0 */
static const char *held(int c, u32 site, u32 len)
{
    u32 i;

    for (i = 0; i < nsites; i++)
        if (sites[i].claim != c && claims[sites[i].claim].committed &&
            claims[sites[i].claim].owner != (c >= 0 ? claims[c].owner : 0) &&
            overlap(site, len, sites[i].site, site_len(&sites[i])))
            return claims[sites[i].claim].owner;
    for (i = 0; i < nnotes; i++)
        if (overlap(site, len, notes[i].site, notes[i].len))
            return notes[i].owner;
    return 0;
}

static void undo(int c)
{
    u32 k, i;

    for (k = nsites; k; k--) {
        site_t *s = &sites[k - 1];

        if (s->claim != c || !s->in || s->kind == K_REGION)
            continue;
        i = s->kind == K_JUMP ? drv_code_unjump(s->site, s->stock) : drv_code_word(s->site, s->value, bytes_word(s->stock));
        if (i)
            log_printf(OMK_LOG_ERROR, "hooks: %s: %x not put back (code %u)", claims[c].owner, s->site, i);
        else
            s->in = 0;
    }
}

/* Every check of a site but the stock bytes: held by another owner, a section not loaded yet, outside the driver's
 * memory. 0, or the hook_commit code */
static int site_check(int c, const site_t *s)
{
    const char *other = held(c, s->site, site_len(s));

    if (other) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is held by %s, nothing written", claims[c].owner, s->site, other);
        return -3;
    }
    if (!drv_code_ready(s->site, s->kind == K_REGION ? s->value : s->len)) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is in a section not loaded yet (or never), nothing written",
                   claims[c].owner, s->site);
        return -4;
    }
    return 0;
}

int hook_commit(int c)
{
    u32 i, k, n = 0;
    u8 now[HOOK_STOCK_MAX];
    int rc;

    if (!claim_ok(c) || claims[c].committed)
        return -1;
    for (i = 0; i < nsites; i++) {          /* every site checked before any is written */
        site_t *s = &sites[i];

        if (s->claim != c)
            continue;
        n++;
        rc = site_check(c, s);
        if (rc)
            return rc;
        if (s->kind == K_REGION)
            continue;
        if (drv_code_read(s->site, now, s->len)) {
            log_printf(OMK_LOG_ERROR, "hooks: %s: %x cannot be read, nothing written", claims[c].owner, s->site);
            return -4;
        }
        for (k = 0; k < s->len; k++)
            if (now[k] != s->stock[k]) {
                log_printf(OMK_LOG_ERROR, "hooks: %s: %x differs from its stock bytes at +%u (%02x, %02x expected), "
                           "nothing written", claims[c].owner, s->site, k, now[k], s->stock[k]);
                return -2;
            }
    }
    if (!n)
        return -1;
    for (i = 0; i < nsites; i++) {
        site_t *s = &sites[i];

        if (s->claim != c || s->kind == K_REGION)
            continue;
        if (s->kind == K_WORD && s->value == bytes_word(s->stock)) {
            s->in = 1;                      /* reserved at its stock value: nothing to write */
            continue;
        }
        rc = s->kind == K_JUMP ? drv_hook_jump(s->site, s->stock, (void *)(uptr)s->value) :
             drv_code_word(s->site, bytes_word(s->stock), s->value);
        if (rc) {
            log_printf(OMK_LOG_ERROR, "hooks: %s: the driver refused %x (code %d), the claim taken out", claims[c].owner,
                       s->site, rc);
            undo(c);
            return -4;
        }
        s->in = 1;
    }
    claims[c].committed = 1;
    log_printf(OMK_LOG_INFO, "hooks: %s: %u site%s in", claims[c].owner, n, n == 1 ? "" : "s");
    return 0;
}

/* A word of a committed claim (a K_WORD site, or inside a region) from expect to value, the driver's way (omk_drv.h
 * drv_code_word: past the cache, then the line written back and dropped). CPU 0, any task. 0; -1 not the owner's or bad;
 * -2 the word is not expect (nothing written) */
int hook_word_set(int c, u32 addr, u32 expect, u32 value)
{
    u32 i;
    int rc;

    if (!claim_ok(c) || !claims[c].committed || (addr & 3) || drv_cpu() != 0)
        return -1;
    for (i = 0; i < nsites; i++) {
        site_t *s = &sites[i];

        if (s->claim != c || !(s->kind == K_WORD ? s->site == addr : s->kind == K_REGION &&
                                                    addr >= s->site && addr + 4 <= s->site + s->value))
            continue;
        rc = drv_code_word(addr, expect, value);
        if (rc == 1)
            return -2;
        if (rc)
            return -1;
        if (s->kind == K_WORD)
            s->value = value;
        return 0;
    }
    return -1;
}

/* A claim's sites back to their stock bytes - only one that never went in whole: a failed commit (its sites are already
 * back), or one never committed. A committed claim stays until power-off: a task of another CPU may be inside a
 * displaced instruction or the owner's code at any time, and nothing tells when none is (its words go back with
 * hook_word_set). 0; -1 bad claim; -3 committed */
int hook_release(int c)
{
    u32 i, k = 0;

    if (!claim_ok(c))
        return -1;
    if (claims[c].committed) {
        log_printf(OMK_LOG_WARN, "hooks: %s: a committed claim stays in until power-off", claims[c].owner);
        return -3;
    }
    undo(c);
    for (i = 0; i < nsites; i++)
        if (sites[i].claim != c)
            mem_copy(&sites[k++], &sites[i], sizeof(sites[0]));
    nsites = k;
    claims[c].used = 0;
    return 0;
}

/* The owner's init is over (it returned, whatever its result): claims it did not commit are dropped; committed ones
 * stay (hook_release). The number of committed claims kept */
u32 hook_init_done(const char *owner)
{
    int c;
    u32 kept = 0;

    for (c = 0; c < HOOK_CLAIMS; c++) {
        if (!claims[c].used || claims[c].owner != owner)
            continue;
        if (claims[c].committed)
            kept++;
        else
            hook_release(c);
    }
    return kept;
}

/* The owner's declarations (the .OMX's claims resource, before its ext_init): every jump and word must be its stock and
 * free now, every region free, or nothing of the owner runs. 0; -2 a site is not its stock; -3 held by another owner;
 * -4 not readable, a section not loaded, or no room; -5 a word or region on settings the camera saves to flash itself
 * (drv_saved_cells) */
int hook_declare(const char *owner, u32 kind, u32 addr, u32 len, const u8 *stock)
{
    decl_t *d;
    u8 now[HOOK_STOCK_MAX];
    const char *other;
    u32 i, k = kind == HOOK_DECL_JUMP ? K_JUMP : kind == HOOK_DECL_WORD ? K_WORD : K_REGION;

    if (!owner || !len || (k != K_REGION && (len > HOOK_STOCK_MAX || !stock)) || (k == K_JUMP && len < DRV_JUMP_LEN) ||
        (k == K_WORD && (len != 4 || (addr & 3))))
        return -1;
    if (ndecls == HOOK_DECLS)
        return -4;
    other = held(-1, addr, k == K_JUMP ? DRV_JUMP_LEN : len);
    if (other) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: declared %x is held by %s", owner, addr, other);
        return -3;
    }
    for (i = 0; i < ndecls; i++)            /* two declarers on one byte: the second is refused, as at a commit */
        if (decls[i].owner != owner && overlap(addr, len, decls[i].addr, decls[i].kind == K_REGION ?
                                               *(const u32 *)decls[i].stock : decls[i].len)) {
            log_printf(OMK_LOG_ERROR, "hooks: %s: declared %x is declared by %s", owner, addr, decls[i].owner);
            return -3;
        }
    if (k != K_JUMP && drv_saved_cells(addr, len)) {   /* OM Kit rule 4.1: never cells the camera saves to flash */
        log_printf(OMK_LOG_ERROR, "hooks: %s: declared %x holds settings the camera saves to flash itself", owner, addr);
        return -5;
    }
    if (!drv_code_ready(addr, len))
        return -4;
    if (k != K_REGION) {
        if (drv_code_read(addr, now, len))
            return -4;
        for (i = 0; i < len; i++)
            if (now[i] != stock[i]) {
                log_printf(OMK_LOG_ERROR, "hooks: %s: declared %x differs from its stock bytes at +%u", owner, addr, i);
                return -2;
            }
    }
    for (i = 0; i < HOOK_CLAIMS && declared[i] != owner; i++)
        ;
    if (i == HOOK_CLAIMS) {
        for (i = 0; i < HOOK_CLAIMS && declared[i]; i++)
            ;
        if (i == HOOK_CLAIMS)
            return -4;
        declared[i] = owner;
    }
    d = &decls[ndecls++];
    d->owner = owner;
    d->kind = (u8)k;
    d->len = (u8)(k == K_REGION ? 0 : len);
    d->addr = addr;
    if (k == K_REGION)
        mem_copy(d->stock, &len, 4);
    else
        mem_copy(d->stock, stock, len);
    return 0;
}

/* The owner failed before running: its declarations go, so another may declare the bytes */
void hook_undeclare(const char *owner)
{
    u32 i, k = 0;

    for (i = 0; i < ndecls; i++)
        if (decls[i].owner != owner)
            mem_copy(&decls[k++], &decls[i], sizeof(decls[0]));
    ndecls = k;
    for (i = 0; i < HOOK_CLAIMS; i++)
        if (declared[i] == owner)
            declared[i] = 0;
}

static void note_add(const char *owner, u32 site, u32 len, u8 foreign)
{
    u32 i;

    for (i = 0; i < nnotes; i++)
        if (notes[i].site == site && notes[i].owner == owner)
            return;
    if (nnotes == HOOK_NOTES) {
        notes_lost++;
        return;
    }
    notes[nnotes].owner = owner;
    notes[nnotes].site = site;
    notes[nnotes].len = len;
    notes[nnotes].foreign = foreign;
    nnotes++;
}

void hook_note(const char *owner, u32 site, u32 len)
{
    note_add(owner, site, len, 0);
}

/* Another loader's claim (OMKIT\CLAIMS.TXT, module.c): a clash with it is refused and logged by its name. The owner's
 * string must stay */
void hook_foreign(const char *owner, u32 site, u32 len)
{
    if (owner && len)
        note_add(owner, site, len, 1);
}

int hook_census(void)
{
    u32 i, n, f = 0;
    int owners = 0, c;

    for (i = 0; i < nnotes; i++)
        f += notes[i].foreign;
    if (nnotes - f) {
        log_printf(OMK_LOG_INFO, "hooks: core: %u sites%s", nnotes - f, notes_lost ? " (more not listed)" : "");
        owners++;
    }
    for (i = 0; i < nnotes; i++)
        if (notes[i].foreign)
            log_printf(OMK_LOG_INFO, "hooks: %s (another loader): %x, %u bytes", notes[i].owner, notes[i].site,
                       notes[i].len);
    for (c = 0; c < HOOK_CLAIMS; c++) {
        if (!claims[c].used || !claims[c].committed)
            continue;
        for (i = n = 0; i < nsites; i++)
            n += sites[i].claim == c;
        log_printf(OMK_LOG_INFO, "hooks: %s: %u sites", claims[c].owner, n);
        owners++;
    }
    return owners;
}
