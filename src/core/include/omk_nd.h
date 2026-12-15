/* Live ND beyond the camera's own steps (core/nd.c, platform nddrv.c; API 22) */
#ifndef OMK_ND_H
#define OMK_ND_H

#include "omk_api.h"

int nd_steps(struct omk_mod *m, u32 max);   /* API 22 */
const char *nd_owner(void);                 /* the service's module, 0 - none */
void nd_service(u32 now);                   /* core loop while running */

#endif
