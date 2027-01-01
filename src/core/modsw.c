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
                         (int)INI_SWITCH == OMK_MODSW_SWITCH ? 1 : -1];

#define SETS_MAX 32                         /* settings of all modules */
#define SETS_AT (1 + MOD_MAX)               /* the settings' rows: after all the modules' */
#define ROWS (SETS_AT + SETS_MAX)
static struct {
    char name[OMM_NAME + 1];                /* the module's */
    const omm_setting *set;                 /* in the module's memory, 0 - the module's own switch */
    const char *value;                      /* its word in the config table, 0 - no line that can be changed */
    u8 start, card, on;                     /* as read at start; what the card has; the choice */
    u8 fixed;                               /* a setting's OMK_MODSW_NO_LINE or OMK_MODSW_ODD */
    u8 sent;                                /* in a save that failed: the card may have it. In every one until one is through */
} rows[ROWS];
static u32 nrows, nsets;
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

/* The rows in use, for (i = 0; i < ROWS; i = next_row(i)) */
static u32 next_row(u32 i)
{
    return ++i == nrows ? SETS_AT + (nsets ? 0 : SETS_MAX) : i == SETS_AT + nsets ? ROWS : i;
}

/* Row i as the log names it: "[modules] HELLO", "[HELLO] greet" */
static const char *section(u32 i)
{
    return rows[i].set ? rows[i].name : "modules";
}

static const char *key_of(u32 i)
{
    return rows[i].set ? rows[i].set->key : i ? rows[i].name : "enabled";
}

/* Not all on the card: a choice, or the end of a save that failed. That one is pending also when the choices are back to
 * what the card had, or the next start would act on it (ini_open) */
static int pending(void)
{
    u32 i;

    for (i = 0; nrows && i < ROWS; i = next_row(i))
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

static int choose(u32 i, int on)
{
    u32 st;
    int rc = -1;

    if (!rows[i].value)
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

static int sw_set(u32 i, int on)
{
    return i < nrows ? choose(i, on) : -1;
}

/* Setting j of the module of row i: its row, or 0. One of a module that runs: its rows never go */
static u32 set_row(u32 i, u32 j)
{
    u32 k;

    for (k = SETS_AT; i && i < nrows && k < SETS_AT + nsets; k++)
        if (str_ieq(rows[k].name, rows[i].name) && !j--)
            return k;
    return 0;
}

static int sw_settings(u32 i)
{
    int n = 0;

    if (i >= nrows)
        return -1;
    while (set_row(i, (u32)n))
        n++;
    return n;
}

static int sw_setting(u32 i, u32 j, omk_modsw_setting *out)
{
    u32 k = set_row(i, j);

    if (!k)
        return -1;
    mem_set(out, 0, sizeof(*out));
    mem_copy(out->key, rows[k].set->key, sizeof(out->key));
    mem_copy(out->label, rows[k].set->label, sizeof(out->label));
    out->on = rows[k].on;                   /* one byte: no lock */
    out->start = rows[k].start;
    out->fixed = rows[k].fixed;
    return 0;
}

static int sw_setting_set(u32 i, u32 j, int on)
{
    u32 k = set_row(i, j);

    return k ? choose(k, on) : -1;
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

static const omk_modsw svc = {OMK_MODSW_VERSION, sizeof(omk_modsw), sw_count, sw_why, sw_row, sw_set, sw_state,
                              sw_settings, sw_setting, sw_setting_set};

void modsw_offer(void)
{
    bad = open_rows();
    block = ini_block();
    if (svc_offer_core(OMK_MODSW_SVC, OMK_MODSW_VERSION, &svc, sizeof(svc)))
        log_printf(OMK_LOG_ERROR, "services: core's module switches not offered");
}

/* A zero-terminated text of 1 to max printable characters, in a field of cap bytes */
static int is_text(const char *s, u32 cap, u32 max)
{
    u32 n;

    for (n = 0; n < cap && s[n]; n++)
        if (s[n] < ' ' || s[n] > '~')
            return 0;
    return n && n <= max && n < cap;
}

/* The settings in a module's file, checked whole: 0, or why not. What follows the rows is a later kind's */
static const char *check_settings(const u8 *at, u32 size, u32 *count)
{
    const omm_setting *s = (const omm_setting *)(at + 4);
    u32 i, k, n = size < 4 ? 0 : at[2] | at[3] << 8;

    if (size < 4 || (at[0] | at[1] << 8) != 1)
        return "of a version this core does not know";
    if (!n || n > OMM_SETS || size < 4 + n * sizeof(*s))
        return "damaged";
    for (i = 0; i < n; i++) {
        if (!is_text(s[i].key, sizeof(s[i].key), sizeof(s[i].key) - 1) || !is_text(s[i].label, sizeof(s[i].label), OMM_SET_LABEL))
            return "damaged";
        for (k = 0; k < i; k++)
            if (str_ieq(s[k].key, s[i].key))
                return "damaged";
    }
    *count = n;
    return 0;
}

void modsw_module(const omk_mod *m)
{
    const omm_setting *s = 0;
    const char *why = 0;
    u32 i, n = 0, k, st;

    for (i = 0; i < m->res_count && !s; i++)
        if (m->dir[i].type == OMK_RES_SETTINGS && !m->dir[i].id) {
            why = m->dir[i].flags & OMM_RES_ONDEMAND ? "damaged" : check_settings(m->res + m->dir[i].offset, m->dir[i].size, &n);
            s = (const omm_setting *)(m->res + m->dir[i].offset + 4);
        }
    if (why)
        log_printf(OMK_LOG_WARN, "module %s: its settings are %s, not shown", m->name, why);
    for (i = 0; i < n && !why && nrows; i++) {
        if (s[i].kind != OMM_SET_SWITCH)
            continue;
        if (nsets == SETS_MAX) {
            log_printf(OMK_LOG_WARN, "module %s: more than %u settings on the card, %s and those after it not shown", m->name,
                       SETS_MAX, s[i].key);
            break;
        }
        k = SETS_AT + nsets;
        mem_copy(rows[k].name, m->name, sizeof(rows[k].name));
        rows[k].set = &s[i];
        rows[k].value = cfg_str(m->name, s[i].key, 0);
        rows[k].start = rows[k].card = rows[k].on = (u8)cfg_bool(m->name, s[i].key, !!s[i].def);
        if (!rows[k].value)
            rows[k].fixed = OMK_MODSW_NO_LINE;
        else if (cfg_bool(m->name, s[i].key, -1) < 0) {
            rows[k].fixed = OMK_MODSW_ODD;
            rows[k].value = 0;
        }
        if (rows[k].fixed)
            log_printf(OMK_LOG_INFO, "config: [%s] %s: the menu cannot change it; on a computer, write \"%s = %s\" in [%s] of "
                       "OMKIT.INI", m->name, s[i].key, s[i].key, s[i].def ? "on" : "off", m->name);
        st = drv_lock();                    /* whole before the page's task sees it */
        nsets++;
        news++;
        drv_unlock(st);
    }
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

/* The save of these n choices ended. A change made meanwhile, or that this save had no room for, is saved next. Without
 * another save in this run the choices go back to what the card has */
static void done(const ini_switch *did, const u8 *row, u32 n, int ok, u32 now)
{
    u32 st = drv_lock(), i;
    int was = block, had = failed || away;

    block = ini_block();
    if (ok) {
        for (i = 0; i < n; i++) {
            rows[row[i]].card = (u8)did[i].on;
            rows[row[i]].sent = 0;
        }
        failed = away = 0;
        retry_ms = 0;
        tries = TRIES;
        first_ms = now;
    } else if (!block) {
        for (i = 0; i < n; i++)
            rows[row[i]].sent = 1;
        if (tries)
            tries--;
        fail_ms = now;
        retry_ms = retry_ms ? 2 * retry_ms : RETRY_MS;
        failed |= !tries;
    }
    if (block) {
        for (i = 0; i < ROWS; i = next_row(i))
            rows[i].on = rows[i].card;
        waiting = failed = away = 0;
    }
    news += block != was || (failed || away) != had;
    saving = 0;
    drv_unlock(st);
}

/* 1 - saved, and more may be to save */
static int save(u32 now, int last)
{
    ini_switch did[INI_SWITCHES];
    u8 row[INI_SWITCHES];
    int here = drv_card_mounted() && core_card_ok(), go;    /* [debug] card_writes = off: as with the card away */
    const char *why;
    u32 st, i, n = 0, k, t0;

    st = drv_lock();
    go = !saving && nrows && (last ? !block && pending() : (u32)due(now));
    if (go && !here) {
        go = 0;
        news += !away && !failed;
        away = 1;
    }
    saving |= go;
    for (k = 1; go && k < 2; k--)           /* first those of a save that failed, which are one save's at most */
        for (i = 0; i < ROWS && n < INI_SWITCHES; i = next_row(i))
            if (rows[i].sent == k && (k || rows[i].on != rows[i].card)) {
                row[n] = (u8)i;
                did[n].value = rows[i].value;
                did[n++].on = rows[i].on;
            }
    drv_unlock(st);
    if (!go)
        return 0;
    t0 = drv_ticks();
    why = ini_save(did, n, last);
    t0 = drv_ticks_since(t0) / 1000;
    if (why)
        log_printf(OMK_LOG_WARN, "config: OMKIT.INI not saved%s: %s (%u ms)", last ? " at the power-off" : "", why, t0);
    else {
        log_printf(OMK_LOG_INFO, "config: OMKIT.INI saved%s in %u ms", last ? " at the power-off" : "", t0);
        for (i = 0; i < n; i++)
            if (did[i].on != rows[row[i]].card)
                log_printf(OMK_LOG_INFO, "config: [%s] %s = %s from the next start", section(row[i]), key_of(row[i]),
                           did[i].on ? "on" : "off");
    }
    done(did, row, n, !why, now);
    return !why;
}

/* Each choice as the page made it, so that a log tells a choice taken back or lost from one never made. In core's task: the
 * page's own must not wait for the log. A choice made and taken back within one pass is not logged */
static void tell(void)
{
    static u32 told;
    static u8 was[ROWS];                    /* the row's choice in the log, 0 - none: the start's */
    u32 i;
    u8 on;

    if (told == edits)
        return;
    told = edits;
    for (i = 0; i < ROWS; i = next_row(i)) {
        on = rows[i].on;                    /* one byte: no lock */
        if (on + 1 == (was[i] ? was[i] : rows[i].start + 1))
            continue;
        was[i] = on + 1;
        log_printf(OMK_LOG_INFO, "config: chosen: %s%s%s = %s", rows[i].set ? rows[i].name : "", rows[i].set ? " " : "",
                   key_of(i), on ? "on" : "off");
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
    while (nrows && save(omk_ms(), 1))      /* more changes than one save takes: the next */
        ;
}
