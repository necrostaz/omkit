/* LIVEND: Live ND32 and Live ND64 on the OM-5 Mark II, as the OM-1 has them. Core's Live ND service (API 22) adds the
 * steps above the camera's ND16 to the Live ND Shooting menu (Shooting Menu 2, Computational Modes: ND Number), to the
 * CP button's settings (Custom Menu, CP Button Settings: Live ND Shooting ND32, ND64) and its cycle, and to the exposure.
 * Settings [LIVEND]: max = 64 (the default: ND32 and ND64) | 32 (ND32 only). docs/modules/livend/README.md */
#include "omk_api.h"

static const omk_api *api;
static omk_mod *self;

int module_init(const omk_api *a, omk_mod *m)
{
    int nd, step, got;

    if (a->version < OMK_API_VERSION || a->size < sizeof(*a))
        return 1;
    api = a;
    self = m;
    OMK_MODULE_KIND(api, self);
    nd = api->cfg_int(self, "max", 64);
    if (nd != 32 && nd != 64) {
        api->log(self, OMK_LOG_WARN, "max = %d: 32 or 64, taking 64", nd);
        nd = 64;
    }
    step = nd == 32 ? 5 : 6;
    got = api->nd_steps(self, step);
    if (got <= 0) {
        api->log(self, OMK_LOG_ERROR, "Live ND steps not available (%d)%s", got,
                 got == -2 ? ": the firmware is not as expected" : got == 0 ? ": not on this firmware" : "");
        return 2;
    }
    if (got <= OMK_ND_STOCK) {
        api->log(self, OMK_LOG_WARN, "the camera's own steps only (up to ND%u)", 1u << got);
        return 3;
    }
    api->log(self, OMK_LOG_INFO, "Live ND up to ND%u", 1u << got);
    return 0;
}
