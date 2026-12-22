/* om5m2 fw1100's offers to its extensions and modules (docs/platform/om5m2/events.md): the driver's named events, declared
 * by core before any extension loads, and the platform's services that core offers. Handlers register with on_named
 * (omk_api.h); services are found with svc_find */
#ifndef OMK_OM5M2_H
#define OMK_OM5M2_H
#include "omk_types.h"

/* The driver table's level of om5m2 fw1100 (omk_ext.h): 1 - the broker, the primitives, named events. Only grows */
#define OM5M2_EXT_LEVEL 1

/* Events, raised on CPU 0 only (in the GUI task, inside core's own hooks of the UI's setting methods); NOTIFY_AFTER
 * only: nothing to replace, the firmware's work is done when they come.
 * "om5m2.ui_write": the UI wrote the picture mode (111), after core's fix - om5m2_ui_write.
 * "om5m2.ui_after_write": the UI's write method returned and the picture mode was rebuilt; no data. A write made by a
 *   handler of this event (through the setter) does not raise it again.
 * "om5m2.ui_read": the UI read the picture mode, its own value before core's fix - om5m2_ui_read */
#define OM5M2_EV_UI_WRITE "om5m2.ui_write"
#define OM5M2_EV_UI_AFTER_WRITE "om5m2.ui_after_write"
#define OM5M2_EV_UI_READ "om5m2.ui_read"
typedef struct {
    u32 id, value;                          /* the UI's write: setting and value as asked */
    u32 stored;                             /* the value stored after core's fix */
    u32 from, to;                           /* the profile in force before and after (OMK_PROF_*, 0 none) */
} om5m2_ui_write;
typedef struct {
    u32 id, value;                          /* the UI's own value of the setting, before core's fix */
} om5m2_ui_read;

/* The service "om5m2.still" (core, version 1): values core puts into a profile's still parameters at the take, after its
 * own fields - core's code on any CPU, the owner's never. param: OM5M2_STILL_*; prof: a colour or monochrome profile
 * (OMK_PROF_*); value 0 - none (the profile's own). One owner per parameter (the first to set one; free again once all
 * its values are 0 or it fails to start). From CPU 0. 0; -1 bad; -3 another owner */
#define OM5M2_STILL_SVC "om5m2.still"
#define OM5M2_STILL_VERSION 1
enum { OM5M2_STILL_SHARP = 0, OM5M2_STILL_PARAMS };
typedef struct {
    u32 version, size;
    int (*set)(struct omk_mod *m, u32 prof, u32 param, s32 value);
    s32 (*get)(u32 prof, u32 param);
} om5m2_still;

/* The service "om5m2.settings" (core's driver, version 1): the camera's settings written as its own editors write them
 * (the editors' setter: the setting's followers run, the picture mode is rebuilt as after a menu change) and read
 * through its getter (the WB shifts too). Only the settings the platform lists (setlist.h: the profiles' and stock
 * modes' picture settings, white balance) with values their stock descriptors allow: the camera saves its settings to
 * flash itself, so nothing else can reach them. CPU 0, a task (the core task, the GUI task). write: 0; -1 an id or a
 * value outside the list (nothing written); -3 not CPU 0. read: 0; -1 an id outside the list */
#define OM5M2_SETTINGS_SVC "om5m2.settings"
#define OM5M2_SETTINGS_VERSION 1
#define OM5M2_SETTINGS_MAX 32               /* ids in one call */
typedef struct {
    u32 version, size;
    int (*write)(struct omk_mod *m, const u16 *ids, const s16 *values, u32 n);
    int (*read)(const u16 *ids, s16 *values, u32 n);
} om5m2_settings;

#endif
