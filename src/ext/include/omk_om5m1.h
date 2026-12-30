/* om5m1 fw1200's offers to its extensions and modules: the driver's named events, declared by core before any extension
 * loads, and the platform's services that core offers. Handlers register with on_named (omk_api.h); services are found
 * with svc_find */
#ifndef OMK_OM5M1_H
#define OMK_OM5M1_H
#include "omk_types.h"

/* The driver table's level of om5m1 fw1200 (omk_ext.h): 1 - the broker, the primitives, named events. Only grows */
#define OM5M1_EXT_LEVEL 1

/* Events, raised on CPU 0 only (in the GUI task, inside core's own hooks of the UI's setting methods); NOTIFY_AFTER
 * only: nothing to replace, the firmware's work is done when they come.
 * "om5m1.ui_write": the UI wrote the picture mode (111), after core's fix - om5m1_ui_write.
 * "om5m1.ui_after_write": the UI's write method returned; no data. A write made by a handler of this event (through
 *   the setter) does not raise it again.
 * "om5m1.ui_read": the UI read the picture mode, its own value before core's fix - om5m1_ui_read */
#define OM5M1_EV_UI_WRITE "om5m1.ui_write"
#define OM5M1_EV_UI_AFTER_WRITE "om5m1.ui_after_write"
#define OM5M1_EV_UI_READ "om5m1.ui_read"
typedef struct {
    u32 id, value;                          /* the UI's write: setting and value as asked */
    u32 stored;                             /* the value stored after core's fix */
    u32 from, to;                           /* film look active flag before and after (0 off, 1 on) */
} om5m1_ui_write;
typedef struct {
    u32 id, value;                          /* the UI's own value of the setting, before core's fix */
} om5m1_ui_read;

/* The service "om5m1.settings" (core's driver, version 1): the camera's settings written through its setting writer
 * (f_setting_write: converts UI value to raw and runs the setting's followers) and read through its getter
 * (f_setting_get: converts raw value to UI). Only the settings the platform lists (setlist.h: the stock picture modes'
 * settings and white balance) with values their stock descriptors allow: the camera saves its settings to flash itself,
 * so nothing else can reach them. CPU 0, a task (the core task, the GUI task). write: 0; -1 an id or a value outside
 * the list (nothing written); -3 not CPU 0. read: 0; -1 an id outside the list */
#define OM5M1_SETTINGS_SVC "om5m1.settings"
#define OM5M1_SETTINGS_VERSION 1
#define OM5M1_SETTINGS_MAX 32               /* ids in one call */
typedef struct {
    u32 version, size;
    int (*write)(struct omk_mod *m, const u16 *ids, const s16 *values, u32 n);
    int (*read)(const u16 *ids, s16 *values, u32 n);
} om5m1_settings;

#endif
