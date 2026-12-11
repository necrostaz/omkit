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
#define HINT_ALREADY 5                      /* "Already": the state is a favourite */

#endif
