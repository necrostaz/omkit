/* HELLOX: OMKit's sample platform extension (docs/extensions.md), as HELLO is for modules. It offers a service to the
 * modules (hellox.greet), calls a firmware function the way a driver does (hellox.s: the firmware's sleep, linked from
 * the platform's fw.ld, relocated by the loader), and changes nothing in the camera.
 * Settings: [HELLOX] nap = 1..100 - sleep that many ms through the firmware at start; fail = on - ext_init fails */
#include "omk_ext.h"

static const omk_api *api;
static omk_mod *self;
static const omk_ext_api *x;
static u32 greets;

void hellox_nap(u32 ms);                    /* hellox.s */

static u32 greet(void)
{
    return ++greets;
}

/* The service's table: version 1 */
typedef struct {
    u32 (*greet)(void);
} hellox_greet;

static const hellox_greet table = {greet};

int ext_init(const omk_api *a, omk_mod *m, const omk_ext_api *t)
{
    int nap;
    u32 t0;

    /* the rule of every extension (and module): the versions it needs, and tables at least as large as the ones it was
     * built against - a newer core's are larger, never smaller */
    if (!a || !t || a->version < 23 || a->size < sizeof(*a) || t->version < 1 || t->size < sizeof(*t))
        return -1;
    api = a;
    self = m;
    x = t;
    OMK_MODULE_KIND(api, self);
    nap = api->cfg_int(self, "nap", 0);
    if (nap > 0 && nap <= 100) {
        t0 = x->ticks();
        hellox_nap((u32)nap);
        api->log(self, OMK_LOG_INFO, "the firmware slept %u us for %d ms", (x->ticks() - t0) & 0x3fffffffu, nap);
    }
    if (api->svc_offer(self, "hellox.greet", 1, &table, sizeof(table)))
        return -2;
    api->log(self, OMK_LOG_INFO, "hello from a platform extension on CPU %u", x->cpu());
    return api->cfg_bool(self, "fail", 0) ? 7 : 0;
}
