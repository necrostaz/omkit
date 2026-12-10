/* The test scenario (core/shoot.c): a series of pictures without the user, each step with its preset, from [shoot] in
 * OMKIT.INI or a command (the debug service). The shutter button is pressed by the button's own firmware path; the presets
 * are chosen as the user chooses them in the picture mode screen. Core task only. A debug build only. */
#ifndef OMK_SHOOT_H
#define OMK_SHOOT_H

#include "omk_types.h"

#define SHOOT_STEPS 16                      /* presets in one scenario */
#define SHOOT_SHOTS_MAX 20                  /* pictures per step */
#define SHOOT_TOTAL_MAX 200                 /* pictures in one scenario */

enum { SHOOT_IDLE, SHOOT_RUNNING, SHOOT_DONE, SHOOT_FAILED, SHOOT_STOPPED };

typedef struct {
    u32 state;                              /* SHOOT_* */
    u32 total, taken, failed;               /* pictures planned, made, not seen made */
    u32 step, steps;                        /* the step now (from 0) and how many */
    u32 waiting;                            /* 1 - started, waiting for the camera to shoot (USB, a menu) */
    const char *why;                        /* ended: how ("done", "stopped", the failure); "" otherwise */
} shoot_info;

#ifndef OMK_DEBUG
#define shoot_once() 0
#define shoot_setup(now) ((void)0)
#define shoot_service(now, most) (most)
#define shoot_power_lost() ((void)0)
#else
/* core_main early: OMKIT\SHOOT.RUN read (its keys over OMKIT.INI's) and removed; 1 - a scenario from it is due */
int shoot_once(void);
/* core_main after the modules: reads [shoot]; starts it if run = boot, or once from OMKIT\SHOOT.RUN (removed first) */
void shoot_setup(u32 now);
/* Start a scenario: steps in the form of `steps =` (0 - the one of OMKIT.INI); the other keys from OMKIT.INI.
 * 0; -1 a bad step (the log says which); -2 one is running already */
int shoot_start(const char *steps, u32 delay_ms);
void shoot_stop(void);                      /* both keys released at once, the scenario ends */
void shoot_abort(const char *why);          /* ... as failed, for that reason (a constant text) */
void shoot_status(shoot_info *out);
/* The core loop while running: the scenario's next step. Returns how soon to call again, ms (at most SERVICE_MS) */
u32 shoot_service(u32 now, u32 most);
void shoot_power_lost(void);                /* power-off or sleep began: keys released, the scenario waits to shoot again */

/* For the host tests: parse a steps string, 0 or -1 */
int shoot_parse(const char *steps);

/* The ui scripts (core/uiscript.c): a step ui:<NAME> runs OMKIT\UI\<NAME>.TXT - keys, dials, expectations, pictures
 * (the actions at the top of uiscript.c). shoot_ui_clear empties the table (a new scenario), shoot_ui_load reads and parses
 * a script (core task): 0 and its number, -1 (the log says why); shoot_ui_parse - the same from a text (changed in place);
 * shoot_ui_service runs it: SHOOT_UI_WAIT (call again in *again ms), SHOOT_UI_SHOT (a picture now, then
 * shoot_ui_shot_done), SHOOT_UI_DONE, SHOOT_UI_FAILED; shoot_ui_release lets go of the key it holds (every way out) */
enum { SHOOT_UI_WAIT, SHOOT_UI_SHOT, SHOOT_UI_DONE, SHOOT_UI_FAILED };
void shoot_ui_clear(void);
int shoot_ui_load(const char *name, u32 *script);
int shoot_ui_parse(const char *name, char *text, u32 len, u32 *script);
u32 shoot_ui_shots(u32 script);
const char *shoot_ui_name(u32 script);
void shoot_ui_begin(u32 script, u32 now);
int shoot_ui_service(u32 now, u32 *again);
void shoot_ui_shot_done(u32 now);
void shoot_ui_release(void);
#endif

#endif
