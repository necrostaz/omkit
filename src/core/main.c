/* core: startup in the loader task, config, log, store, service loop. */
#include "omk_api.h"
#include "omk_core.h"
#include "omk_ini.h"
#include "omk_ev.h"
#include "omk_power.h"
#include "omk_prof.h"
#include "omk_isp.h"
#include "omk_look.h"
#include "omk_nd.h"
#include "omk_taskdump.h"
#include "omk_hook.h"
#include "omk_log.h"
#include "omk_store.h"
#include "omk_mod.h"
#include "omk_debug.h"
#include "omk_shoot.h"
#include "omk_handsfree.h"
#include "omk_dsp.h"
#include "omk_memprobe.h"

#define SERVICE_MS 250
#define CORE_STORE_SIZE 256
#define KEY_BOOTS 1                         /* 2 and 3 were used by the reboot loop protection (0.55-0.56, removed) */
#define KEY_ENDED 4                         /* 1 - the last run reached the card-off gate of a power-off */
#define KEY_RUN 5                           /* the last run's name */

#define STACK_FILL 0x57ac57acu
#define STACK_REPORT_MS 10000
#define STACK_LOW 2048                      /* less free than this - warning */

extern u32 __bss_start[], __bss_end[], __stack_bottom[], __stack_top[];

/* core stack: filled with a pattern at startup; the untouched pattern later shows how much of it was used (core.ld, 16 KB) */
static void stack_mark(void)
{
    u32 here, *p;

    for (p = __stack_bottom; (uptr)p < (uptr)&here - 256; p++)
        *p = STACK_FILL;
}

/* 1 - the caller runs in the core task: its stack is core's own (the loader's task, core.ld). No firmware call */
int core_in_task(void)
{
    u32 here;

    return (uptr)&here >= (uptr)__stack_bottom && (uptr)&here < (uptr)__stack_top;
}

static u32 stack_used(void)
{
    u32 *p = __stack_bottom;

    while (p < __stack_top && *p == STACK_FILL)
        p++;
    return (u32)((uptr)__stack_top - (uptr)p);
}

/* Core's own stack, every STACK_REPORT_MS: a warning once when little of it was never used (both builds: an error of
 * core itself); the debug build also logs the use */
static void stack_service(u32 now)
{
    static u32 last;
    static int warned;
    u32 used, size = (u32)((uptr)__stack_top - (uptr)__stack_bottom);

    if (now - last < STACK_REPORT_MS)
        return;
    last = now;
    used = stack_used();
    log_printf(OMK_LOG_DEBUG, "stack: %u of %u bytes used", used, size);
    if (size - used < STACK_LOW && !warned) {
        warned = 1;
        log_printf(OMK_LOG_WARN, "stack: only %u bytes never used", size - used);
    }
}

static const char *const level_names[] = {"off", "error", "warn", "info", "debug"};
/* run_logs: a log file per power-on, dropped (a file made at every start); still known, so that an old
 * OMKIT.INI gets no warning, and ignored. The keys of the second list are a debug build's: a release build does not
 * know them ("[core] KEY unknown") and reads none */
static const char *const core_keys[] = {"log", "log_level", "run_logs", "fw_heap", "fw_heap_limit", "dsp_service",
#ifdef OMK_DEBUG
                                         "core_events", "fw_cache_inv", "taskdump", "taskdump_every", "taskdump_base",
                                         "taskdump_stuck", "power_rescue",
#endif
};
static char run_id[9];

static int parse_level(const char *s)
{
    u32 i;

    for (i = 0; i < sizeof(level_names) / sizeof(level_names[0]); i++)
        if (str_ieq(s, level_names[i]))
            return i;
    return -1;
}

/* Power-on name: 8 hex digits from the time counter and the startup timeline, their jitter gives different values */
static void make_run_id(void)
{
    char name[21];
    u32 i, time, h = drv_ticks();

    for (i = 0; drv_boot_event(i, name, &time); i++)
        h = (h << 7 | h >> 25) ^ time;
    for (i = 0; i < 8; i++)
        run_id[i] = "0123456789ABCDEF"[(h >> (28 - 4 * i)) & 15];
    run_id[8] = 0;
}

/* The run's header in CORE.LOG, which holds the runs one after another: the start's date and time by the camera's clock,
 * the build, the run id. The modules' versions follow when they are loaded (modules_load) */
static void log_header(void)
{
    drv_date_t d;
    char when[20];
    u32 v[6], i, k = 0;

    drv_date(&d);
    v[0] = d.year;
    v[1] = d.month;
    v[2] = d.day;
    v[3] = d.hour;
    v[4] = d.minute;
    v[5] = d.second;
    for (i = 0; i < 6; i++) {               /* yyyy-mm-dd hh:mm:ss */
        u32 width = i ? 2 : 4, x = v[i], p = width;

        while (p--) {
            when[k + p] = '0' + x % 10;
            x /= 10;
        }
        k += width;
        when[k++] = i == 2 ? ' ' : i == 5 ? 0 : i < 2 ? '-' : ':';
    }
    /* The version and the build's kind as one text of the image: "OMKit core 1.46 release" (tools/buildcheck.py reads it) */
    log_banner("======== OMKit core " CORE_VERSION " " CORE_KIND " (%s), %s, run %s, started %s ========", CORE_BUILD, drv_name(), run_id,
               d.year >= 2000 && d.year < 2100 && d.month >= 1 && d.month <= 12 ? when : "?");
}

static void setup_log(int cfg_state)
{
    const char *lvl_text = cfg_str("core", "log_level", "info"), *sec, *key, *val;
    int lvl = parse_level(lvl_text), bad_level = lvl < 0;
    u32 i, k, bad, first;

    if (bad_level)
        lvl = OMK_LOG_INFO;
    log_setup(cfg_bool("core", "log", 1), lvl);
    log_header();
    if (lvl > LOG_MAX)
        log_printf(OMK_LOG_WARN, "config: log_level = %s is only in a debug build, using %s", lvl_text, level_names[LOG_MAX]);
    log_printf(OMK_LOG_INFO, cfg_state > 0 ? "config OMKIT.INI" :
               cfg_state == 0 ? "config: no OMKIT.INI, template written, defaults used" :
                                "config: no OMKIT.INI and cannot write template, defaults used");
    if (bad_level)
        log_printf(OMK_LOG_WARN, "config: log_level '%s' unknown, using info", lvl_text);
    bad = cfg_bad_lines(&first);
    if (bad)
        log_printf(OMK_LOG_WARN, "config: %u lines not understood, first at line %u", bad, first);
    for (i = 0; i < cfg_count(); i++) {
        cfg_entry(i, &sec, &key, &val);
        if (!str_ieq(sec, "core"))
            continue;
        for (k = 0; k < sizeof(core_keys) / sizeof(core_keys[0]) && !str_ieq(key, core_keys[k]); k++)
            ;
        if (k == sizeof(core_keys) / sizeof(core_keys[0]))
            log_printf(OMK_LOG_WARN, "config: [core] %s unknown", key);
    }
#ifndef OMK_DEBUG
    /* The sections of the debug build in OMKIT.INI: one line for all their keys; none is read */
    for (i = 0, bad = 0, sec = key = ""; i < cfg_count(); i++) {
        const char *s, *q;

        cfg_entry(i, &s, &q, &val);
        if (cfg_debug_section(s) && !bad++) {
            sec = s;
            key = q;
        }
    }
    if (bad)
        log_printf(OMK_LOG_WARN, "config: %u keys are only in a debug build and are not read (the first: [%s] %s)", bad, sec, key);
#endif
}

static int spare_state;                     /* core_spare: 0 - not asked for, 1 - added, -1 - none to add */

/* Firmware heap as a reserve for module data: only with fw_heap = on and a limit set */
static void setup_memory(void)
{
    u32 limit = 0;
    int on = cfg_bool("core", "fw_heap", 0), r = cfg_size("core", "fw_heap_limit", &limit);

    if (r < 0)
        log_printf(OMK_LOG_WARN, "config: fw_heap_limit '%s' is not a size", cfg_str("core", "fw_heap_limit", ""));
    if (on && (r <= 0 || !limit)) {
        log_printf(OMK_LOG_WARN, "config: fw_heap = on needs fw_heap_limit, firmware heap stays off");
        on = 0;
    }
    mem_setup(on, limit);
    if (on)
        log_printf(OMK_LOG_INFO, "memory: firmware heap allowed, limit %u", limit);
#ifdef OMK_DEBUG
    mem_probe_setup();                      /* [debug] mem_probe: its range is kept out of the spare memory */
    if (!cfg_bool("debug", "spare", 1)) {   /* a probe of something else on the camera without spare memory's unknowns */
        mem_keep_out(0, 0xffffffffu);
        log_printf(OMK_LOG_WARN, "memory: spare memory left alone for this run ([debug] spare = off)");
    }
    if (fxphase_early() || cfg_bool("debug", "dsp_spare", 0))
        core_spare();                       /* a debug build's probes and bench at start, without a look */
#endif
}

/* Spare memory (omk_drv.h DRV_MEM_SPARE), if the platform lends any: the grain's tile there for good, so that the
 * general regions keep room for the modules and the image engine's blocks. Its users are the look's alone (the grain,
 * the effects in RAW): taken when a module takes the look (look_enable), never marked or watched without one. Once */
void core_spare(void)
{
    if (spare_state)
        return;
    spare_state = mem_spare_add() ? 1 : -1;
    if (spare_state < 0)
        log_printf(OMK_LOG_INFO, "memory: no spare memory: the general regions alone");
}

/* After the modules: who holds what - core's services, the effects in RAW, the DSP service, the look's job hooks,
 * spare memory and the arena. Two lines (omk_core.h CORE_*_FMT): what is installed in the firmware and taken in
 * memory, and for whom */
static void log_scopes(void)
{
    u32 total, used, largest, st = 0, sp = 0, spl;
    const char *p = prof_owner(), *l = look_owner(), *i = isp_owner(), *g = grain_owner();
    const char *fx = fxphase_on() ? "on" : "off", *dsp = dsp_ready() ? "on" : "off", *in = grain_hooked() ? "in" : "out";

    log_printf(OMK_LOG_INFO, CORE_SERVICES_FMT, p ? p : "-", l ? l : "-", i ? i : "-", g ? g : "-");
    mem_arena(&total, &used, &largest);
    if (spare_state > 0 && mem_spare(&st, &sp, &spl) != MEM_SPARE_NONE)
        log_printf(OMK_LOG_INFO, CORE_STATE_USED_FMT, fx, dsp, in, sp, st, used, total);
    else
        log_printf(OMK_LOG_INFO, CORE_STATE_FMT, fx, dsp, in, spare_state ? "none" : "untouched", used, total);
}

#ifdef OMK_DEBUG
static u32 restart_cause;                   /* the firmware's restart word, read before anything else */

/* The causes 0x60058afa prints for the word (its strings at 0x6007bfd4..) */
static const char *restart_name(u32 v)
{
    switch (v) {
    case 2:
        return "CPU1 ADDEC De Reboot";
    case 3:
        return "Heap Destroy";
    case 5:
        return "CPU2 ADDEC De Reboot";
    case 16:
        return "ARM De Reboot";
    case 255:
        return "the NMI path";
    default:
        return "no text in the firmware";
    }
}
static void log_diagnostics(void)
{
    omk_crash c;
    char name[21];
    u32 i, time, block, total, free, used, largest;

    log_printf(restart_cause ? OMK_LOG_WARN : OMK_LOG_INFO, "restart word (0x8ff000b0) at start: %08x (%s; it keeps the last "
               "restart the firmware asked for - it may be an old one)", restart_cause, restart_name(restart_cause));
    for (i = 0; i < OMK_CPUS; i++)
        if (drv_crash_read(i, &c))
            log_printf(OMK_LOG_WARN, "NMI record cpu %u: task %u cause %08x regs %08x %08x %08x %08x", i, c.task, c.cause,
                       c.regs[0], c.regs[1], c.regs[4], c.regs[5]);
    if (log_level() < OMK_LOG_DEBUG)
        return;
    mem_arena(&total, &used, &largest);
    log_printf(OMK_LOG_DEBUG, "cpu %u, arena %u of %u used, largest free %u", drv_cpu(), used, total, largest);
    for (i = 0; drv_boot_event(i, name, &time); i++)
        if (str_ieq(name, "FastEndCb") || str_ieq(name, "MainStart"))
            log_printf(OMK_LOG_DEBUG, "boot %s at %u ms", name, time / 1000);
    for (i = 0; drv_fwheap_class(i, &block, &total, &free); i++)
        log_printf(OMK_LOG_DEBUG, "firmware heap %u: %u of %u blocks free", block, free, total);
}
#endif

static omk_store *core_store;
static int prev_ended = 1;                 /* count_boot: the previous run ended with a power-off */

/* Boot count; and whether the previous run ended with a power-off - if not, it was a reboot, a crash or the battery */
static void count_boot(omk_store *s)
{
    u32 boots = 0, ended = 1, zero = 0;
    char last[9] = {0};

    core_store = s;
    if (!s) {
        log_printf(OMK_LOG_ERROR, "store CORE: cannot open");
        return;
    }
    store_get(s, KEY_BOOTS, &boots, sizeof(boots));
    store_get(s, KEY_ENDED, &ended, sizeof(ended));
    store_get(s, KEY_RUN, last, 8);
    boots++;
    store_set(s, KEY_BOOTS, &boots, sizeof(boots), OMK_STORE_PERSIST);
    store_set(s, KEY_ENDED, &zero, sizeof(zero), OMK_STORE_PERSIST);
    store_set(s, KEY_RUN, run_id, 8, OMK_STORE_PERSIST);
    prev_ended = ended != 0;
    log_printf(OMK_LOG_INFO, "boot %u since the store was created", boots);
    if (!ended)
        log_printf(OMK_LOG_WARN, "the previous run %s did not end with a power-off: a reboot, a crash or the battery taken out",
                   last[0] ? last : "?");
}

int core_prev_ended(void)
{
    return prev_ended;
}

omk_store *core_store_handle(void)
{
    return core_store;
}

#ifdef OMK_DEBUG
const char *core_run(void)
{
    return run_id;
}
#endif

/* Power-off, at the card-off gate, just before the last save */
void core_mark_ended(void)
{
    u32 one = 1;

    if (core_store)
        store_set(core_store, KEY_ENDED, &one, sizeof(one), OMK_STORE_PERSIST);
    dbg_ended();
}

/* Boot timing, a debug build's measurement (CONTRIBUTING 4.2): how soon the camera can take a picture after power-on. ms since power-on, as omk_ms: the
 * core's entry, the log open, the store, the power hooks and arena blocks, the modules; at ready one line with each
 * step and each module's load + init. Then, once each: the first half-press (looked for between the boot's steps and
 * at every pass after) and the first still (the profiles' shooting hook stamps it: a
 * still before CREATPRF's hooks are in is not seen), against ready - can the camera shoot before OMKit is ready, and
 * how soon does the user try. Watched BOOT_WATCH_MS after ready at most (the tick counter wraps at 1073 s) */
#ifdef OMK_DEBUG
#define LOG_MODS_MAX 160                    /* the modules' line: within the log's 192 characters */
#define BOOT_WATCH_MS 600000
static u32 bt_entry, bt_log, bt_store, bt_mods, bt_ready;
static u32 bt_half;                         /* the first half-press seen, ms; 0 - none yet */
static int bt_half_told, bt_still_told;
static u32 bt_app, bt_keys;                 /* the camera's state and keys at the first look, just after core's entry */
static int bt_looked;

void boot_poll(void)
{
    u32 app = 0, keys = 0;
    int st = drv_ui_state(&app, &keys);

    if (!bt_looked) {
        bt_looked = 1;
        bt_app = app;
        bt_keys = keys;
    }
    if (!bt_half && st == DRV_UI_HALF)
        bt_half = omk_ms() | 1;
}

/* What a still before the profile's hooks looks like: the shutter's keys and the camera's state at core's first look and
 * now, with the hooks in */
static void boot_state(void)
{
    u32 app = 0, keys = 0;

    drv_ui_state(&app, &keys);
    log_printf(OMK_LOG_DEBUG, "boot: at core's start app %x, keys %02x; now, the last run's profile done, app %x, keys %02x",
               bt_app, bt_keys, app, keys);
}

static const char *before_after(u32 t)
{
    return (s32)(t - bt_ready) < 0 ? "before" : "after";
}

static u32 apart(u32 t)
{
    return (s32)(t - bt_ready) < 0 ? bt_ready - t : t - bt_ready;
}

static void boot_report(void)
{
    char mods[LOG_MODS_MAX], name[21];
    u32 i, t, fast = 0;

    for (i = 0; drv_boot_event(i, name, &t); i++)
        if (str_ieq(name, "FastEndCb"))
            fast = t / 1000;
    modules_boot_times(mods, sizeof(mods));
    log_printf(OMK_LOG_INFO, "boot: ready at %u ms; the camera's own start ended at %u ms; core from %u: log %u, store %u, "
               "hooks %u, modules %u ms", bt_ready, fast, bt_entry, bt_log - bt_entry, bt_store - bt_log,
               bt_mods - bt_store, bt_ready - bt_mods);
    log_printf(OMK_LOG_INFO, "boot: modules (load+init ms): %s", mods);    /* its own line: the log's lines end at 192 */
}

/* The service loop, after ready: the first half-press and the first still, each logged once */
static void boot_watch(u32 now)
{
    drv_prof_info s;

    if ((bt_half_told && bt_still_told) || now - bt_ready > BOOT_WATCH_MS)
        return;
    boot_poll();
    if (bt_half && !bt_half_told) {
        bt_half_told = 1;
        log_printf(OMK_LOG_INFO, "boot: first half-press seen at %u ms, %u ms %s ready", bt_half, apart(bt_half),
                   before_after(bt_half));
    }
    if (!bt_still_told) {
        drv_prof_stats(&s);
        if (s.first_take) {
            u32 t = s.first_take / 1000;

            bt_still_told = 1;
            log_printf(OMK_LOG_INFO, "boot: first still at %u ms, %u ms %s ready", t, apart(t), before_after(t));
        }
    }
}
#else
#define boot_report() ((void)0)
#define boot_watch(now) ((void)(now))
#endif

/* Entry from the loader, in the OMK_LOAD task. Does not return: continues as the low-priority service loop */
void core_main(void)
{
    u32 *p, tick, deferred = 0, deferred_ms = 0;
    int cfg_state, loaded = 1, busy, wait_told = 0, dirs_ok, events = 1;

    for (p = __bss_start; p < __bss_end; p++)
        *p = 0;
    stack_mark();
    if (drv_check())                        /* another firmware: every address of the driver is wrong there, so no
                                               firmware function is called - no log either (it takes the firmware
                                               lock and opens a file). Back to the loader, silently */
        return;
#ifdef OMK_DEBUG
    restart_cause = drv_restart_cause();    /* before core does anything else */
#endif
#ifdef OMK_DEBUG
    bt_entry = omk_ms();
#else
    omk_ms();
#endif
    mem_init();
    make_run_id();
    cfg_state = cfg_load();
    dbg_setup(run_id);                      /* before the log's first line: its RAM ring gets the start too */
    dirs_ok = !core_card_ok() || (!omk_dir(LOG_DIR) & !omk_dir(STORE_DIR));   /* before the first log write and store */
    setup_log(cfg_state);
    log_hold(1);                            /* until the last run's profile is in: a card write waits for as long as the camera
                                               itself uses the card, and a fast first shot goes by meanwhile */
#ifdef OMK_DEBUG
    bt_log = omk_ms();
#endif
    boot_poll();
    if (!dirs_ok)
        log_printf(OMK_LOG_WARN, "cannot make the folders %s and %s", LOG_DIR, STORE_DIR);
    setup_memory();
#ifdef OMK_DEBUG
    log_diagnostics();
#endif
    count_boot(store_open("CORE", CORE_STORE_SIZE));
#ifdef OMK_DEBUG
    bt_store = omk_ms();
#endif
    boot_poll();
    if (mod_start_safe())                   /* before the last run's profile and its hooks: safe mode has none of them */
        log_printf(OMK_LOG_WARN, "safe mode: the last run's profile not set at the start (kept for the next)");
    else
        prof_boot(core_store);              /* the last run's profile in force at once: the first shot has it */
    store_save_now(core_store);             /* "not ended" (count_boot) on the card now, unless the profile's step of the start
                                               record took it along: a crash while modules load or hooks go in counts */
    log_hold(0);
#ifdef OMK_DEBUG
    boot_state();
#endif
    log_checkpoint("boot: config, log and store ready");
    /* SHOOT.RUN now, not after the modules: a scenario without hands must hold USB before the firmware applies its USB
     * choice - in the start with the cable in that is the card's mount, about when core starts (handsfree.c) */
    hf_setup(shoot_once());
#ifdef OMK_DEBUG
    events = cfg_bool("core", "core_events", 1);   /* a diagnostic switch: a release build always waits on the flag */
#endif
    if (drv_wait_init(events) > 0)
        log_printf(OMK_LOG_DEBUG, "boot: the core task waits on an event flag");
    else if (events)
        log_printf(OMK_LOG_WARN, "boot: no event flag for the core task, plain sleep");
    log_checkpoint("boot: installing power hooks");
    power_install();
    taskdump_setup(omk_ms());               /* before the modules: its buffer is taken from the arena first */
    dbg_start();                            /* its buffers too; the run before; the USB operations */
#ifdef OMK_DEBUG
    if (cfg_bool("debug", "dsp_bench", 1))
        dsp_start();                        /* the DSP service's mailbox, event and safe program for the bench over USB
                                               (a release build: fxphase_setup, when the look's owner takes the effects) */
#endif
    fxphase_boot();                         /* the effects in RAW ([optics]) are the look's: set up when a module takes
                                               the look (look_enable); here their keys alone, a debug build's probes */
#ifdef OMK_EMU
    {
        /* OMK_EMU: a build for running core in an emulator, never for a camera - a check of the thunks to the
         * firmware heap at boot */
        u32 block, total, before, after, back;
        void *p;

        drv_fwheap_class(1, &block, &total, &before);
        p = drv_fwheap_alloc(1000);
        drv_fwheap_class(1, &block, &total, &after);
        if (p)
            drv_fwheap_free(p);
        drv_fwheap_class(1, &block, &total, &back);
        log_printf(OMK_LOG_INFO, "emu: firmware heap %u: block %x, free %u -> %u -> %u", block, (u32)(uptr)p, before, after, back);
    }
#endif
#ifdef OMK_DEBUG
    bt_mods = omk_ms();
#endif
    boot_poll();
    if (power_running())
        loaded = modules_load();            /* 0 - a power-off began meanwhile: the rest as below */
    else
        loaded = 0;                         /* power-off already under way: load only if it does not happen */
    log_printf(OMK_LOG_INFO, "ready, api %u", omk_api_get()->version);
#ifdef OMK_DEBUG
    bt_ready = omk_ms();
#endif
    boot_report();
    if (loaded) {
        mod_start_done();                   /* past "ready": the start record's last write delays nothing */
        grain_fx();                         /* the effects' hooks when the modules took no grain */
        fxphase_modules();
        log_scopes();
        shoot_setup(omk_ms());              /* the test scenario after the modules: its presets are theirs */
    }
    log_checkpoint("boot: entering the service loop");
    if (power_running())
        log_flush();
    for (tick = SERVICE_MS;;) {
        u32 now;

        dbg_where(DBG_W_WAIT);
        drv_wait(tick);                     /* the power hooks cut it short */
        now = omk_ms();
        tick = SERVICE_MS;
        if (drv_wait_state() < 0 && !wait_told) {
            wait_told = 1;
            log_printf(OMK_LOG_WARN, "core: the event flag wait fails or returns at once again and again, plain sleep from now on");
        }
        dbg_where(DBG_W_POWER);
        if (!power_service(now)) {
            shoot_power_lost();             /* keys released, the scenario waits for the camera to shoot again */
            hf_service(now);                /* a restart of its own under way: its stages */
            continue;                       /* power-off or sleep: no card, no module work */
        }
        if (!loaded) {
            loaded = modules_load();
            if (loaded) {
                mod_start_done();
                grain_fx();
                fxphase_modules();
                log_scopes();
                shoot_setup(now);
            }
        }
        boot_watch(now);
        dbg_where(DBG_W_PROF);
        prof_service(now);                  /* first: a new profile's live view block is published right after a wake-up by
                                               the profile change, before the store's writes */
        hook_service(now);                  /* claimed sites the firmware put back to stock (sections unpacked again) */
        dbg_where(DBG_W_SHOOT);
        tick = shoot_service(now, SERVICE_MS);   /* sooner while a test scenario runs */
        hf_service(now);
        busy = power_writes_wait(now);     /* the camera's passing state read at every pass, even while it writes */
        if (busy && !deferred)
            deferred_ms = now;
        deferred += busy;
        if (!busy && deferred) {
            log_printf(OMK_LOG_DEBUG, "card: core writes waited %u ms, %u ticks, while the camera used the card, shot or the "
                       "lever was off", now - deferred_ms, deferred);
            deferred = 0;
        }
        dbg_where(DBG_W_STORE);
        if (!busy) {
            store_service(now);
            modsw_service(now);
        }
        dbg_where(DBG_W_MEM);
        mem_service(now);
#ifdef OMK_DEBUG
        mem_probe_service(now);
#endif
        dbg_where(DBG_W_OPTICS);            /* the effects in RAW (the optics: Bloom, Halation, the lens) */
        fxphase_service(now, busy);
        dbg_where(DBG_W_STACK);
        stack_service(now);
        dbg_where(DBG_W_EV);
        ev_service(now);
        dbg_where(DBG_W_LOOK);
        look_service(now);
        if (!prof_owned() && !look_owner())
            drv_draw_service(now);          /* core.draw without them: its drawing's upkeep is theirs otherwise */
        dbg_where(DBG_W_ISP);
        isp_service(now);
        dbg_where(DBG_W_GRAIN);
        grain_service(now);
        nd_service(now);                    /* the Live ND steps' GUI data back after the firmware unpacked it */
        dbg_where(DBG_W_MODULES);
        modules_tick(now);
        dbg_where(DBG_W_TASKDUMP);
        taskdump_service(now);
        dbg_where(DBG_W_DEBUG);
        dbg_service(now);
        tick = dbg_tick(tick);
        tick = look_tick(tick);
        dbg_where(DBG_W_LOG);
        if (!busy)
            log_service(now);
    }
}
