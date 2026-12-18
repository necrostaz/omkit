/* Service registry (omk_svc.h): what a module offers to the others, by name. Offers are made from the
 * provider's init only, so the table is complete before anything runs after ready and is read without a lock.
 *
 * Names: a module's start with its own name ("hello.greet"); core's own offers with "core." or the
 * platform driver's name ("om5m2.x" - om5m2 is the driver's, no module takes that name, module.c).
 * Withdrawn tables: a finder keeps the table it was given, so a provider's table is copied into core's
 * memory when it is offered and finders get the copy. When the provider fails, every word of the copy that points into
 * its image (its functions) becomes svc_refused, which returns -3: a finder that kept the table calls a refusal, not a
 * provider whose init failed or whose image is gone. Tables hold functions and values, never pointers into the
 * provider's data (docs/sdk.md 4.14a). Core's own offers are not copied: they are never withdrawn. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_svc.h"
#include "omk_drv.h"

#define TABLE_MAX 256                       /* bytes of a provider's table core keeps a copy of */

typedef struct {
    omk_mod *owner;
    char name[SVC_NAME];
    u32 version, size;
    const void *table;                      /* a provider's: core's copy */
} svc_t;

static svc_t svcs[SVC_MAX];
static u32 nsvcs;

/* "<owner>.<rest>": the owner's name in lower case, a dot, then 1.. of a-z 0-9 _ . ; the whole under SVC_NAME */
static int name_ok(const omk_mod *m, const char *name)
{
    u32 i, n = str_len(m->name);
    char c;

    if (!name)
        return 0;
    for (i = 0; i < n; i++) {
        c = m->name[i];
        if (c >= 'A' && c <= 'Z')
            c = c - 'A' + 'a';
        if (name[i] != c)
            return 0;
    }
    if (name[n] != '.' || !name[n + 1])
        return 0;
    for (i = n + 1; name[i]; i++) {
        c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.') || i >= SVC_NAME - 1)
            return 0;
    }
    return 1;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* 0; -1 bad arguments or a name not the provider's own; -2 the name is offered already; -3 not from the provider's init;
 * -4 the registry is full */
int svc_offer(omk_mod *m, const char *name, u32 version, const void *table, u32 size)
{
    u32 i;
    svc_t *s;
    void *copy;

    if (!m || m->state != MOD_LOADING) {
        log_printf(OMK_LOG_ERROR, "%s: services are offered from its init only", m ? m->name : "?");
        return -3;
    }
    if (!table || size < 4 || !name_ok(m, name)) {
        log_printf(OMK_LOG_WARN, "%s: service %s refused: the name must be \"%s.<name>\" (a-z 0-9 _ .), a table given",
                   m->name, name ? name : "?", m->name);
        return -1;
    }
    for (i = 0; i < nsvcs; i++)
        if (same(svcs[i].name, name)) {
            log_printf(OMK_LOG_WARN, "%s: service %s is offered already", m->name, name);
            return -2;
        }
    if (nsvcs == SVC_MAX) {
        log_printf(OMK_LOG_ERROR, "%s: service %s: the registry is full (%u)", m->name, name, SVC_MAX);
        return -4;
    }
    if (size > TABLE_MAX || !(copy = mem_alloc(size))) {
        log_printf(OMK_LOG_WARN, "%s: service %s refused: a table of %u bytes (%u at most, in core's memory)", m->name,
                   name, size, TABLE_MAX);
        return -1;
    }
    mem_copy(copy, table, size);
    s = &svcs[nsvcs++];
    s->owner = m;
    mem_copy(s->name, name, str_len(name) + 1);
    s->version = version;
    s->table = copy;
    s->size = size;
    return 0;
}

/* "core.<rest>" or "<platform>.<rest>", rest 1.. of a-z 0-9 _ . (svc_offer_core) */
int svc_core_name_ok(const char *name)
{
    const char *p = drv_platform(), *q = name;
    u32 i;
    char c;

    if (!name)
        return 0;
    if (name[0] == 'c' && name[1] == 'o' && name[2] == 'r' && name[3] == 'e' && name[4] == '.')
        q = name + 5;
    else {
        for (i = 0; p && p[i] && name[i] == p[i]; i++)
            ;
        if (!p || p[i] || name[i] != '.')
            return 0;
        q = name + i + 1;
    }
    if (!*q)
        return 0;
    for (; *q; q++) {
        c = *q;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.'))
            return 0;
    }
    return 1;
}

/* Core's own offers (its driver's services for the platform, docs/platform/<platform>/), at core's start before any
 * module loads: owner none, always running. The name is "core.<service>" or the platform's "<platform>.<service>".
 * Nothing calls it yet: it is the ground for the platform driver's services and the platform extensions, which follow
 * in their own changes. 0; -1 bad; -2 offered already; -4 full */
int svc_offer_core(const char *name, u32 version, const void *table, u32 size)
{
    u32 i;
    svc_t *s;

    if (!table || size < 4 || !svc_core_name_ok(name) || str_len(name) >= SVC_NAME) {
        log_printf(OMK_LOG_ERROR, "services: core's %s refused: the name must be \"core.<name>\" or \"%s.<name>\"",
                   name ? name : "?", drv_platform());
        return -1;
    }
    for (i = 0; i < nsvcs; i++)
        if (same(svcs[i].name, name))
            return -2;
    if (nsvcs == SVC_MAX)
        return -4;
    s = &svcs[nsvcs++];
    s->owner = 0;
    mem_copy(s->name, name, str_len(name) + 1);
    s->version = version;
    s->table = table;
    s->size = size;
    return 0;
}

/* The provider's table, from the finder's init (when the provider loaded earlier) or any time after. 0; -1 none of
 * that name, the provider not running, or older than min_version; -3 bad arguments */
int svc_find(omk_mod *m, const char *name, u32 min_version, const void **table, u32 *size)
{
    u32 i;
    svc_t *s;

    if (!m || !name || !table)
        return -3;
    *table = 0;
    if (size)
        *size = 0;
    for (i = 0; i < nsvcs; i++) {
        s = &svcs[i];
        if (!same(s->name, name))
            continue;
        /* running, or still in its init (a provider finds its own; a finder of a provider whose init failed never gets
           here: its offers are gone) */
        if (s->owner && s->owner->state != MOD_RUNNING && !(s->owner == m && m->state == MOD_LOADING))
            return -1;
        if (s->version < min_version) {
            log_printf(OMK_LOG_WARN, "%s: service %s is version %u, %u wanted", m->name, name, s->version, min_version);
            return -1;
        }
        *table = s->table;
        if (size)
            *size = s->size;
        return 0;
    }
    return -1;
}

/* A withdrawn table's functions: whatever the call, a refusal */
static int svc_refused(void)
{
    return -3;
}

/* The provider's functions in core's copy become svc_refused (the copy stays: finders may hold it) */
static u32 refuse_table(svc_t *s, const omk_mod *m)
{
    uptr *w = (uptr *)(uptr)s->table, lo = (uptr)m->exec, hi = lo + m->image_size + m->bss;
    u32 i, n = 0;

    for (i = 0; i < s->size / sizeof(uptr); i++)
        if (w[i] >= lo && w[i] < hi) {
            w[i] = (uptr)svc_refused;
            n++;
        }
    return n;
}

void svc_drop_module(omk_mod *m)
{
    u32 i, k = 0;

    for (i = 0; i < nsvcs; i++)
        if (svcs[i].owner != m)
            mem_copy(&svcs[k++], &svcs[i], sizeof(svcs[0]));
        else
            log_printf(OMK_LOG_INFO, "services: %s withdrawn (%s): %u functions refuse from now on", svcs[i].name,
                       m->name, refuse_table(&svcs[i], m));
    nsvcs = k;
}

u32 svc_count(void)
{
    return nsvcs;
}

void svc_log(void)
{
    u32 i;

    for (i = 0; i < nsvcs; i++)
        log_printf(OMK_LOG_INFO, "services: %s %u (%s, %u bytes)", svcs[i].name, svcs[i].version,
                   svcs[i].owner ? svcs[i].owner->name : "core",
                   svcs[i].size);
}
