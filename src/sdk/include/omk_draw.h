/* The service "core.draw" (core, omk_draw.h): a module's or an extension's drawing on a screen of the camera, in core's
 * renderer, as a CANI (the section of docs/formats/isp.md) checked whole before the renderer sees it. One owner per screen. Found with
 * svc_find(self, OMK_DRAW_SVC, OMK_DRAW_VERSION, ...); platforms that cannot draw do not offer it.
 *
 * begin(m, screen, repaint, leaving): m becomes the screen's owner (from its init or the core task; once). repaint - the
 *   screen is drawn again after the key handlers (the owner asks for it again; GUI task); leaving - 1 while the screen is
 *   on its way to shooting after a whole-screen drawing (its own controls stay out meanwhile). Either may be 0.
 *   0; -1 bad or no such screen; -3 another owner.
 * draw(m, screen, cani, size): CPU 0. 0 shown; -1 refused (the log says why; or the other size while one is up); -3 not
 *   now: the renderer still reads the other buffer or a drawing of the other size is ending (again at the next repaint);
 *   -4 no memory, or not on this firmware. The full contract, with the keys: docs/sdk.md, 4.14c.
 * off(m, screen): no drawing; the screen's own picture again.
 * state(screen): OMK_DRAW_* flags now.
 * settle(m, screen): at the screen's own timeout key while a whole-screen drawing comes down (GUI task) */
#ifndef OMK_DRAW_H
#define OMK_DRAW_H
#include "omk_types.h"

struct omk_mod;

#define OMK_DRAW_SVC "core.draw"
#define OMK_DRAW_VERSION 1
#define OMK_SCREEN_PICTMODE 1               /* the picture mode screen: its strip (256 x 256) or the whole screen (720 x 480) */
#define OMK_DRAW_FULL_UP 0x01               /* a whole-screen drawing is up */
#define OMK_DRAW_FULL_ENDING 0x02           /* one went down and the camera's own picture is not back yet: no key should
                                               reach the screen */
typedef struct {
    u32 version, size;
    u32 max_records, max_bytes;             /* a drawing's limits */
    int (*begin)(struct omk_mod *m, u32 screen, void (*repaint)(void), int (*leaving)(void));
    int (*draw)(struct omk_mod *m, u32 screen, const void *cani, u32 size);
    void (*off)(struct omk_mod *m, u32 screen);
    u32 (*state)(u32 screen);
    void (*settle)(struct omk_mod *m, u32 screen);
} omk_draw;

#endif
