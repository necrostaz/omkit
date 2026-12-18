/* The driver table of platform extensions (omk_ext.h). The extension itself is loaded by module.c (load_one), as a
 * module with its own file kind; this is what it gets besides the module API */
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_hook.h"
#include "omk_mod.h"
#include "omk_power.h"
#include "omk_ext.h"
#include "omk_ev.h"

static int x_hook_begin(omk_mod *x)
{
    return x && x->ext && x->state == MOD_LOADING ? hook_begin(x->name) : -3;   /* from its ext_init only */
}

static omk_ext_api ext_api = {
    0, sizeof(omk_ext_api),                 /* version: the platform's level (drv_ext_level), set at the first get */
    x_hook_begin, hook_jump, hook_word, hook_region, hook_commit, hook_release, hook_word_set,
    drv_lock, drv_unlock, drv_cpu, drv_ticks, drv_task_current,
    drv_code_read, drv_ui_state, power_ui_held,
    ev_declare, ev_raise,
};

const void *omk_ext_get(void)
{
    ext_api.version = drv_ext_level();
    return &ext_api;
}
