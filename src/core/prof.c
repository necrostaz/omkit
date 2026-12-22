/* Picture profiles service (omk_prof.h). The driver shows the active profile to the UI and applies it to shooting;
 * here: who owns the service, the user's choices delivered to the owner in the core task,
 * upkeep of the driver hooks, counters in the log. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mod.h"
#include "omk_prof.h"
#include "omk_store.h"

/* The profile in force from core's start (prof_boot): the profiles are the driver's, in memory only - the camera itself
 * keeps Natural as its picture mode - so after power-on a shot used Natural's values until the owner (CREATPRF) loaded
 * and set its profile again (on a camera: a monochrome profile, a shot right after power-on came out in colour, Live
 * View turned mono 4.4 s after power-on). Core keeps the profile in force in its store (key KEY_PROF) and sets it at
 * its start, the hooks in, before the extensions and modules load; the owner takes over when it enables the service.
 * Kept with the owner's name: set only when OMKIT.INI has that module on, or the camera would show a profile nobody owns
 * for the whole loading. No owner by the end of the loading all the same (its file gone, its init failed): back to
 * Natural, and the profile is forgotten. The screens are told of it only once its sign is there (drv_prof_ui_hide): the
 * GUI reads the picture mode once at about 2.5 s, and with an owner that loads after that (listed after FILMLOOK) the
 * shooting screen's place for the sign stayed blank */
#define KEY_PROF 7                          /* store CORE; main.c 1, 4, 5 */
static omk_store *pstore;
static int early;                           /* the last run's profile set by core, no owner yet */
static int hidden;                          /* the UI is not told of it yet */
static int hooks_in;
typedef struct {
    u32 prof;
    char owner[OMM_NAME];                   /* the module that had the service, no 0 at the end when it is full */
} kept_t;
static kept_t kept;                         /* what the store has; prof OMK_PROF_NONE - nothing */

/* [core] fw_cache_inv: the firmware's own cache invalidation in the hooks of the picture mode screen instead of the read
 * eviction - not tried on the camera, a debug build's key; a release build always evicts by reading */
#ifdef OMK_DEBUG
#define FW_CACHE_INV cfg_bool("core", "fw_cache_inv", 0)
#else
#define FW_CACHE_INV 0
#endif

#define UPKEEP_MS 1000
#define STATS_MS 10000

static omk_mod *owner;
static omk_prof_fn owner_fn;
static void *owner_ctx;
static u32 seen_seq, upkeep_ms, warned;

/* A debug build's: the live view context once a second, a line a picture, the hooks' and the editors' counters */
#ifdef OMK_DEBUG
static u32 stats_ms, seen_takes, lv_ms;
static drv_lv_view lv_seen;
static int lv_bad, lv_logged;

static int same_bytes(const void *a, const void *b, u32 n)
{
    const u8 *x = a, *y = b;

    while (n--)
        if (*x++ != *y++)
            return 0;
    return 1;
}

/* Debug: the live view context, a line when it changes. Once a second */
static void watch_live_view(u32 now)
{
    drv_lv_view v;

    if (log_level() < OMK_LOG_DEBUG || now - lv_ms < 1000)
        return;
    lv_ms = now;
    mem_set(&v, 0, sizeof(v));
    if (drv_prof_lv_read(&v)) {
        if (!lv_bad)
            log_printf(OMK_LOG_DEBUG, "profiles: lv bad slot %u/%u", v.active, v.last);
        lv_bad = 1;
        return;
    }
    lv_bad = 0;
    if (lv_logged && same_bytes(&v, &lv_seen, sizeof(v)))
        return;
    lv_logged = 1;
    mem_copy(&lv_seen, &v, sizeof(v));
    log_printf(OMK_LOG_DEBUG, "profiles: lv slot %u/%u gen %x mode %u.%u desc %u flt %u,%u cc %u mc %u lvl/sh/gr %u,%u,%u", v.active,
               v.last, v.gen, v.mode, v.mode2, v.desc, v.filter, v.toning, v.cc, v.mc, v.level, v.shading, v.grain);
    log_printf(OMK_LOG_DEBUG, "profiles: lv sat/sh/gr/ct %u,%u,%u,%u s12 %u,%u tone %u,%u,%u (active profile %x)", v.sat, v.sharp,
               v.grad, v.contrast, v.s12[0], v.s12[1], v.tone[0], v.tone[1], v.tone[2], drv_prof_get());
}
static u32 ed_logged[2], ed_ms;           /* graphic editor counters last logged */
#endif
static drv_prof_info logged;
static u32 imp_logged[4];                   /* import counters last logged */

/* The profile set at the start: the screens may show it from now on */
static void show(void)
{
    if (!hidden)
        return;
    hidden = 0;
    drv_prof_ui_hide(0);
}

static int valid(u32 prof)
{
    u32 colors, monos, n = OMK_PROF_NUM(prof);

    if (prof == OMK_PROF_NONE)
        return 1;
    if (!drv_prof_count(&colors, &monos) || (prof & ~0x1fu) || !n)
        return 0;
    return n <= (OMK_PROF_IS_MONO(prof) ? monos : colors);
}

static const char *kind(u32 prof)
{
    return prof == OMK_PROF_NONE ? "stock" : OMK_PROF_IS_MONO(prof) ? "monochrome" : "colour";
}

int prof_count(u32 *colors, u32 *monos)
{
    u32 c = 0, m = 0;

    if (!drv_prof_count(&c, &m))
        c = m = 0;
    if (colors)
        *colors = c;
    if (monos)
        *monos = m;
    return c + m;
}

int prof_enable(omk_mod *m, omk_prof_fn fn, void *ctx)
{
    u32 c, mo;
    int rc;

    if (!m || m->state != MOD_LOADING)
        return -3;
    if (owner)
        return -2;
    if (!drv_prof_count(&c, &mo))
        return -1;
    /* On the card before and after: if the hooks take the camera down, the log shows how far it got (core 0.62 crashed
     * here before anything reached the card) */
    if (!hooks_in) {
        log_printf(OMK_LOG_INFO, "profiles: installing hooks");
        log_flush();
        rc = drv_prof_install(FW_CACHE_INV);
        if (rc) {
            log_printf(OMK_LOG_ERROR, "profiles: hooks not installed, code %d", rc);
            return -1;
        }
        hooks_in = 1;
    }
    early = 0;                              /* the owner's from now on (it sets its profile again in its init) */
    owner = m;
    owner_fn = fn;
    owner_ctx = ctx;
    drv_prof_stats(&logged);
    seen_seq = logged.ui_seq;
    log_printf(OMK_LOG_INFO, "profiles: %u colour and %u monochrome, owned by %s; stored picture mode %u", c, mo, m->name,
               drv_prof_stored_mode());
    log_flush();
    return 0;
}

int prof_set(omk_mod *m, u32 prof)
{
    if (!m || m != owner || !valid(prof))
        return -1;
    if (prof != OMK_PROF_NONE && !drv_prof_base()) {
        log_printf(OMK_LOG_WARN, "profiles: the stored picture mode (%u) is not the base one, %s profile %u not applied",
                   drv_prof_stored_mode(), kind(prof), OMK_PROF_NUM(prof));
        return -4;
    }
    drv_prof_set(prof);
    drv_prof_prepare();                     /* the block the shooting hook copies, now, not at the core loop's next pass: */
    drv_prof_flush();                       /* a still taken before it (the owner restoring its profile at start) has it */
    log_printf(OMK_LOG_INFO, "profiles: %s profile %u set by %s", kind(prof), OMK_PROF_NUM(prof), m->name);
    return 0;
}

int prof_owned(void)
{
    return owner != 0;
}

int prof_keeps(void)
{
    return owner || hooks_in;
}

u32 prof_get(void)
{
    return drv_prof_get();
}

int prof_mono_matrix(omk_mod *m, u32 filter, u32 level, const s16 *matrix)
{
    int rc;

    if (!m || m != owner || filter < 1 || filter > 8 || level < 1 || level > 3)
        return -1;
    rc = drv_prof_mono_matrix(filter, level, matrix);
    if (rc)
        log_printf(OMK_LOG_WARN, "profiles: monochrome filter %u level %u matrix not set, code %d", filter, level, rc);
    return rc;
}

int prof_mono_matrix_get(u32 filter, u32 level, s16 *matrix)
{
    int rc;

    if (!matrix || filter < 1 || filter > 8 || level < 1 || level > 3)
        return -1;
    rc = drv_prof_mono_matrix_get(filter, level, matrix);
    if (rc)
        log_printf(OMK_LOG_WARN, "profiles: monochrome filter %u level %u matrix not readable, code %d", filter, level, rc);
    return rc;
}

int prof_picture_size(u32 pic, u32 *w, u32 *h)
{
    if (!w || !h)
        return -1;
    return drv_prof_picture_size(pic, w, h);
}

/* A picture set again rewrites its object in place, and a screen of the camera may be drawing it (on a camera, a fresh
 * card restarted as the control panel opened 4.5 s after power-on, while the 40 profiles' pictures were being set). The
 * screens are many (the control panel, the picture mode screen, the menus, playback, the settings screens) and the
 * shooting screen shows the active profile's sign: so a set again goes through only on the plain shooting screen, and
 * not for the active profile's sign or panel cell there. A first set has no object of ours on any screen yet */
static int reset_unsafe(u32 pic)
{
    u32 app, keys, active = drv_prof_get();
    int rc = drv_ui_state(&app, &keys);

    if (rc != 0 || app != DRV_APP_SHOOTING) /* a passing state, a half-press, another screen, or not readable */
        return 1;
    return active != OMK_PROF_NONE && (pic == OMK_PIC_SHOOT(active, 0) || pic == OMK_PIC_SHOOT(active, 1) ||
                                       pic == OMK_PIC_PANEL(active, 0) || pic == OMK_PIC_PANEL(active, 1));
}

int prof_picture(omk_mod *m, u32 pic, u32 w, u32 h, const u8 *pixels)
{
    u32 ww, hh;
    int rc;

    if (!m || m != owner || !pixels || prof_picture_size(pic, &ww, &hh) || !w || w > ww || h != hh)
        return -1;
    /* Only a picture set again can wait: a first one does not (when every set waited, the control panel opened at
     * power-on held all 40 back for 25 s on a camera, once a whole run - no C1 icon on the panel) */
    if (!drv_prof_picture_fresh(pic) && reset_unsafe(pic))
        return -4;
    rc = drv_prof_picture(pic, w, h, pixels);
    if (rc)
        log_printf(OMK_LOG_WARN, "profiles: picture %x not set, code %d", pic, rc);
    else if (hidden && pic == OMK_PIC_SHOOT(drv_prof_get(), 0))
        show();
    return rc;
}

const char *prof_owner(void)
{
    return owner ? owner->name : 0;
}

static void forget(void)
{
    mem_set(&kept, 0, sizeof(kept));
    if (pstore)
        store_del(pstore, KEY_PROF);
}

void prof_drop_module(omk_mod *m)
{
    if (!owner || owner != m)
        return;
    drv_prof_set(OMK_PROF_NONE);
    show();
    forget();                               /* not set at the next start either: its owner may fail again */
    owner = 0;
    owner_fn = 0;
    log_printf(OMK_LOG_WARN, "profiles: %s failed to start, profiles stay in the list without an owner", m->name);
}

/* 1 - OMKIT.INI lets the module or extension of this name load (module.c's own conditions) */
static int owner_on(const char *name)
{
    return cfg_bool("modules", "enabled", 1) && (cfg_bool("modules", name, 0) || cfg_bool("extensions", name, 0));
}

/* main.c, before the extensions and modules load: the last run's profile in force from here (see KEY_PROF) */
void prof_boot(omk_store *s)
{
    char name[OMM_NAME + 1];
    u32 prof;
    int rc;

    pstore = s;
    if (!s || store_get(s, KEY_PROF, &kept, sizeof(kept)) != (int)sizeof(kept) || !valid(kept.prof))
        mem_set(&kept, 0, sizeof(kept));
    prof = kept.prof;
    if (prof == OMK_PROF_NONE)
        return;
    mem_copy(name, kept.owner, OMM_NAME);
    name[OMM_NAME] = 0;
    if (!owner_on(name)) {
        log_printf(OMK_LOG_INFO, "profiles: %s is off in OMKIT.INI, the last run's %s profile %u not set at the start", name,
                   kind(prof), OMK_PROF_NUM(prof));
        return;
    }
    if (drv_power_pending()) {              /* the lever already off again (the power hooks are not in yet) */
        log_printf(OMK_LOG_INFO, "profiles: a power-off under way, the last run's profile not set at the start");
        return;
    }
    if (!drv_prof_base()) {                 /* the camera's own picture mode is another one: it shows that */
        log_printf(OMK_LOG_INFO, "profiles: the stored picture mode (%u) is not the base one, the last run's %s profile %u "
                   "not set at the start", drv_prof_stored_mode(), kind(prof), OMK_PROF_NUM(prof));
        return;
    }
    if (mod_start_step("*PROF", 0)) {       /* a step of the start record: twice stopped in it, not a third time */
        log_printf(OMK_LOG_WARN, "profiles: the last run's %s profile %u not set at the start (the start record)", kind(prof),
                   OMK_PROF_NUM(prof));
        return;
    }
    log_printf(OMK_LOG_INFO, "profiles: installing hooks");
    log_flush();                            /* as prof_enable: on the card before the hooks go in */
    log_hold(1);                            /* and the checkpoints between the hooks after them (log.c) */
    rc = drv_prof_install(FW_CACHE_INV);
    log_hold(0);
    if (rc) {
        log_printf(OMK_LOG_ERROR, "profiles: hooks not installed, code %d", rc);
        return;
    }
    hooks_in = early = hidden = 1;
    drv_prof_ui_hide(1);
    drv_prof_set(prof);
    drv_prof_prepare();
    log_printf(OMK_LOG_INFO, "profiles: the last run's %s profile %u in force from the start, until its owner %s takes "
               "the service", kind(prof), OMK_PROF_NUM(prof), name);
}

/* module.c, every extension and module loaded: the profile set at the start stays only with an owner, and is
 * not set again at the next start. The hooks stay in, kept by prof_service */
void prof_loaded(void)
{
    if (!early) {
        show();                             /* an owner without a sign of its own for it, or one that comes later */
        return;
    }
    early = 0;
    drv_prof_set(OMK_PROF_NONE);
    drv_prof_prepare();
    show();
    log_printf(OMK_LOG_WARN, "profiles: no module took the profiles service: the last run's %s profile %u forgotten, "
               "the camera's own picture mode", kind(kept.prof), OMK_PROF_NUM(kept.prof));
    forget();
}

/* module.c, safe mode seen only after prof_boot: back to the camera's own picture mode. Unlike prof_loaded the profile
 * stays in the store: the next start without the safe key has it again */
void prof_unboot(void)
{
    if (!early)
        return;
    early = 0;
    drv_prof_set(OMK_PROF_NONE);
    drv_prof_prepare();
    show();
    log_printf(OMK_LOG_WARN, "profiles: safe mode: the last run's %s profile %u taken back, kept for the next start",
               kind(kept.prof), OMK_PROF_NUM(kept.prof));
}

static int same_kept(const kept_t *a, const kept_t *b)
{
    u32 i;

    for (i = 0; i < OMM_NAME; i++)
        if (a->owner[i] != b->owner[i])
            return 0;
    return a->prof == b->prof;
}

/* The owner's profile in force, with its name, for the next start (store CORE): written when it changes */
static void remember(void)
{
    kept_t k;
    u32 i;

    mem_set(&k, 0, sizeof(k));
    k.prof = drv_prof_get();
    if (!pstore || !valid(k.prof))
        return;
    if (k.prof == OMK_PROF_NONE) {
        if (kept.prof != OMK_PROF_NONE)
            forget();
        return;
    }
    for (i = 0; i < OMM_NAME && owner->name[i]; i++)
        k.owner[i] = owner->name[i];
    if (same_kept(&k, &kept))
        return;
    kept = k;
    if (store_set(pstore, KEY_PROF, &k, sizeof(k), OMK_STORE_PERSIST))
        log_printf(OMK_LOG_WARN, "profiles: the profile in force not remembered (store CORE full)");
}

/* The hooks looked after once a second, also without an owner (it failed to start, or never came after prof_boot): they
 * are in for the run, and nobody else keeps them (drv_ui_share_service leaves them to this service) */
static void upkeep(u32 now)
{
    int rc;

    if (now - upkeep_ms < UPKEEP_MS)
        return;
    upkeep_ms = now;
    rc = drv_prof_service();
    if (rc == 2)
        log_printf(OMK_LOG_INFO, "profiles: the firmware loaded its picture table again, icons put back");
    else if (rc > 0)
        log_printf(OMK_LOG_INFO, "profiles: the firmware restored its tables, hooks put back");
    else if (rc < 0 && !warned) {
        warned = 1;
        log_printf(OMK_LOG_WARN, "profiles: foreign values in the firmware tables, left alone");
    }
}

void prof_service(u32 now)
{
    drv_prof_info s;

    drv_prof_flush();                       /* filter matrices set since the last loop: one cache push for them all */
    if (early)
        drv_prof_prepare();                 /* the last run's profile, before its owner: the block kept fresh */
    if (!owner) {
        if (hooks_in) {
            drv_edp_service();
            upkeep(now);
        }
        return;
    }
    remember();
    drv_prof_prepare();                     /* the block the shooting hook copies: here, in the core task */
    drv_edp_service();                      /* the graphic editor's drawing off outside its item */
    drv_prof_stats(&s);
#ifdef OMK_DEBUG
    watch_live_view(now);
    if (s.takes != seen_takes) {            /* a picture: what happened to the profile */
        seen_takes = s.takes;
        log_printf(OMK_LOG_DEBUG, "profiles: shot %u, active %x, applied %u, skipped: mode %u, movie/scene %u, art bracketing %u, "
                   "block %u, allocator %u (mode %u)", s.takes, drv_prof_get(), s.applied, s.skip_mode, s.skip_cam, s.skip_bkt,
                   s.skip_block, s.skip_alloc, s.alloc_mode);
    }
#endif
    if (s.ui_seq != seen_seq) {             /* the user picked a profile or left it: tell the owner, here in the core task */
        seen_seq = s.ui_seq;
        log_printf(OMK_LOG_INFO, "profiles: the user chose %s %u", kind(s.ui_prof), OMK_PROF_NUM(s.ui_prof));
        if (owner_fn && owner->state == MOD_RUNNING)
            owner_fn(s.ui_prof, owner_ctx);
    }
    upkeep(now);
#ifdef OMK_DEBUG
    if (now - stats_ms >= STATS_MS && (s.takes != logged.takes || s.reads != logged.reads || s.writes != logged.writes ||
                                       s.lv_reads != logged.lv_reads || s.lv_applied != logged.lv_applied ||
                                       s.recalcs != logged.recalcs)) {
        stats_ms = now;
        log_printf(OMK_LOG_DEBUG, "profiles: active %x, ui reads %u writes %u, rebuilds %u, allocator: substituted %u mode %u; "
                   "calls on other CPUs %u", drv_prof_get(), s.reads, s.writes, s.recalcs, s.alloc_sub, s.alloc_mode, s.other_cpu);
        log_printf(OMK_LOG_DEBUG, "profiles: live view mode %u, raw 111 substituted %u, context copies %u", s.lv_mode, s.lv_reads,
                   s.lv_applied);
        mem_copy(&logged, &s, sizeof(s));
    }
#endif
    {
        u32 lines, selects, skipped, last, bad;

        drv_imp_stats(&lines, &selects, &skipped, &last, &bad);
        if (bad != imp_logged[3]) {
            imp_logged[3] = bad;
            log_printf(OMK_LOG_WARN, "profiles: loading from outside: setting names not as expected (component 0x106), "
                       "%u profile lines refused", bad);
        }
        if (lines != imp_logged[0] || selects != imp_logged[1] || skipped != imp_logged[2]) {   /* a load from outside */
            imp_logged[0] = lines;
            imp_logged[1] = selects;
            imp_logged[2] = skipped;
            log_printf(OMK_LOG_INFO, "profiles: loaded from outside: %u cell lines, %u profile choices (last %s %u), "
                       "%u lines for custom modes skipped", lines, selects, kind(last), OMK_PROF_NUM(last), skipped);
        }
    }
#ifdef OMK_DEBUG
    {
    u32 gmin, glast, gcount;

    if ((s.ed_items != ed_logged[0] || s.ed_renders != ed_logged[1]) && now - ed_ms >= 1000) {   /* only while an editor
                                                                                                     item is in use */
        ed_ms = now;
        ed_logged[0] = s.ed_items;
        ed_logged[1] = s.ed_renders;
        log_printf(OMK_LOG_DEBUG, "profiles: editor: items %u, Color Creator renderer %u (CPU %u), drawn %u, "
                   "faults %u", s.ed_items, s.ed_renders, s.ed_cpu, s.ed_drawn, s.ed_failed);
        drv_edp_gaps(&gmin, &glast, &gcount);
        if (gcount)
            log_printf(OMK_LOG_DEBUG, "profiles: editor: film look frames %u apart at least, last %u (ms, %u)",
                       gmin / 1000, glast / 1000, gcount);
    }
    }
#endif
}
