/* ISP colour table service (omk_isp.h). The first module to call it owns it; the hooks go
 * in at that first call, which must come from module_init (modules load at boot, before the camera is in use). */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mod.h"
#include "omk_isp.h"
#include "omk_ispb.h"
#include "omk_drv.h"
#include "omk_power.h"

static omk_mod *owner;
static int failed;
static int mono;                            /* the block in force is black and white (omk_ispb_mono) */
static int stock_owed;                      /* isp_drop_module: the driver refused "back to stock" as too soon (-2);
                                               isp_service asks again until it takes it */

/* 0, or a code like the API's */
static int take(omk_mod *m)
{
    int rc;

    if (owner)
        return owner == m ? 0 : -5;
    if (!m || m->state != MOD_LOADING) {
        log_printf(OMK_LOG_ERROR, "isp: %s: the first call only from module_init", m ? m->name : "?");
        return -4;
    }
    if (failed)
        return -3;
    log_checkpoint("isp: installing the colour path hooks");
    rc = drv_isp_install();
    if (rc) {
        failed = 1;
        log_printf(OMK_LOG_ERROR, "isp: colour path hooks not installed, step %d", rc);
        return -3;
    }
    owner = m;
    log_printf(OMK_LOG_INFO, "isp: colour path hooks installed, owned by %s", m->name);
    return 0;
}

/* On a camera: a half-press out of a module's tool page, its
 * look's tables put back 7 ms into the half-press, then the camera restarted 100 ms later. No new tables while the
 * camera is in a half-press or a transition (power_ui_passing, with the 6 s limit of core's card writes, but not their
 * 0.5 s after it: a shot soon after a new preset would get the old one's tables): -2, too soon - the owner tries again at
 * its next step. The first tables of a run go in all the same: that restart was at a change of tables in use, and a shot
 * with the camera switched on half-pressed must have the look (FILMLOOK gives them once in its init, then only after the
 * presets are read). And the block already in force is no change: 0 at any time, or that shot would lack what FILMLOOK
 * gives after its tables are taken - the grain, the lens, the EXIF text */
static u32 held_back;
static int given;                           /* tables were in force once in this run */
static u32 force_crc, force_size;           /* the block in force: its CRC and size; size 0 - the camera's own tables */

static int in_force(const void *block, u32 size)
{
    if (!block)
        return !force_size && !stock_owed;
    return size && size == force_size && crc32_update(0, block, size) == force_crc;
}

int isp_override(omk_mod *m, const void *block, u32 size)
{
    int rc = take(m), k;

    if (rc)
        return rc;
    if (given && power_ui_passing() && !in_force(block, size)) {
        if (!held_back++)
            log_printf(OMK_LOG_INFO, "isp: new tables wait for the half-press or transition to pass (first of them)");
        return -2;
    }
    held_back = 0;
    if (!block && given && in_force(0, 0))
        return 0;                           /* the driver would have the hooks load the camera's own tables again */
    rc = drv_isp_set(block, size);
    if (rc >= 0) {
        given |= block != 0;
        force_size = block ? size : 0;
        force_crc = block ? crc32_update(0, block, size) : 0;
        k = mono;
        mono = block ? omk_ispb_mono(block) : 0;
        if (mono != k)
            fxphase_look();                 /* the phase `raw`: the next still's Halation and lens by these tables now,
                                               not at the core loop's next pass */
        stock_owed = 0;                     /* the new owner's tables (or stock) are in force */
    }
    if (rc < 0)                             /* -2 (too soon) is the owner's retry, not a fault */
        log_printf(rc == -2 ? OMK_LOG_DEBUG : OMK_LOG_WARN, "isp: %s refused: %d", block ? "override" : "back to stock", rc);
    else if (rc == 0)                       /* new tables; a fast change (1) or none (2) is only counted (the 5 s report) */
        log_printf(OMK_LOG_INFO, "isp: %s", block ? "override on" : "back to the camera's own tables");
    return rc < 0 ? rc : 0;
}

int isp_census(omk_mod *m, int on)
{
    int rc = take(m);

    if (rc)
        return rc;
#ifdef OMK_DEBUG
    drv_isp_census(on);
    log_printf(OMK_LOG_INFO, "isp: census %s (debug level)", on ? "on" : "off");
    return 0;
#else
    (void)on;                               /* the census of the colour path's jobs: a debug build's */
    return -1;
#endif
}

int isp_scope(omk_mod *m, u32 scope)
{
    int rc = take(m);

    if (rc)
        return rc;
    drv_isp_scope(scope);
    log_printf(OMK_LOG_INFO, "isp: tables for%s%s", scope & OMK_ISP_LIVE ? " live view" : "",
               scope & OMK_ISP_STILLS ? " stills" : scope & OMK_ISP_LIVE ? "" : " no jobs");
    return 0;
}

int isp_camera_gamma(omk_mod *m, u32 kind, u16 *gamma, u32 *id)
{
    int rc = take(m);

    if (rc)
        return rc;
    if (!gamma || !id || (kind != OMK_ISP_LIVE && kind != OMK_ISP_STILLS))
        return -1;
    return drv_isp_camera_gamma(kind == OMK_ISP_STILLS, gamma, id) ? -2 : 0;
}

int isp_camera_tone(omk_mod *m, u32 kind, u16 *tone, u32 *id)
{
    int rc = take(m);

    if (rc)
        return rc;
    if (!tone || !id || (kind != OMK_ISP_LIVE && kind != OMK_ISP_STILLS))
        return -1;
    return drv_isp_camera_tone(kind == OMK_ISP_STILLS, tone, id) ? -2 : 0;
}

int isp_mode_base(omk_mod *m, u32 kind, u32 mode, u16 *tone, u16 *gains, u32 *code)
{
    int rc = take(m);

    if (rc)
        return rc;
    if (!tone || !gains || !OMK_BASE_OK(mode) || (kind != OMK_ISP_LIVE && kind != OMK_ISP_STILLS))
        return -1;
    rc = drv_isp_mode_base(kind == OMK_ISP_STILLS, mode, tone, gains, code);
    return rc == -1 ? -2 : rc == -4 ? -6 : rc;
}

int isp_mono(void)
{
    return mono;
}

/* The owner failed module_init: its tables must not stay on the pictures (its memory is given back), and the service is
 * free for a module loaded later. The hooks stay in (drv_isp_install installs once) */
const char *isp_owner(void)
{
    return owner ? owner->name : 0;
}

void isp_drop_module(omk_mod *m)
{
    int rc;

    if (!owner || owner != m)
        return;
    owner = 0;
    if (mono) {
        mono = 0;
        fxphase_look();
    }
#ifdef OMK_DEBUG
    drv_isp_census(0);
#endif
    rc = drv_isp_set(0, 0);
    stock_owed = rc == -2;                  /* too soon after the module's own change: isp_service repeats it */
    if (!rc)
        force_size = 0;
    log_printf(OMK_LOG_WARN, "isp: %s failed to start, the service is free, the camera's own tables %s", m->name,
               rc == -2 ? "come back in a moment" : rc < 0 ? "were in force" : "are back");
}

void isp_service(u32 now)
{
    if (stock_owed) {
        stock_owed = drv_isp_set(0, 0) == -2;
        if (!stock_owed)
            force_size = 0;
    }
    if (owner)
        drv_isp_service(now);
}
