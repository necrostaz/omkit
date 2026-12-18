/* Service registry (API 23): modules offer versioned function tables by name, others find them.
 * Names are the provider's own: "<provider>.<service>", the provider's name in lower case (for example "hello.greet"), so
 * independent work never collides and nobody hands out numbers. A table only grows: the provider's version and size tell
 * a finder what it has. Calls through a table are plain calls in the caller's task (sdk.md section 2's rules). */
#ifndef OMK_SVC_H
#define OMK_SVC_H

#include "omk_api.h"

#define SVC_MAX 32
#define SVC_NAME 24                         /* with the terminating zero */
int svc_core_name_ok(const char *name);     /* "core.x" or "<platform>.x" (syntax only, no length): core's own offers */

int svc_offer(omk_mod *m, const char *name, u32 version, const void *table, u32 size);
int svc_offer_core(const char *name, u32 version, const void *table, u32 size);   /* core's own, at its start */
int svc_find(omk_mod *m, const char *name, u32 min_version, const void **table, u32 *size);
void svc_drop_module(omk_mod *m);           /* the provider failed its init or was turned off: its offers go */
void svc_log(void);                         /* the "services:" lines of the log, after the modules are loaded */
u32 svc_count(void);

#endif
