/* Event manager: module handlers by phase and priority, invoked from driver hooks, deferred calls. */
#include "omk_core.h"
#include "omk_svc.h"
#include "omk_ev.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_drv.h"

#define HANDLERS_MAX 64
#define DEFER_MAX 32
#define PHASES 5
#define DATA_MAX 64                         /* copy of the data for notifications */
#define STATS_MS 10000
#define EV_ALL (OMK_EV_COUNT + EV_NAMED_MAX)   /* the platform's events, then the named ones (API 24) */

typedef struct {
    omk_mod *mod;
    u32 event, phase;
    int priority, off;
    omk_handler fn;
    void *ctx;
} handler_t;

/* Event invocation: lives on the ev_dispatch stack, the module gets a pointer */
struct omk_ev {
    u32 event, pos, called;
    void *data;
    ev_orig_fn orig;
    void *ctx;
};

static struct {
    const char *name;
    u32 size;
    /* named events (ev_declare): the phases the declarer allows, its install (0 - its hook is always in), the owner */
    u32 phases;
    int (*install)(u32 id);
    omk_mod *owner;
} defs[EV_ALL] = {
    {"", 0, 0, 0, 0},
    {"pictmode_check", sizeof(omk_ev_pictmode_check), 0, 0, 0},
    {"s1_api", 0, 0, 0, 0},
};
static u32 nnamed;

static handler_t handlers[HANDLERS_MAX];
static u32 nhandlers;
/* after ev_activate: event handlers by phase, in call order */
static handler_t *lists[EV_ALL][PHASES][HANDLERS_MAX / 4];
static u32 counts[EV_ALL][PHASES];
static int active, installed[EV_ALL];
static volatile u32 busy[EV_ALL], fires[EV_ALL], nested[EV_ALL];   /* CPU 0 only */
/* busy[e] is taken and given back under drv_lock, with the task that took it: owner[e] is the id of the task whose
 * handlers run (-1 - the driver could not tell). contended[e]: calls from another task meanwhile (see ev_dispatch) */
static volatile int owner[EV_ALL];
static volatile u32 contended[EV_ALL];
static u32 logged_contended[EV_ALL], next_stats;
#ifdef OMK_DEBUG
static u32 logged_fires[EV_ALL], logged_skips[EV_ALL];
#endif

static struct {
    omk_mod *mod;
    void (*fn)(void *arg);
    void *arg;
} queue[DEFER_MAX];
static u32 q_head, q_tail, q_lost;

static const char *const phase_names[PHASES] = {"notify_before", "filter_before", "replace", "filter_after", "notify_after"};

const char *ev_name(u32 event)
{
    return event && event < OMK_EV_COUNT + nnamed ? defs[event].name : "?";
}

static int phase_index(u32 phase)
{
    int i;

    for (i = 0; i < PHASES; i++)
        if (phase == (1u << i))
            return i;
    return -1;
}

int ev_register(omk_mod *m, u32 event, u32 phase, int priority, omk_handler fn, void *ctx)
{
    u32 allowed = 0;
    handler_t *h;

    if (!m || m->state != MOD_LOADING || active) {
        log_printf(OMK_LOG_ERROR, "%s: event %u: register only from module_init", m ? m->name : "?", event);
        return -3;
    }
    if (event >= OMK_EV_COUNT && event < OMK_EV_COUNT + nnamed)
        allowed = !defs[event].owner || defs[event].owner == m || defs[event].owner->state == MOD_RUNNING ?
                  defs[event].phases : 0;   /* a named event: its declarer's phases (its own init too), none once it failed */
    if (!event || event >= OMK_EV_COUNT + nnamed || (event < OMK_EV_COUNT && !drv_ev_supported(event, &allowed))) {
        log_printf(OMK_LOG_WARN, "%s: event %u (%s) is not supported by %s", m->name, event, ev_name(event), drv_name());
        return -1;
    }
    if (event >= OMK_EV_COUNT && !allowed) {
        log_printf(OMK_LOG_WARN, "%s: event %s: its extension %s is not running", m->name, ev_name(event),
                   defs[event].owner->name);
        return -1;
    }
    if (phase_index(phase) < 0 || !(allowed & phase) || !fn) {
        log_printf(OMK_LOG_WARN, "%s: event %s: phase %x not allowed (allowed %x)", m->name, ev_name(event), phase, allowed);
        return -2;
    }
    if (nhandlers == HANDLERS_MAX) {
        log_printf(OMK_LOG_ERROR, "%s: event %s: no handler slots", m->name, ev_name(event));
        return -4;
    }
    h = &handlers[nhandlers++];
    h->mod = m;
    h->event = event;
    h->phase = phase;
    h->priority = priority;
    h->off = 0;
    h->fn = fn;
    h->ctx = ctx;
    return 0;
}

/* API 24: named events. An extension declares an event of its own at its init: its name ("<extension>.<event>", as a
 * service's), the phases handlers may take, the size of its data (at most DATA_MAX: the notifications get a copy) and,
 * optionally, a function that puts its hook in once handlers exist (called by ev_activate, as the driver's events are);
 * without one its hook is the extension's own business. The event's id is then what the extension passes to
 * ev_dispatch from its trampoline (ev_raise), on CPU 0 as every event (ev_raise on another CPU calls the firmware's own
 * only). 0; -1 bad; -2 the name exists; -3 not from an
 * extension's init; -4 no room */
static char named_text[EV_NAMED_MAX][32];  /* the extensions' event names, copied */

int ev_declare(omk_mod *x, const char *name, u32 phases, u32 data_size, int (*install)(u32 id), u32 *id)
{
    u32 i, n, e;

    if (!x || !x->ext || x->state != MOD_LOADING || active)
        return -3;
    n = str_len(x->name);
    if (!name || !id || !phases || (phases & ~0x1fu) || data_size > DATA_MAX || str_len(name) <= n + 1 ||
        str_len(name) > 31 || name[n] != '.')
        return -1;
    for (i = 0; i < n; i++)
        if (name[i] != (x->name[i] >= 'A' && x->name[i] <= 'Z' ? x->name[i] - 'A' + 'a' : x->name[i]))
            return -1;
    for (e = 1; e < OMK_EV_COUNT + nnamed; e++)
        if (str_ieq(defs[e].name, name))
            return -2;
    if (nnamed == EV_NAMED_MAX)
        return -4;
    e = OMK_EV_COUNT + nnamed++;
    for (i = 0; i < 31 && name[i]; i++)     /* a copy: the extension's string need not stay */
        named_text[nnamed - 1][i] = name[i];
    named_text[nnamed - 1][i] = 0;
    defs[e].name = named_text[nnamed - 1];
    defs[e].size = data_size;
    defs[e].phases = phases;
    defs[e].install = install;
    defs[e].owner = x;
    *id = e;
    return 0;
}

/* The platform's driver declares named events of its own the same way, before any extension loads: owner none (core),
 * its hook always in (inside one of core's own hooks), raised with ev_dispatch on CPU 0. The name is the platform's:
 * "<platform>.<event>". 0; -1 bad; -2 the name exists; -3 too late; -4 no room */
int ev_declare_drv(const char *name, u32 phases, u32 data_size, u32 *id)
{
    u32 e;

    if (active)
        return -3;
    if (!name || !id || !phases || (phases & ~0x1fu) || data_size > DATA_MAX || str_len(name) > 31)
        return -1;
    if (!svc_core_name_ok(name)) {           /* the driver's own: "core." or the platform's name */
        log_printf(OMK_LOG_ERROR, "events: the driver's %s refused: the name must be \"core.<name>\" or \"%s.<name>\"",
                   name, drv_platform());
        return -1;
    }
    for (e = 1; e < OMK_EV_COUNT + nnamed; e++)
        if (str_ieq(defs[e].name, name))
            return -2;
    if (nnamed == EV_NAMED_MAX)
        return -4;
    e = OMK_EV_COUNT + nnamed++;
    defs[e].name = name;
    defs[e].size = data_size;
    defs[e].phases = phases;
    defs[e].install = 0;
    defs[e].owner = 0;
    *id = e;
    return 0;
}

/* The id of a named event, 0 none */
u32 ev_find(const char *name)
{
    u32 e;

    for (e = OMK_EV_COUNT; name && e < OMK_EV_COUNT + nnamed; e++)
        if (str_ieq(defs[e].name, name))
            return e;
    return 0;
}

/* From the declarer's hook: as ev_dispatch, for its own event only */
int ev_raise(omk_mod *x, u32 id, void *data, ev_orig_fn orig, void *ctx)
{
    if (!orig)
        return -1;
    if (drv_cpu()) {                        /* handlers run on CPU 0 only: elsewhere the firmware's own, as if none */
        orig(data, ctx);
        return 1;
    }
    if (id < OMK_EV_COUNT || id >= OMK_EV_COUNT + nnamed || defs[id].owner != x) {
        orig(data, ctx);
        return 1;
    }
    return ev_dispatch(id, data, orig, ctx);
}

void ev_drop_module(omk_mod *m)
{
    u32 i, k = 0;

    for (i = 0; i < nhandlers; i++)
        if (handlers[i].mod != m)
            mem_copy(&handlers[k++], &handlers[i], sizeof(handlers[0]));
    nhandlers = k;
}

/* Priority from OMKIT.INI: [NAME] event_<event> = off | number */
static void apply_config(handler_t *h)
{
    static const char prefix[] = "event_";
    char key[40];
    const char *name = ev_name(h->event), *val;
    u32 i;

    for (i = 0; prefix[i]; i++)
        key[i] = prefix[i];
    int prio;

    while (*name && i < sizeof(key) - 1)
        key[i++] = *name++;
    key[i] = 0;
    val = cfg_str(h->mod->name, key, 0);
    if (!val)
        return;
    if (str_ieq(val, "off")) {
        h->off = 1;
        return;
    }
    prio = cfg_int(h->mod->name, key, 0x7fffffff);
    if (prio == 0x7fffffff)
        log_printf(OMK_LOG_WARN, "config: [%s] %s = %s, expected off or a number", h->mod->name, key, val);
    else
        h->priority = prio;
}

/* Sort by priority, ties keep registration order (module load order); then the hooks */
void ev_activate(void)
{
    u32 e, i, k, p, n;
    int rc;

    for (i = 0; i < nhandlers; i++)
        apply_config(&handlers[i]);
    for (e = 1; e < OMK_EV_COUNT + nnamed; e++) {
        n = 0;
        for (p = 0; p < PHASES; p++) {
            counts[e][p] = 0;
            for (i = 0; i < nhandlers; i++) {
                handler_t *h = &handlers[i];

                if (h->event != e || h->phase != (1u << p) || h->off)
                    continue;
                if (counts[e][p] == HANDLERS_MAX / 4) {
                    log_printf(OMK_LOG_WARN, "event %s: more than %u handlers %s, %s not called", defs[e].name, HANDLERS_MAX / 4,
                               phase_names[p], h->mod->name);
                    continue;
                }
                for (k = counts[e][p]; k && lists[e][p][k - 1]->priority < h->priority; k--)
                    lists[e][p][k] = lists[e][p][k - 1];
                lists[e][p][k] = h;
                counts[e][p]++;
                n++;
            }
            for (k = 0; k < counts[e][p]; k++)
                log_printf(OMK_LOG_INFO, "event %s: %u. %s %s priority %d", defs[e].name, k + 1, lists[e][p][k]->mod->name,
                           phase_names[p], lists[e][p][k]->priority);
        }
        for (i = 0; i < nhandlers; i++)
            if (handlers[i].event == e && handlers[i].off)
                log_printf(OMK_LOG_INFO, "event %s: %s handler off in OMKIT.INI", defs[e].name, handlers[i].mod->name);
        if (!n)
            continue;
        if (e < OMK_EV_COUNT)               /* core's own hooks: one step of the start record, "*" */
            rc = mod_start_step("*", 0) ? 5 : drv_ev_install(e);
        else if (!defs[e].owner)            /* the driver's own: raised inside core's hooks, always in */
            rc = 0;
        else if (defs[e].owner->state != MOD_RUNNING)
            rc = 4;
        else if (defs[e].install) {         /* a named event: its declarer puts its hook in, a step of the extension's
                                               own (never off here: an extension that is off was not loaded) */
            mod_start_step(defs[e].owner->name, defs[e].owner->crc);
            rc = defs[e].install(e);
        } else
            rc = 0;
        installed[e] = !rc;
        if (rc == 5)
            log_printf(OMK_LOG_ERROR, "event %s: hook not installed (off by the start record); handlers will not be "
                       "called", defs[e].name);
        else if (rc)
            log_printf(OMK_LOG_ERROR, "event %s: hook not installed, code %d; handlers will not be called", defs[e].name, rc);
        else
            log_printf(OMK_LOG_INFO, "event %s: hook installed, %u handlers", defs[e].name, n);
    }
    active = 1;
}

static void run_phase(omk_ev *ev, u32 p, void *data)
{
    u32 i;

    for (i = 0; i < counts[ev->event][p]; i++) {
        handler_t *h = lists[ev->event][p][i];

        if (p == 0 || p == 4) {             /* notification: own copy, the original data must stay untouched */
            u8 copy[DATA_MAX];

            mem_copy(copy, data, defs[ev->event].size);
            h->fn(ev, copy, h->ctx);
        } else {
            h->fn(ev, data, h->ctx);
        }
    }
}

void ev_next(omk_ev *ev)
{
    u32 e = ev->event;

    if (ev->pos < counts[e][2]) {
        handler_t *h = lists[e][2][ev->pos++];

        h->fn(ev, ev->data, h->ctx);
    } else if (!ev->called) {
        ev->called = 1;
        ev->orig(ev->data, ev->ctx);
    }
}

/* One invocation of an event's handlers at a time (omk_ev lives on this stack, the handlers keep their own state).
 * The hooks call this from firmware tasks of CPU 0, so two things can find the event busy:
 *  - the same task again: a handler, or the original it called, reached the hook once more. The original runs alone -
 *    the usual guard against recursion (counted in nested);
 *  - another task, which preempted the first one inside its handlers. It is not made to wait: the hook sits in a
 *    firmware task that may hold firmware locks or have dispatching disabled, where a sleep fails or blocks what the
 *    first task needs to finish. It gets the original alone too - what the firmware does without OMKit - and the
 *    call is counted apart (contended, a warning in the log): the handlers did not see it.
 * The check and the claim are one step under drv_lock: without it a task switch between them let two tasks run the
 * handlers together, and the first to finish cleared the flag under the other */
int ev_dispatch(u32 event, void *data, ev_orig_fn orig, void *ctx)
{
    omk_ev ev;
    u32 st;
    int me, taken;

    if (!active || event >= OMK_EV_COUNT + nnamed) {
        orig(data, ctx);
        return 1;
    }
    me = drv_task_current(0);               /* the caller: hooks call handlers on CPU 0 only */
    st = drv_lock();
    taken = !busy[event];
    if (taken) {
        busy[event] = 1;
        owner[event] = me;
        fires[event]++;
    } else if (owner[event] == me) {        /* also when the task is unknown both times: taken as the same one */
        nested[event]++;
    } else {
        contended[event]++;
    }
    drv_unlock(st);
    if (!taken) {
        orig(data, ctx);
        return 1;
    }
    ev.event = event;
    ev.pos = 0;
    ev.called = 0;
    ev.data = data;
    ev.orig = orig;
    ev.ctx = ctx;
    run_phase(&ev, 0, data);
    run_phase(&ev, 1, data);
    ev_next(&ev);                           /* REPLACE chain; with no handlers, the original right away */
    run_phase(&ev, 3, data);
    run_phase(&ev, 4, data);
    busy[event] = 0;                        /* one word, by the owner: no lock needed to give it back */
    return ev.called;
}

int ev_defer(omk_mod *m, void (*fn)(void *arg), void *arg)
{
    u32 st, n;

    if (!fn || drv_cpu() != 0)
        return -1;
    st = drv_lock();
    n = (q_tail + 1) % DEFER_MAX;
    if (n == q_head) {
        q_lost++;
        drv_unlock(st);
        return -1;
    }
    queue[q_tail].mod = m;
    queue[q_tail].fn = fn;
    queue[q_tail].arg = arg;
    q_tail = n;
    drv_unlock(st);
    if (!core_in_task())                    /* the lock is released: the core task runs the call now, not at the end of
                                               its wait (up to 250 ms). Not from the core task itself (a periodic call
                                               that defers): the call runs at its next pass anyway, and a wake at
                                               every pass would turn the loop into a spin */
        drv_wake();
    return 0;
}

/* Deferred calls: only those queued when the pass begins. A call queued meanwhile - by one of these calls or by
 * another task - runs at the next pass (ev_defer wakes the core task for it unless the core task itself deferred; then
 * the pass after the loop's wait, at most 250 ms). Draining until the queue is empty would never end with a call that
 * defers itself again, and the core task would do nothing else: no power acknowledgement, no log, no store */
void ev_service(u32 now)
{
    u32 st, e, lost, left;
    void (*fn)(void *arg);
    void *arg;

    st = drv_lock();
    left = (q_tail + DEFER_MAX - q_head) % DEFER_MAX;
    drv_unlock(st);
    for (; left; left--) {
        st = drv_lock();
        fn = queue[q_head].fn;              /* only this function moves q_head: the entries counted are still there */
        arg = queue[q_head].arg;
        q_head = (q_head + 1) % DEFER_MAX;
        drv_unlock(st);
        fn(arg);
    }
    st = drv_lock();
    lost = q_lost;
    q_lost = 0;
    drv_unlock(st);
    if (lost)
        log_printf(OMK_LOG_WARN, "events: defer queue full, %u calls lost", lost);
    if ((int)(now - next_stats) < 0)
        return;
    next_stats = now + STATS_MS;
    for (e = 1; e < OMK_EV_COUNT + nnamed; e++) {
#ifdef OMK_DEBUG
        u32 other = drv_ev_other_cpu(e);

        if (installed[e] && (fires[e] != logged_fires[e] || other + nested[e] != logged_skips[e])) {
            logged_fires[e] = fires[e];
            logged_skips[e] = other + nested[e];
            log_printf(OMK_LOG_DEBUG, "event %s: %u calls, %u without handlers on another cpu, %u nested", defs[e].name, fires[e],
                       other, nested[e]);
        }
#endif
        if (contended[e] != logged_contended[e]) {
            logged_contended[e] = contended[e];
            log_printf(OMK_LOG_WARN, "event %s: %u calls came from another task while the handlers were running, "
                       "the handlers did not see them", defs[e].name, contended[e]);
        }
    }
}
