/* The hints of the editor screen: one picture 140 x 40 in the place of the camera's "Reset OK Hold" text (widget 0x3d7
 * of the Color Creator layout), shown by one path for every item of core and the modules - editor.c drv_hint_show(panel,
 * kind). The kinds: none (the panel's flag off, nothing drawn), the camera's Reset (its own picture 10167), and the film
 * look's favourites' hints (the module's pictures OMK_LOOK_PIC_HINT_*, in this order). Also run by the host tests
 * (favstep.h); the rule of their look: docs/platform/om5m2/ui.md, section 4.6.1 */
#ifndef HINT_H
#define HINT_H

#define HINT_NONE 0
#define HINT_RESET 1                        /* "Reset OK Hold": the item's values differ from what a long OK sets */
#define HINT_ADD 2                          /* "Add INFO": INFO adds the look's state to the favourites */
#define HINT_DEL 3                          /* "Del INFO": INFO removes the slot the favourites row shows */
#define HINT_FULL 4                         /* "Full": the favourites are full and the state is none of them */
#define HINT_ADDED 5                        /* "Added": the state is a favourite */

/* The button frame around the hint (widget 0x3d6 of the Color Creator layout: 10180; the panel's byte +4278+9, its kind).
 * The camera's own Color Creator item sets it itself (its handler 0x60e4ab3a: 3 while its Reset shows and the touch
 * panel is on, setting 425; 2 in a state of the touch button; else 0). On our items it is the look of every hint, the
 * camera's Reset as well: always HINT_FRAME_ON with a hint shown, whatever the touch panel; none without one. A touch
 * on it does nothing there (thunks.s _drv_tramp_touch) */
#define HINT_FRAME_NONE 0
#define HINT_FRAME_ON 3

/* The frame's kind for a hint of kind shown with picture pic (0 - none: the kind's picture is not in place) */
static inline unsigned hint_frame(unsigned kind, unsigned pic)
{
    return kind != HINT_NONE && kind <= HINT_ADDED && pic ? HINT_FRAME_ON : HINT_FRAME_NONE;
}

#endif
