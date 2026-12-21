/* The hook broker (omk_hook.h). Claims are made in the core task: at core's start, and by the extensions it loads,
 * from their ext_init only; words of committed claims are switched by their owner on CPU 0 (hook_word_set) */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_hook.h"
#include "omk_log.h"
#include "omk_mem.h"

#define K_JUMP DRV_OP_JUMP                  /* the driver's kinds (drv_code_may) */
#define K_WORD DRV_OP_WORD
#define K_REGION DRV_OP_REGION

typedef struct {
    u8 claim, kind, len, used;              /* used 0: a free entry (a released claim's: entries are never moved, so
                                               hook_word_set on another task never meets one half copied) */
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
    u8 data;                                /* core's data (a table, a record): a region may span it, a word in it is
                                               refused (hook_word, hook_word_set) */
    u8 moving;                              /* hook_core_word: 1 + which of core's moving words this is, else 0 */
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
static u32 nnotes;
static int notes_full;                      /* a site of core's not noted: every claim is refused from then on */
static decl_t decls[HOOK_DECLS];
static u32 ndecls;
static const char *declared[HOOK_CLAIMS];   /* owners that declared their sites (hook_declare): held to them */

static int claim_ok(int c)
{
    return c >= 0 && c < HOOK_CLAIMS && claims[c].used;
}

static u32 site_len(const site_t *s)
{
    return s->kind == K_REGION ? s->value : s->len;     /* a jump: the instructions it displaces, not its 5 bytes alone */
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

static int is_core(const char *owner)
{
    return owner[0] == 'c' && owner[1] == 'o' && owner[2] == 'r' && owner[3] == 'e' && !owner[4];
}

/* Every owner but core claims only what it declared in its file (hook_declare): the same kind, inside a declared range.
 * An owner that declared nothing may claim nothing */
static int in_decls(const char *owner, u32 kind, u32 addr, u32 len)
{
    u32 i;

    if (is_core(owner))
        return 1;
    if (!is_declarer(owner))
        return 0;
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
    u32 i, n = kind == K_REGION ? value : len;

    if (!claim_ok(c) || claims[c].committed || (kind != K_REGION && (!stock || !len || len > HOOK_STOCK_MAX)))
        return -1;
    if (!in_decls(claims[c].owner, kind, site, n)) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is not among its declared sites", claims[c].owner, site);
        return -1;
    }
    if (kind != K_JUMP && drv_saved_cells(site, n)) {     /* CONTRIBUTING 4.1: never cells the camera saves to flash */
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x holds settings the camera saves to flash itself", claims[c].owner, site);
        return -1;
    }
    for (i = 0; i < nsites && sites[i].used; i++)
        ;
    if (i == HOOK_SITES) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: no site free (%u)", claims[c].owner, HOOK_SITES);
        return -1;
    }
    s = &sites[i];
    if (i == nsites)
        nsites++;
    s->claim = (u8)c;
    s->kind = (u8)kind;
    s->len = (u8)(kind == K_REGION ? 0 : len);
    s->site = site;
    s->value = value;
    for (i = 0; kind != K_REGION && i < len; i++)
        s->stock[i] = stock[i];
    s->used = 1;                            /* last: complete before hook_word_set can see it */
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

static drv_code_op ops[HOOK_SITES];        /* core task only */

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

/* The owner of a byte range other than claim c (committed claims, core's notes, other loaders' claims), or 0. A region
 * (kind K_REGION) may span core's data: those words stay core's, refused one by one at hook_word_set */
static const char *held(int c, u32 kind, u32 site, u32 len)
{
    u32 i;

    for (i = 0; i < nsites; i++)
        if (sites[i].used && sites[i].claim != c && claims[sites[i].claim].committed &&
            claims[sites[i].claim].owner != (c >= 0 ? claims[c].owner : 0) &&
            overlap(site, len, sites[i].site, site_len(&sites[i])))
            return claims[sites[i].claim].owner;
    for (i = 0; i < nnotes; i++)
        if (!(kind == K_REGION && notes[i].data) && overlap(site, len, notes[i].site, notes[i].len))
            return notes[i].owner;
    return 0;
}

/* Core's data under a word: its owner ("core"), or 0 */
static const char *core_data(u32 addr)
{
    u32 i;

    for (i = 0; i < nnotes; i++)
        if (notes[i].data && overlap(addr, 4, notes[i].site, notes[i].len))
            return notes[i].owner;
    return 0;
}

static const char *const may_why[] = {"", "", "crosses an instruction cache line or is not aligned",
                                       "is not firmware memory the broker may change"};

/* Every rule of the driver for a site (drv_code_may), as one code: 0, or -4 (said with why) */
static int may(const char *owner, u32 kind, u32 addr, u32 len, const char *what)
{
    int rc = drv_code_may(kind, addr, len);

    if (!rc)
        return 0;
    log_printf(OMK_LOG_ERROR, "hooks: %s: %s%x %s%s", owner, what, addr,
               rc > 1 && rc < 4 ? may_why[rc] : "is refused by the driver", what[0] ? "" : ", nothing written");
    return -4;
}

/* Every check of a site but the stock bytes: held by another owner, the driver's rules. 0, or the hook_commit code */
static int site_check(int c, const site_t *s)
{
    const char *other = held(c, s->kind, s->site, site_len(s));

    if (other) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is held by %s, nothing written", claims[c].owner, s->site, other);
        return -3;
    }
    return may(claims[c].owner, s->kind, s->site, s->kind == K_REGION ? s->value : s->len, "");
}

int hook_commit(int c)
{
    u32 i, k, n = 0, nops = 0, bad = 0;
    u8 now[HOOK_STOCK_MAX];
    int rc;

    if (!claim_ok(c) || claims[c].committed)
        return -1;
    if (notes_full) {                       /* a site of core's not known to the broker: it cannot keep anyone off it */
        log_printf(OMK_LOG_ERROR, "hooks: %s: core's site list is full (%u), no claim taken", claims[c].owner, HOOK_NOTES);
        return -4;
    }
    for (i = 0; i < nsites; i++) {          /* every site checked before any is written */
        site_t *s = &sites[i];

        if (!s->used || s->claim != c)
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
        if (s->kind == K_WORD && s->value == bytes_word(s->stock))
            continue;                       /* reserved at its stock value: nothing to write */
        ops[nops].addr = s->site;
        ops[nops].kind = s->kind == K_JUMP ? DRV_OP_JUMP : DRV_OP_WORD;
        ops[nops].len = s->len;
        ops[nops].stock = s->stock;
        ops[nops].value = s->value;
        nops++;
    }
    if (!n)
        return -1;
    rc = nops ? drv_code_commit(ops, nops, &bad) : 0;
    if (rc == 1) {                          /* changed between the check and the lock: nothing written */
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x is no longer its stock bytes, nothing written", claims[c].owner,
                   ops[bad].addr);
        return -2;
    }
    claims[c].committed = 1;                /* from here the claim stays in, whole or not: never taken back out */
    if (rc) {
        log_printf(OMK_LOG_ERROR, "hooks: %s: %x did not read back after the writes; the claim stays in, held",
                   claims[c].owner, ops[bad].addr);
        return -4;
    }
    log_printf(OMK_LOG_INFO, "hooks: %s: %u site%s in", claims[c].owner, n, n == 1 ? "" : "s");
    return 0;
}

/* The firmware unpacks sections 6 and 7 again at a sleep or a language change (docs/platform/om5m2/firmware.md): their
 * stock bytes come back over the sites claimed there. The core loop looks at most once a second: a committed claim whose
 * written sites read as their stock bytes again gets them written again, all or nothing as at its commit, and the log
 * says so; a site that is neither ours nor stock is left alone and said once. Regions are the owner's: a word it set
 * there reads as stock again, and its next hook_word_set from that value says -2. The number of claims put back */
#define HOOK_SERVICE_MS 1000
static u32 service_at;
static u8 told_other[HOOK_CLAIMS];
#define HOOK_AGAIN_MAX 3                    /* failed rewrites of a claim's stock-again sites before it is let be */
static u8 failed_again[HOOK_CLAIMS];

static int bytes_are(u32 addr, const u8 *b, u32 len)
{
    u8 now[HOOK_STOCK_MAX];
    u32 k;

    if (drv_code_read(addr, now, len))
        return 0;
    for (k = 0; k < len; k++)
        if (now[k] != b[k])
            return 0;
    return 1;
}

int hook_service(u32 now)
{
    u32 i, n, written, bad = 0;
    int c, back = 0, rc;

    if (now - service_at < HOOK_SERVICE_MS)
        return 0;
    service_at = now;
    for (c = 0; c < HOOK_CLAIMS; c++) {
        if (!claims[c].used || !claims[c].committed || failed_again[c] >= HOOK_AGAIN_MAX)
            continue;
        for (i = n = written = 0; i < nsites; i++) {
            site_t *s = &sites[i];
            u8 v[4];

            if (!s->used || s->claim != c || s->kind == K_REGION ||
                (s->kind == K_WORD && s->value == bytes_word(s->stock)))
                continue;
            written++;
            if (!bytes_are(s->site, s->stock, s->len)) {
                if (s->kind == K_WORD && (word_bytes(v, s->value), !bytes_are(s->site, v, 4)) && !told_other[c]) {
                    told_other[c] = 1;
                    log_printf(OMK_LOG_WARN, "hooks: %s: %x is neither its value nor its stock bytes now", claims[c].owner,
                               s->site);
                }
                continue;
            }
            ops[n].addr = s->site;
            ops[n].kind = s->kind == K_JUMP ? DRV_OP_JUMP : DRV_OP_WORD;
            ops[n].len = s->len;
            ops[n].stock = s->stock;
            ops[n].value = s->value;
            n++;
        }
        if (!n)
            continue;
        rc = drv_code_commit(ops, n, &bad);
        if (rc) {
            if (++failed_again[c] == 1 || failed_again[c] == HOOK_AGAIN_MAX)
                log_printf(OMK_LOG_ERROR, "hooks: %s: %u of %u sites stock again, %x not written again (code %d)%s",
                           claims[c].owner, n, written, ops[bad].addr, rc,
                           failed_again[c] == HOOK_AGAIN_MAX ? "; no more tries this run" : "");
        } else
            log_printf(OMK_LOG_INFO, "hooks: %s: %u of %u sites were stock again (the firmware reloaded them): written "
                       "again", claims[c].owner, n, written);
        back++;
    }
    return back;
}

/* A word of a committed claim (a K_WORD site, or inside a region) from expect to value, the driver's way (omk_drv.h
 * drv_code_word: past the cache, then the line written back and dropped). CPU 0, any task. 0; -1 not the owner's or bad;
 * -2 the word is not expect (nothing written); -3 a word of core's data inside the owner's region (nothing written) */
int hook_word_set(int c, u32 addr, u32 expect, u32 value)
{
    u32 i;
    int rc;

    if (!claim_ok(c) || !claims[c].committed || (addr & 3) || drv_cpu() != 0)
        return -1;
    for (i = 0; i < nsites; i++) {
        site_t *s = &sites[i];

        if (!s->used || s->claim != c || !(s->kind == K_WORD ? s->site == addr : s->kind == K_REGION &&
                                                    addr >= s->site && addr + 4 <= s->site + s->value))
            continue;
        if (s->kind == K_REGION && core_data(addr)) {
            log_printf(OMK_LOG_ERROR, "hooks: %s: %x in its region is core's, not written", claims[c].owner, addr);
            return -3;
        }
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

/* A claim not committed dropped: nothing of it was ever written (a commit writes all or nothing). A committed claim
 * stays until power-off, whole or not: a task of another CPU may be inside a displaced instruction or the owner's code
 * at any time, and nothing tells when none is (its words go back with hook_word_set). Its entries are marked free, not
 * moved. 0; -1 bad claim; -3 committed */
int hook_release(int c)
{
    u32 i;

    if (!claim_ok(c))
        return -1;
    if (claims[c].committed) {
        log_printf(OMK_LOG_WARN, "hooks: %s: a committed claim stays in until power-off", claims[c].owner);
        return -3;
    }
    for (i = 0; i < nsites; i++)
        if (sites[i].used && sites[i].claim == c)
            sites[i].used = 0;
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
 * -4 the driver's rules (drv_code_may: a cache line, an alignment, not firmware memory), not readable, or no room; -5 a
 * word or region on settings the camera saves to flash itself (drv_saved_cells) */
int hook_declare(const char *owner, u32 kind, u32 addr, u32 len, const u8 *stock)
{
    decl_t *d;
    u8 now[HOOK_STOCK_MAX];
    const char *other;
    u32 i, k = kind == HOOK_DECL_JUMP ? K_JUMP : kind == HOOK_DECL_WORD ? K_WORD : K_REGION;

    if (!owner || !len || (k != K_REGION && (len > HOOK_STOCK_MAX || !stock)) || (k == K_JUMP && len < DRV_JUMP_LEN) ||
        (k == K_WORD && (len != 4 || (addr & 3))))
        return -1;
    if (ndecls == HOOK_DECLS || notes_full)
        return -4;
    other = held(-1, k, addr, len);         /* a jump: every byte it displaces */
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
    if (may(owner, k, addr, len, "declared "))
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

/* One note for an owner's address, with the longest of its lengths: core's own jump may be noted by the driver's write
 * (its 5 bytes) before or after the site list (all the bytes it displaces) */
static void note_add(const char *owner, u32 site, u32 len, u8 foreign, u8 data, u8 moving)
{
    u32 i;

    for (i = 0; i < nnotes; i++)
        if (notes[i].site == site && notes[i].owner == owner) {
            if (notes[i].len < len)
                notes[i].len = len;
            return;
        }
    if (nnotes == HOOK_NOTES) {
        if (!notes_full)
            log_printf(OMK_LOG_ERROR, "hooks: core's site list is full (%u): %x not noted, every claim refused from now on",
                       HOOK_NOTES, site);
        notes_full = 1;
        return;
    }
    notes[nnotes].owner = owner;
    notes[nnotes].site = site;
    notes[nnotes].len = len;
    notes[nnotes].foreign = foreign;
    notes[nnotes].data = data;
    notes[nnotes].moving = moving;
    nnotes++;
}

void hook_note(const char *owner, u32 site, u32 len)
{
    note_add(owner, site, len, 0, 0, 0);
}

/* Core's whole site list from the driver (drv_core_site), before the first extension loads: what core changes later
 * (a service's hooks from its owner's module_init, tables it fills when a screen opens) is held from the start */
void hook_core_sites(void)
{
    u32 i, addr, len, kind;
    int rc;

    for (i = 0; (rc = drv_core_site(i, &addr, &len, &kind)) != 1; i++)
        if (!rc)
            note_add("core", addr, len, 0, kind != DRV_OP_JUMP, 0);
}

/* A word of core's data found at run time (an entry of a table that moves; which - the driver's number of the word, 0 to
 * 254): noted as core's unless a committed claim holds that very word. Each word has one such note, which moves with it,
 * so language changes do not fill the list. 0 - core may write it; -3 another owner's word (core leaves it) */
int hook_core_word(u32 which, u32 addr)
{
    u32 i;

    for (i = 0; i < nsites; i++)
        if (sites[i].used && claims[sites[i].claim].committed && sites[i].kind == K_WORD && sites[i].site == addr)
            return -3;
    for (i = 0; i < nnotes; i++)
        if (notes[i].moving == which + 1) {
            notes[i].site = addr;
            return 0;
        }
    note_add("core", addr, 4, 0, 1, (u8)(which + 1));
    return 0;
}

/* Another loader's claim (OMKIT\CLAIMS.TXT, module.c): a clash with it is refused and logged by its name. The owner's
 * string must stay */
void hook_foreign(const char *owner, u32 site, u32 len)
{
    if (owner && len)
        note_add(owner, site, len, 1, 0, 0);
}

int hook_census(void)
{
    u32 i, n, f = 0;
    int owners = 0, c;

    for (i = 0; i < nnotes; i++)
        f += notes[i].foreign;
    if (nnotes - f) {
        log_printf(OMK_LOG_INFO, "hooks: core: %u sites%s", nnotes - f, notes_full ? " (more not noted: no claims taken)" : "");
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
