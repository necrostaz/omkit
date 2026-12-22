/* core memory manager. Modules never allocate memory themselves: everything goes through core.
 * Sources: the driver's regions (omk_drv.h drv_mem_region: the general ones - the arena - and spare memory) and, if
 * enabled in OMKIT.INI, the firmware heap with a limit, for data only. Callers ask by what the memory is for (the flags
 * below), never by a region or an address: the map of memory is the platform's. */
#ifndef OMK_MEM_H
#define OMK_MEM_H

#include "omk_api.h"                /* omk_mem_info */

#define MEM_OWNER_CORE 0
#define MEM_OWNERS 32
#define MEM_IMAGE 1                         /* code, resources, core data: the general regions only */
/* The block's data starts and ends on a MEM_LINE boundary (the size is rounded up to it), arena only. For memory that is
 * used through a data cache while its neighbours in the arena are used past it - a module's image, whose variables go
 * through the cache of CPU 0: a cache line written back never carries a neighbour's bytes (a block header, another
 * module's allocation) as they were when the line was read. 64: the first-level line is 16 bytes, a second level with
 * a longer line is not ruled out, and 64 is what the driver's blocks shared between the CPUs are aligned to for the
 * same reason. Costs up to 112 bytes in front (left as a free block) and 63 at the end */
#define MEM_LINES 2
#define MEM_LINE 64
/* The image engine reads or writes the block (a DSP block): a region the driver marks DRV_MEM_ENGINE; never the
 * firmware heap */
#define MEM_ENGINE 4
/* A large data block kept for good, used past the cache, whose owner can do without it: spare memory first, then the
 * general regions; never code, never the firmware heap. The owner watches mem_spare_block(): below 0 its block's region
 * was given up (another user found there) - it stops using the block and leaves it where it is */
#define MEM_SPARE 8

void mem_init(void);
void mem_setup(int fw_heap, u32 fw_limit);  /* from [core]: firmware heap and its limit */
int mem_owner(const char *name, u32 limit); /* owner number or -1; limit 0 - unlimited */
const char *mem_owner_name(int owner);
int mem_owner_limit(int owner, u32 limit);  /* a limit set later (an extension's declared memory): 0; -1 already over it */

void *mem_alloc_for(int owner, u32 size, u32 flags);    /* aligned to 16 (MEM_LINES: to MEM_LINE); 0 - out of memory, reason in the log */
void *mem_alloc(u32 size);                  /* for core: arena */
void mem_free(void *p);

void mem_info(int owner, omk_mem_info *out);
void mem_arena(u32 *total, u32 *used, u32 *largest);
void mem_service(u32 now);                  /* service loop: failure log, fill level, firmware heap */

void mem_copy(void *dst, const void *src, u32 n);   /* the regions may overlap */
void mem_set(void *dst, int c, u32 n);
int mem_block_owner(void *p);            /* block owner or -1 */

/* Spare memory (omk_drv.h DRV_MEM_SPARE). mem_keep_out - a range ([lo, hi), uncached) no spare region may meet this run:
 * a debug build's memory probe, before mem_spare_add. mem_spare_add - once, after the configuration (core task): the
 * driver's spare regions with their marks, each logged; how many are in use. mem_spare - all of them: bytes and the
 * state (MEM_SPARE_*: NONE - none in use, LOST - one given up). mem_spare_block - 1 the block p in a spare region in use,
 * -1 in one given up, 0 elsewhere. mem_spare_check - the marks and headers now (mem_service does it every 10 s): 0 good,
 * -1 one given up. mem_where - the name of the region of block p, for the log */
#define MEM_SPARE_NONE 0
#define MEM_SPARE_ON 1
#define MEM_SPARE_LOST (-1)
void mem_keep_out(u32 lo, u32 hi);
int mem_spare_add(void);
int mem_spare(u32 *total, u32 *used, u32 *largest);
int mem_spare_block(const void *p);
int mem_spare_check(void);
const char *mem_where(const void *p);
void mem_free_owner(int owner, void *keep);   /* all blocks of the owner in the arena except keep: for a module that failed to start */

#endif
