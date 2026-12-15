/* Live ND beyond the camera's own steps (API 22): one module asks for them from module_init, the driver puts them in the
 * firmware (platform nddrv.c - for OM-5 Mark II 1.1 ND32 and ND64 in the Live ND menu, the CP button's settings and its
 * cycle, the exposure) and the core loop keeps them there (the firmware unpacks its GUI data again after a sleep or a
 * change of language). Once in, they stay for the run. The camera's settings hold ND16 at most, so a camera that starts
 * without OMKit works as it always did: that ND32 or ND64 is meant is kept here, in the owner's store. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mod.h"
#include "omk_drv.h"
#include "omk_nd.h"
#include "omk_store.h"

#define CHECK_MS 1000                       /* the GUI data looked at about this often */

#define KEY_CHOICE 0x4e44                   /* the owner's store, "ND": drv_nd_choice's word */
#define STORE_SIZE 32

static struct {
    omk_mod *owner;
    u32 max, last;
    u32 saved;                              /* the choice as the store has it */
    int adopted;
} nd;

/* [module] merge = on | off: every frame of the steps beyond the camera's own merged by OMKit (off: the camera's own
 * merge, its first 16 frames, the frames held at 1/8 s); log = off | on (debug build only): every event of those shots to
 * the log. Platform nddrv.c, docs/modules/livend/README.md */
static void merge_setup(omk_mod *m)
{
    int on = cfg_bool(m->name, "merge", 1), log = 0, rc;

#ifdef OMK_DEBUG
    log = cfg_bool(m->name, "log", 0);
#else
    if (cfg_bool(m->name, "log", 0))
        log_printf(OMK_LOG_WARN, "live nd: log = on is in the debug build only");
#endif
    if (!on) {
        log_printf(OMK_LOG_INFO, "live nd: merge = off: the camera's own merge (16 frames), frames of 1/8 s at most");
        return;
    }
    rc = drv_nd_merge(log ? 1 : 0);
    if (rc)
        log_printf(OMK_LOG_WARN, "live nd: merge not installed (%d): the camera's own (16 frames), frames of 1/8 s at most",
                   rc);
}

int nd_steps(omk_mod *m, u32 max)
{
    u32 top = drv_nd_supported();
    int rc;

    if (!m || m->state != MOD_LOADING || (nd.owner && nd.owner != m)) {
        log_printf(OMK_LOG_ERROR, "%s: nd_steps only from module_init, one module", m ? m->name : "?");
        return -3;
    }
    if (!top)
        return 0;
    if (max > top)
        max = top;
    if (nd.max)
        return nd.max;
    if (max <= OMK_ND_STOCK)
        return OMK_ND_STOCK;
    if (!m->store)                          /* none: the steps work, the choice is ND16 again after a power-off */
        m->store = store_open_for(m->name, STORE_SIZE, m->owner);
    if (!m->store)
        log_printf(OMK_LOG_WARN, "live nd: no store, ND32 and ND64 are not kept over a power-off");
    else if (store_get(m->store, KEY_CHOICE, &nd.saved, sizeof(nd.saved)) != sizeof(nd.saved))
        nd.saved = 0;
    rc = drv_nd_install(max, nd.saved);
    if (rc) {
        log_printf(OMK_LOG_WARN, "live nd: not installed (%d): the firmware is not as expected", rc);
        return rc < 0 ? -1 : -2;
    }
    nd.owner = m;
    nd.max = max;
    merge_setup(m);
    return max;
}

const char *nd_owner(void)
{
    return nd.owner ? nd.owner->name : 0;
}

/* The choice of ND32 and ND64: first what LIVEND 1.0 left in the camera's settings put right, then every change kept */
static void choice_service(void)
{
    u32 c;

    if (!nd.adopted) {
        nd.adopted = 1;
        if (drv_nd_adopt())
            log_printf(OMK_LOG_WARN, "live nd: ND32 or ND64 of LIVEND 1.0 taken out of the camera's settings (still chosen); "
                       "custom modes C1..C4 saved with them: choose the ND number there again and save them");
    }
    c = drv_nd_choice();
    if (c == nd.saved)
        return;
    nd.saved = c;
    if (nd.owner->store && store_set(nd.owner->store, KEY_CHOICE, &c, sizeof(c), OMK_STORE_PERSIST))
        log_printf(OMK_LOG_WARN, "live nd: the choice could not be stored");
}

void nd_service(u32 now)
{
#ifdef OMK_DEBUG
    u32 max, number, put;
#endif

    if (nd.max) {
        choice_service();
        drv_nd_merge_service();
    }
    if (!nd.max || now - nd.last < CHECK_MS)
        return;
    nd.last = now;
#ifdef OMK_DEBUG
    if (drv_nd_service()) {
        drv_nd_state(&max, &number, &put);
        log_printf(OMK_LOG_DEBUG, "live nd: GUI data put back (%u), ND number %u", put, number);
    }
#else
    drv_nd_service();
#endif
}
