/* The service "core.modules" (omk_modsw.h): the choices, and when they go to the card (ini.c writes them). The page's
 * task and the core task share the rows under drv_lock; a save works on its own copy.
 *
 * Two places save, as core's stores: the service loop, while the camera leaves the card alone, and the last save of a
 * power-off (power.c: the card-off gate, once the core task has stopped its own card work, or the rescue). A save that
 * fails is tried TRIES times, then once for each later change; with the card away or in a computer's hands (USB) none is
 * tried, and it is made when the card is back. */
#include "omk_core.h"
#include "omk_debug.h"
#include "omk_ini.h"
#include "omk_log.h"
#include "omk_mod.h"
#include "omk_modsw.h"
#include "omk_power.h"
#include "omk_svc.h"

#define DELAY_MS 1500                       /* store.c's times for the modules' own settings */
#define LATEST_MS 12000
#define TRIES 3
#define RETRY_MS 3000                       /* after the first failure, twice that after the next */

/* The reasons are one list in two headers: the SDK does not see core's */
typedef char reasons_fit[(int)INI_BLOCKS == OMK_MODSW_CHANGED + 1 && (int)INI_LONG == OMK_MODSW_LONG &&
                         (int)INI_SWITCH == OMK_MODSW_SWITCH && 1 + MOD_MAX <= INI_SWITCHES ? 1 : -1];

static struct {
    char name[OMM_NAME + 1];
    const char *value;                      /* its word in the config table, 0 - no line */
    u8 start, card, on;                     /* as read at start; what the card has; the choice */
} rows[1 + MOD_MAX];
static u32 nrows;
static const char *bad;                     /* why there are no rows */
static int block;                           /* INI_* */
static u32 edits, seen;                     /* changes made; those the service loop has seen */
static u32 first_ms, last_ms, fail_ms, retry_ms, tries, news;
static u8 waiting, failed, away, saving;

static const char *add(u32 i, const char *name, const char *key)
{
    int on = cfg_bool("modules", key, 1);

    mem_copy(rows[i].name, name, str_len(name) + 1);
    rows[i].value = cfg_str("modules", key, 0);
    if (rows[i].value && cfg_bool("modules", key, -1) < 0)
        return "a line of [modules] is neither on nor off";
    rows[i].start = rows[i].card = rows[i].on = (u8)on;
    return 0;
}

/* The rows, as modules_load takes the file: names in its order, the last value of each. A section with a line that
 * modules_load would warn about is not shown at all: a person has it in hand */
static const char *open_rows(void)
{
    const char *sec, *key, *val, *why;
    char name[OMM_NAME + 1];
    u32 i, k, n = 1, first;

    if (cfg_bad_lines(&first))
        return "OMKIT.INI has a line core does not understand";
    why = add(0, "ENABLED", "enabled");
    for (i = 0; !why && i < cfg_count(); i++) {
        cfg_entry(i, &sec, &key, &val);
        if (!str_ieq(sec, "modules") || str_ieq(key, "enabled"))
            continue;
        if (omk_name_mod(name, key))
            return "[modules] has a name that is no module's";
        for (k = 1; k < n && !str_ieq(rows[k].name, name); k++)
            ;
        if (k < n)
            continue;
        if (n > MOD_MAX)
            return "[modules] has too many names";
        why = add(n++, name, key);
    }
    if (!why)
        nrows = n;
    return why;
}

/* Not all on the card: a choice, or the end of a save that failed. That one is pending also when the choices are back to
 * what the card had, or the next start would act on it (ini_open) */
static int pending(void)
{
    u32 i;

    for (i = 0; i < nrows; i++)
        if (rows[i].on != rows[i].card)
            return 1;
    return ini_open();
}

static int sw_count(void)
{
    return (int)nrows;
}

static int sw_why(const char **out)
{
    if (!bad)
        return -1;
    *out = bad;
    return 0;
}

static int sw_row(u32 i, omk_modsw_row *out)
{
    u32 st;

    if (i >= nrows)
        return -1;
    mem_set(out, 0, sizeof(*out));
    mem_copy(out->name, rows[i].name, sizeof(rows[i].name));
    st = drv_lock();
    out->on = rows[i].on;
    drv_unlock(st);
    out->start = rows[i].start;
    out->fixed = !rows[i].value;
    out->runs = i && mod_runs(rows[i].name);
    return 0;
}

static int sw_set(u32 i, int on)
{
    u32 st;
    int rc = -1;

    if (i >= nrows || !rows[i].value)
        return -1;
    st = drv_lock();
    if (!block) {
        if (rows[i].on != !!on) {
            rows[i].on = !!on;
            edits++;
        }
        rc = 0;
    }
    drv_unlock(st);
    return rc;
}

static int sw_state(u32 *out)
{
    u32 st, p;

    st = drv_lock();
    p = block ? 0 : pending();
    *out = (u32)block | (p ? OMK_MODSW_PENDING : 0) | (p && (failed || away) ? OMK_MODSW_FAILED : 0) | news << 16;
    drv_unlock(st);
    return 0;
}

static const omk_modsw svc = {OMK_MODSW_VERSION, sizeof(omk_modsw), sw_count, sw_why, sw_row, sw_set, sw_state};

void modsw_offer(void)
{
    bad = open_rows();
    block = ini_block();
    if (svc_offer_core(OMK_MODSW_SVC, OMK_MODSW_VERSION, &svc, sizeof(svc)))
        log_printf(OMK_LOG_ERROR, "services: core's module switches not offered");
}

/* Under drv_lock: 1 - a save is due now */
static int due(u32 now)
{
    if (seen != edits) {                    /* changed since the last pass */
        seen = edits;
        last_ms = now;
        if (!waiting || !tries)
            first_ms = now;
        waiting = 1;
        tries = failed ? 1 : TRIES;
        retry_ms = 0;
    }
    if (waiting && (block || !pending()))
        waiting = away = 0;                 /* back to what the card has, and sure to be: nothing to write */
    return waiting && tries && (now - last_ms >= DELAY_MS || now - first_ms >= LATEST_MS) &&
           (!retry_ms || now - fail_ms >= retry_ms);
}

/* The save of these choices ended. A change made meanwhile is saved next. Without another save in this run the choices go
 * back to what the card has */
static void done(const ini_switch *did, int ok, u32 now)
{
    u32 st = drv_lock(), i;
    int was = block, had = failed || away;

    block = ini_block();
    if (ok) {
        for (i = 0; i < nrows; i++)
            rows[i].card = (u8)did[i].on;
        failed = away = 0;
        retry_ms = 0;
        tries = TRIES;
        first_ms = now;
    } else if (!block) {
        if (tries)
            tries--;
        fail_ms = now;
        retry_ms = retry_ms ? 2 * retry_ms : RETRY_MS;
        failed |= !tries;
    }
    if (block) {
        for (i = 0; i < nrows; i++)
            rows[i].on = rows[i].card;
        waiting = failed = away = 0;
    }
    news += block != was || (failed || away) != had;
    saving = 0;
    drv_unlock(st);
}

static void save(u32 now, int last)
{
    ini_switch did[1 + MOD_MAX], sw[1 + MOD_MAX];
    int here = drv_card_mounted() && core_card_ok(), go;    /* [debug] card_writes = off: as with the card away */
    const char *why;
    u32 st, i, n, t0;

    st = drv_lock();
    go = !saving && nrows && (last ? !block && pending() : (u32)due(now));
    if (go && !here) {
        go = 0;
        news += !away && !failed;
        away = 1;
    }
    saving |= go;
    for (i = 0; i < nrows; i++)
        did[i].on = rows[i].on;
    drv_unlock(st);
    if (!go)
        return;
    for (i = n = 0; i < nrows; i++)
        if (rows[i].value) {
            sw[n].value = rows[i].value;
            sw[n++].on = did[i].on;
        }
    t0 = drv_ticks();
    why = ini_save(sw, n, last);
    t0 = drv_ticks_since(t0) / 1000;
    if (why)
        log_printf(OMK_LOG_WARN, "config: OMKIT.INI not saved%s: %s (%u ms)", last ? " at the power-off" : "", why, t0);
    else {
        log_printf(OMK_LOG_INFO, "config: OMKIT.INI saved%s in %u ms", last ? " at the power-off" : "", t0);
        for (i = 0; i < nrows; i++)
            if (did[i].on != rows[i].card)
                log_printf(OMK_LOG_INFO, "config: [modules] %s = %s from the next start", i ? rows[i].name : "enabled",
                           did[i].on ? "on" : "off");
    }
    done(did, !why, now);
}

/* Each choice as the page made it, so that a log tells a choice taken back or lost from one never made. In core's task: the
 * page's own must not wait for the log. A choice made and taken back within one pass is not logged */
static void tell(void)
{
    static u32 told;
    static u8 was[1 + MOD_MAX];             /* the row's choice in the log, 0 - none: the start's */
    u32 i;
    u8 on;

    if (told == edits)
        return;
    told = edits;
    for (i = 0; i < nrows; i++) {
        on = rows[i].on;                    /* one byte: no lock */
        if (on + 1 == (was[i] ? was[i] : rows[i].start + 1))
            continue;
        was[i] = on + 1;
        log_printf(OMK_LOG_INFO, "config: chosen: %s = %s", i ? rows[i].name : "enabled", on ? "on" : "off");
    }
}

void modsw_service(u32 now)
{
    tell();
    if (nrows && power_card_ok())
        save(now, 0);
}

void modsw_save_now(void)
{
    tell();
    if (nrows)
        save(omk_ms(), 1);
}
