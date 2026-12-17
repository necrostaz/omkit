/* ISP colour table service (core/isp.c): one module owns it; the driver does the work */
#ifndef OMK_ISP_H
#define OMK_ISP_H

#include "omk_api.h"

int isp_override(omk_mod *m, const void *block, u32 size);
int isp_census(omk_mod *m, int on);
int isp_scope(omk_mod *m, u32 scope);
int isp_camera_gamma(omk_mod *m, u32 kind, u16 *gamma, u32 *id);
int isp_camera_tone(omk_mod *m, u32 kind, u16 *tone, u32 *id);
int isp_mode_base(omk_mod *m, u32 kind, u32 mode, u16 *tone, u16 *gains, u32 *code);
void isp_service(u32 now);                  /* core loop while running: counters and the census to the log */
void isp_drop_module(omk_mod *m);           /* the owner failed module_init: stock tables, the service is free */
const char *isp_owner(void);                /* the service's module, 0 - none (core's summary, main.c) */
int isp_mono(void);                         /* 1 - the block in force is black and white (the look's grain: no colour) */

#endif
