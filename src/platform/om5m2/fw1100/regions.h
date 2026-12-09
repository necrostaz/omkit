/* The spare memory regions of firmware 1.100 the driver lends core (drv.c's drv_mem_region; the engine's setter in
 * dspdrv.c takes blocks there too). */
#ifndef OMK_REGIONS_H
#define OMK_REGIONS_H

/* W1: the window past the last section the firmware loads from the flash, uncached view (drv.c: what was read and
 * checked of it). OMK_W1 0 (make EXTRA=-DOMK_W1=0) - a release build without it: core lives in the arena alone (a debug
 * build keeps it: its memory probe's window) */
#ifndef OMK_W1
#define OMK_W1 1
#endif
#define W1_LO 0xa16a5000u
#define W1_HI 0xa19e0000u
#if OMK_W1 || defined(OMK_DEBUG)
#define W1_ON 1
#else
#define W1_ON 0
#endif

#endif
