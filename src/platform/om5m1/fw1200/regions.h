/* Spare memory region(s) of E144 firmware 1.2 lent to core (drv.c drv_mem_region). */
#ifndef OMK_REGIONS_H
#define OMK_REGIONS_H

/* W1: window past the end of main.expanded.bin (0x617e0fe0) and below the first initialized data copied at boot
 * (0x619e1fe0, reset head 0x60021123), uncached view. Zero mov/add imm32 references in E144 fw 1.2 touch
 * 0x617e1000..0x619e1fdf (cached or uncached). Core guards it with canary marks and header checks (DRV_MEM_SPARE).
 * OMK_W1=0 (make EXTRA=-DOMK_W1=0) disables it in a release build; debug builds keep it for mem_probe. */
#ifndef OMK_W1
#define OMK_W1 1
#endif
#define W1_LO 0xa17e2000u
#define W1_HI 0xa19e0000u
#if OMK_W1 || defined(OMK_DEBUG)
#define W1_ON 1
#else
#define W1_ON 0
#endif

#endif
