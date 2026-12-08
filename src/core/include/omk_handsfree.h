/* A test scenario without hands (core/handsfree.c): OMKIT\SHOOT.RUN with hands_free = on. While it runs the camera
 * treats the USB cable as charge only - it shoots and keeps off the computer - whatever its USB mode; at the scenario's
 * end (or a failure) core writes OMKIT\SHOOT.END, lets USB go and restarts the camera, which comes back in its own USB
 * mode (MTP) for the computer. Core task only. A debug build only. The same hold answers the USB dialog with MTP at
 * the start after core's RESTART over USB (debug.c). */
#ifndef OMK_HANDSFREE_H
#define OMK_HANDSFREE_H

#include "omk_types.h"

#define HF_RESULT_FILE "SHOOT.END"          /* in the OMKit folder: the result, for the computer after the restart */
#define HF_RESULT_SIZE 256                  /* written at this fixed length: rewritten in place, the folder unchanged */

#ifndef OMK_DEBUG
#define hf_setup(once) ((void)(once))
#define hf_service(now) ((void)0)
#else
int hf_supported(void);                     /* the driver can hold USB as charge only */
/* core_main right after SHOOT.RUN was read (shoot_once), before the other hooks: the hold, if the file asks for it */
void hf_setup(int once);
/* The core loop, after shoot_service: the scenario's end, a stuck application, the restart's stages */
void hf_service(u32 now);
int hf_active(void);                        /* 1 - USB is held as charge only now */
/* The MTP answer at the start after core's RESTART over USB (INFO's usb_auto): none (an ordinary start), waiting,
 * mtp-by-core (the dialog answered), camera-own (no dialog), timeout, scenario (a scenario without hands holds USB),
 * too-old (the request's restart did not come), no-hook */
const char *hf_usb_auto(void);
#endif

#endif
