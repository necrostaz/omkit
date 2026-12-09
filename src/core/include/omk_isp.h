/* ISP colour table service (core/isp.c): one module owns it; the driver does the work */
#ifndef OMK_ISP_H
#define OMK_ISP_H

#include "omk_api.h"

int isp_override(omk_mod *m, const void *block, u32 size);
int isp_census(omk_mod *m, int on);
int isp_scope(omk_mod *m, u32 scope);
void isp_service(u32 now);                  /* core loop while running: counters and the census to the log */
void isp_drop_module(omk_mod *m);           /* the owner failed module_init: stock tables, the service is free */
const char *isp_owner(void);                /* the service's module, 0 - none (core's summary, main.c) */
int isp_mono(void);                         /* 1 - the block in force is black and white (the look's grain: no colour) */

#endif
