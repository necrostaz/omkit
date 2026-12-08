/* Driver interface: everything core knows about the camera. Implementation: OMKit/src/platform/<platform>/<firmware>/. */
#ifndef OMK_DRV_H
#define OMK_DRV_H

#include "omk_types.h"
#include "omk_lensc.h"
#include "omk_fxbh.h"
#include "omk_fxh2.h"

/* OMK_EMU - the probes for runs in an emulator - is an option of a debug build: a release image is tested as it is */
#if defined(OMK_EMU) && !defined(OMK_DEBUG)
#error "OMK_EMU needs a debug build (BUILD=debug)"
#endif

#define OMK_CPUS 3

/* NMI handler record. sp, psw and pc of CPU 0 are overwritten by the regular interrupt, they cannot be trusted */
typedef struct {
    u32 task, sp, psw, pc, cause;
    u32 regs[8];
} omk_crash;

const char *drv_name(void);
const char *drv_root(void);                /* OMKit folder on the card, with a trailing separator */
char drv_sep(void);                        /* directory separator */
int drv_check(void);                    /* 0: the firmware is the one the driver was built for */

#define DRV_UNCACHED 0x40000000u           /* cached address + this = the same memory, past the data cache */
#define DRV_TICKS_MASK 0x3fffffffu          /* drv_ticks: microseconds, 30 bits, wraps every ~1073 s */

void *drv_fopen(const char *path, const char *mode);   /* wb does not truncate the file */
/* The same for a path whose last part is a long name (FAT LFN, printable ASCII): the firmware's long-name walk. Read only:
 * the firmware is not known to create long names */
void *drv_fopen_long(const char *path, const char *mode);
u32 drv_fread(void *buf, u32 size, u32 n, void *fp);
u32 drv_fwrite(const void *buf, u32 size, u32 n, void *fp);
int drv_fclose(void *fp);                  /* 0 - closed; otherwise the firmware's error code */
/* Files of a folder (core task, CPU 0 only): mask "C:\DIR\*.EXT" (a subfolder, not the root), entry 280 bytes zeroed before
 * every call - +0 u32 FAT attributes (0x10 a folder), +16 u32 size, +24 the name (the long one if there is one).
 * findfirst: a handle or -1 (nothing; then no findclose); findnext: 0 or -1 the end; findclose after every good findfirst */
#define DRV_FIND_ENTRY 280
int drv_findfirst(const char *mask, void *entry);
int drv_findnext(int handle, void *entry);
int drv_findclose(int handle);
int drv_remove(const char *path);           /* 0 - removed; a missing file is not an error for the callers */
int drv_mkdir(const char *path);            /* 0 - made */
int drv_exists(const char *path);           /* not 0 - a file or folder of that name is there */
/* Invalidates this CPU's data cache lines (both levels) of a range in the protected firmware range only; 0 - done.
 * For words written through the uncached alias: the next cached read fetches them from memory */
int drv_dcache_inv(u32 addr, u32 len);      /* drop data cache lines of this CPU (firmware code and data range only): 0, -1 out of range */
int drv_fseek(void *fp, u32 offset);        /* from the start of the file; 0 - done. Check with drv_ftell */
u32 drv_ftell(void *fp);
u32 drv_fflush(void *fp);

void drv_sleep(u32 ms);
/* Core task wait that hooks can cut short: drv_wait_init(1) makes the RTOS event flag (core task, once); drv_wait(ms) -
 * 1 if woken; drv_wake() - from a task on CPU 0, not under drv_lock. Without the flag drv_wait is drv_sleep */
int drv_wait_init(int on);
int drv_wait(u32 ms);
void drv_wake(void);
int drv_wait_state(void);                   /* > 0 the flag, 0 not made, < 0 given up */
/* The camera clock's date and time, as the firmware stamps files (CPU 0, a task) */
typedef struct {
    u16 year;
    u8 month, day, hour, minute, second, hundredths;
    u8 more[8];                             /* the firmware's own: it reads a half-word at +8 */
} drv_date_t;
void drv_date(drv_date_t *d);
/* Subprocessor clock, counts during sleep: seconds and 1/1024 s. 0, or -1 if not readable */
int drv_rtc(u32 *sec, u32 *frac1024);
u32 drv_ticks(void);                    /* microseconds, 30 bits, wraps every 1073 s */

/* Microseconds from an earlier drv_ticks() value to now, across the wrap */
static inline u32 drv_ticks_since(u32 then)
{
    return (drv_ticks() - then) & DRV_TICKS_MASK;
}
u32 drv_cpu(void);

/* Firmware lock: interrupts and task switching are disabled. Keep it short, no file calls */
u32 drv_lock(void);
void drv_unlock(u32 state);

/* The memory core hands out (core/mem.c): regions at uncached addresses, visible to all CPUs, owned by nobody. The map of
 * memory is the platform's and the firmware's alone - another firmware has its own - so core and the modules never name
 * a region or an address: they ask for memory by what it is for (omk_mem.h's MEM_*), and the region's attributes here
 * tell where that may be.
 * DRV_MEM_ANY - anything: code (written here, run at drv_exec_addr), core's and the modules' data;
 * DRV_MEM_ENGINE - the image engine may read and write it (the DSP service's setter takes a request's blocks there);
 * DRV_MEM_SPARE - lent, not given: memory the firmware's code does not name, for large data blocks whose owner can do
 *   without them (MEM_SPARE). Core marks both its ends and checks the marks and its own block headers now and then; at
 *   the first sign of another user it gives the region up for the run (drv_mem_use(i, 0)).
 * drv_mem_region: region i (0, 1, ...), name for the log (a few letters); 0 - no more regions.
 * drv_mem_use: core uses region i from now on (on 1), or gave it up (on 0) - for the driver's own users of the memory (the
 * DSP setter's areas). Core task, also before drv_dsp_init */
#define DRV_MEM_ANY 1
#define DRV_MEM_ENGINE 2
#define DRV_MEM_SPARE 4
typedef struct {
    void *base;
    u32 size, attr;                         /* attr: DRV_MEM_* */
    const char *name;
} drv_mem_area;
int drv_mem_region(u32 i, drv_mem_area *a);
void drv_mem_use(u32 i, int on);
/* A debug build's memory probe: the windows it may read and write ([lo, hi), uncached; 0 - no more), and its 4 crumb
 * words (outlive a reset, uncached). A probe's range is kept out of core's regions for the run (mem_keep_out) */
int drv_probe_window(u32 i, u8 **lo, u8 **hi);
volatile u32 *drv_probe_crumb(void);
/* Firmware heap, classes in ascending block size: block size, block count, currently free. 0 - no more classes.
 * Allocation and release only from CPU 0; the memory is visible to all CPUs. core keeps the reserve for the firmware */
int drv_fwheap_class(u32 i, u32 *block, u32 *total, u32 *free);
void *drv_fwheap_alloc(u32 size);
void drv_fwheap_free(void *p);

u32 drv_setting_read(u32 id);           /* read-only access to the working value of a setting */

/* Startup timeline kept by the firmware: name up to 20 characters and time in drv_ticks. 0 - no more entries */
int drv_boot_event(u32 i, char *name, u32 *time);
int drv_crash_read(int cpu, omk_crash *out);   /* 1: a record exists */
/* The firmware's word of its last requested restart (0x8ff000b0, written by 0x60058ae0 right before it restarts the
 * camera, 255 by the NMI path 0x60059ec2; read by 0x60058afa): read only, as early as possible */
u32 drv_restart_cause(void);

/* Module code: core writes the image at an address from drv_mem_region, it executes at drv_exec_addr (on the camera, a
 * cached alias). drv_code_sync: after writing code, before the first call */
void *drv_exec_addr(void *p);
void drv_code_sync(void *exec, u32 size);

/* Events (omk_events.h): whether supported and which phases; install a hook. 0 - installed; 1 - unexpected bytes in place;
 * 2 - crosses a cache line; 3 - no such event */
int drv_ev_supported(u32 event, u32 *phases);
int drv_ev_install(u32 event);

/* jmp in firmware code to target. 0 - installed; 1 - unexpected bytes in place; 2 - crosses a cache line */
int drv_code_jump(u32 site, const u8 *before, void *target);

/* Power hooks (core/power.c): install hook i, its name in *name; the result as drv_code_jump,
 * -1 - no more hooks. The hooks call power_hook (omk_power.h) from firmware tasks.
 * drv_power_reason: name of a firmware power-off reason or 0 */
int drv_power_install(u32 i, const char **name);
const char *drv_power_reason(u32 reason);
/* Power-off already requested by the firmware (power lever accepted): 1 - yes. Read only, any time, CPU 0.
 * drv_power_probe: raw candidate words for the log (order in the driver), how many */
int drv_power_pending(void);
u32 drv_power_probe(u32 *w, u32 max);

/* Picture profiles (core/prof.c). Profiles are OMK_PROF_* of omk_api.h.
 * drv_prof_count: colour and mono profiles, 0 - none in this firmware. drv_prof_install: hooks, lists; 0 or a code.
 * drv_prof_set / drv_prof_get: the active profile for the UI and shooting, any task. drv_prof_base: 1 - the stored
 * picture mode is the base one (a profile may be shown over it). drv_prof_stats: counters and the last UI choice
 * (ui_seq changes when the user picks a profile or leaves it). drv_prof_service: core loop, about once a second:
 * puts back what the firmware restored; 0 ok, 1 put back, -1 foreign values in place (left alone) */
typedef struct {
    u32 ui_seq, ui_prof, reads, writes;
    u32 takes, applied, skip_mode, skip_cam, skip_bkt, other_cpu;
    u32 recalcs, alloc_sub, skip_alloc, skip_block, alloc_mode;
    u32 lv_mode, lv_reads, lv_applied;      /* live view: mode given to it, substitutions of the raw 111, copies */
    u32 ed_items, ed_renders, ed_cpu;       /* graphic editors: their item handler calls, renderer calls, its CPU */
    u32 ed_drawn, ed_failed;                /* frames drawn by core, left to the native code for a fault */
} drv_prof_info;
int drv_prof_count(u32 *colors, u32 *monos);
int drv_prof_install(int cache_inv);        /* cache_inv: drv_dcache_inv instead of the read eviction */
void drv_prof_set(u32 prof);
u32 drv_prof_get(void);
int drv_prof_base(void);
u32 drv_prof_stored_mode(void);            /* the stored picture mode as the driver reads it (for the log) */
void drv_prof_stats(drv_prof_info *st);
int drv_prof_service(void);
/* The film look (core/look.c, platform pictprof.c): a stock picture mode of the strip (the slot,
 * by name - drv_look_slots lists them) shows the look. drv_look_install: 0; -1 no such slot; 1..3 as drv_prof_install;
 * 4 the slot's column is not the one known; above 20 the UI pointers. drv_look_list: the entries' names (copied), the
 * chosen one: 0, -1 bad, -2 no memory. drv_look_stats: seq changes when the user turns the look on or off (ui_on), pick
 * when a dial chooses an entry (index). drv_look_active: any task on CPU 0 */
typedef struct {
    u32 seq, ui_on, active, pick, index, count, swallowed, swallow_kind, dial_last;
} drv_look_info;
int drv_look_install(int cache_inv, const char *slot);
const char *drv_look_slots(void);
u32 drv_look_mode(void);                    /* the slot's picture mode (the UI's number) */
void drv_look_set(int on);
int drv_look_active(void);
int drv_look_list(const char *const *names, u32 count, u32 current);
int drv_look_name(const char *text);        /* the slot's name in the UI: 0; -1 bad; -2 memory; -3 string table */
int drv_look_art(u32 index, const void *data, u32 size);   /* a checked CANI section: 0; -1 bad; -2 memory */
int drv_look_grain_labels(void);            /* 1 - the grain item's dial label pictures are in place */
int drv_look_labels(void);                  /* 1 - the look's dial label pictures are in place */
void drv_look_stats(drv_look_info *st);
u32 drv_look_trace(u32 *from, u32 *lost, u32 *t, u32 *w, u32 max);    /* the dial writes from *from: ticks, words */
/* The editors of the look's column (API 16): drv_look_edits - what to show (copied; 0, -1 bad, -2 not available);
 * drv_look_edit_take - the editors' events (OMK_EDIT_EVENT) since the last call, oldest first, at most max; *lost - the
 * ones that did not fit the driver's ring. Core task */
struct omk_look_edits;
int drv_look_edits(const struct omk_look_edits *e);
u32 drv_look_edit_take(u32 *ev, u32 max, u32 *lost);
/* The look's grain item (API 17): drv_look_grain_tiles - the tiles' names (copied), how many (0..OMK_GRAIN_TILES);
 * drv_look_grain - entry's tile (-1 none) and strength 0..3 to show; another entry than the UI shows: dropped (0).
 * 0, -1 bad, -2 not available */
int drv_look_grain_tiles(const char *const *names, u32 count);
int drv_look_grain(u32 entry, s32 tile, u32 level);
/* The look's lens item (API 21, platform pictprof.c): drv_look_lens_types - the lens types' names (copied), how many
 * (0..OMK_LENS_TYPES); with any the item is installed in the column (0; -1 bad or no look; -2 memory; -3 the item not
 * installed: the column has none). drv_look_lens - entry's type (an index of the types) and variant 0..OMK_LENS_VARIANTS
 * to show; another entry than the UI shows: dropped (0); -1 bad, -2 not available. drv_look_lens_labels: 1 - the lens
 * item's dial label pictures are in place. Core task */
int drv_look_lens_types(const char *const *names, u32 count);
int drv_look_lens(u32 entry, u32 type, u32 variant);
int drv_look_lens_labels(void);
/* The look's optics rows (API 20, platform pictprof.c): drv_look_optics - entry's strengths (OMK_OPTICS_ROWS of
 * 0..OMK_OPTICS_MAX) to show; another entry than the UI shows: dropped (0). 0, -1 bad, -2 the rows are not available
 * (not installed on this firmware). Core task */
int drv_look_optics(u32 entry, const u8 *strength);
/* The optics rows wanted (core task, before the look is installed): only with the optics layer on; without it they are
 * not installed at all and drv_look_optics answers -3 */
void drv_look_rows(int on);
int drv_look_picture_size(u32 pic, u32 *w, u32 *h);
int drv_look_picture(u32 pic, u32 w, u32 h, const u8 *pixels);
/* The EXIF UserComment of the following pictures (S+0xf7c, written in the shooting parameter reader's filter): text up to
 * 117 printable characters, 0 - the camera's own. 0, -1 no shared state (neither profiles nor look installed).
 * drv_exif_count: pictures that got it */
int drv_exif_text(const char *t);
u32 drv_exif_count(void);
/* Graphic profile editors (platform editor.c): install (0 or a code), the core loop's check, counters for drv_prof_stats */
int drv_edp_install(void);
void drv_edp_service(void);
void drv_edp_stats(u32 *items, u32 *renders, u32 *cpu, u32 *drawn, u32 *failed);
void drv_edp_gaps(u32 *min, u32 *last, u32 *count);    /* film look: times between the item's frames (us) */
/* Loading profiles from outside (platform import.c): install (0 or a code); counters: cell lines, profile choices, lines
 * skipped (custom mode slots), the last profile chosen, names refused. drv_prof_choose: from the import */
int drv_imp_install(void);
void drv_imp_stats(u32 *lines, u32 *selects, u32 *skipped, u32 *last_prof, u32 *bad);   /* bad: names refused, the
                                                                                         component 0x106 not as expected */
void drv_prof_choose(u32 prof);
u32 drv_ev_other_cpu(u32 event);            /* event hook calls on CPUs 1 and 2, the original ran without handlers */
/* ISP colour tables (platform ispdrv.c): install the hooks (0 or the failed step); publish
 * an ISPB block (0 - stock again; 0 new tables, 1 a fast change, 2 the same, -1 bad block, -2 too soon, -3 no service);
 * census on/off; counters to the log */
int drv_isp_install(void);
int drv_isp_set(const u8 *block, u32 size);
void drv_isp_census(int on);
void drv_isp_scope(u32 scope);             /* OMK_ISP_LIVE | OMK_ISP_STILLS */
void drv_isp_service(u32 now);
/* The grain mask (core 1.21): the weight table of the mask pass (stage 0x900) of jobs with key `key`, built from w - the
 * weight 0..1023 by the picture's 8-bit Y after the look's tone (256 entries) - through the published tone (no tone: the
 * identity); 0 - off. 0, -2 too soon (40 ms between tables; again later), -3 no service. drv_isp_tone_seq changes when the
 * tone the table is built from changes: the core task builds it again then */
int drv_isp_grain_mask(u32 key, const u16 *w);
u32 drv_isp_tone_seq(void);
/* The look's grain (platform graindrv.c): the stills of the active film look get the grain film's work list with our tile
 * (a texture blend, case 1, with our values). Installed once, when the look's owner takes the service; the job key and
 * job type of the look's stills stay as installed. One tile slot: drv_grain_slot_begin - the slot may be written now
 * (0, *gen the generation it will be), -1 a still's fill reads it (later), -2 not installed; drv_grain_slot_ready - the
 * slot holds the tile now (side x side bytes at src in the arena, its integer mean, its name for the log): new stills
 * take generation gen; drv_grain_look_gain - the gain of input B of the next stills, 0 - no grain */
#define DRV_GRAIN_GAIN_MAX 2047             /* the blend's input B gain field, signed 12 bits at least */
#define DRV_GRAIN_GENS 16                   /* slot generations in turn: the low 4 bits of our texture marker */
#define DRV_GRAIN_TILE 1536                 /* the firmware's texture tile: 1536 x 1536, 1 byte a pixel */
#define DRV_GRAIN_TILE_MAX 63               /* tile values as in the firmware's own tile */
typedef struct {
    u32 key;                                /* the job key of the look's stills (ctx+52, h+11308), below 12 */
    u32 type;                               /* their job type (request B+14, P+16) */
} drv_grain_cfg;
int drv_grain_install(const drv_grain_cfg *cfg);   /* 0, or the step that failed */
void drv_grain_service(u32 now);
int drv_grain_slot_begin(u32 *gen);
void drv_grain_slot_ready(u32 gen, const u8 *src, u32 side, u32 mean, const char *name);
void drv_grain_look_gain(u32 gain);
/* The optics layer without grain (core task): with gain 0 and on 1 the look's stills still go the mask route's work list,
 * as DRV_GRAIN_LIST (no grain blended), so that the layer's step is in it */
void drv_grain_look_optics(u32 on);
/* The lens's grain (core task): with on 1 the look's stills of the mask route that have a gain take its list without the
 * blend (as DRV_GRAIN_LIST) and keep the gain, the chroma and the texture for the lens's step, which puts the grain on
 * the picture after the lens's kernel (the image engine's program LENSG) */
void drv_grain_look_lens(u32 on);
/* The route of the next stills (core 1.21): DRV_GRAIN_GF - the grain film's work list (texture blend on the development,
 * stage 0x100); DRV_GRAIN_LIST - the monochrome profile's list (key 12: mask development 0x900, development 0x901) with the
 * texture built but no blend; DRV_GRAIN_MASK - that list, the texture blended on 0x901 with the mask as its weight. chroma:
 * the gain of the blend generator's noise in Cb and Cr, 0 - none. tag: a number the jobs keep (the bisection's level);
 * drv_grain_route_state - jobs with our texture released at the current tag since install, and alive with it now */
#define DRV_GRAIN_GF 0
#define DRV_GRAIN_LIST 1
#define DRV_GRAIN_MASK 2
#define DRV_GRAIN_CHROMA_MAX 1024
void drv_grain_route(u32 route, u32 chroma, u32 tag);
int drv_grain_route_state(u32 *freed, u32 *live);
/* The optics layer's probe (platform opticsdrv.c, core 1.33): a CPU step of our own in the look's still jobs on the mask
 * route (DRV_GRAIN_LIST, DRV_GRAIN_MASK), after the development into the picture buffer and before the pass to the job's
 * outputs. It measures and logs (level 1), also reads through the window's cached view when armed (level 2, one job an
 * arming), or writes stripes into the picture (level 3). drv_optics_install: once, the level 1..3 - 0, or a code (1 bad
 * level, 2 no memory, 10 and up a firmware function not as expected); not installed - the job lists are as without it.
 * drv_optics_arm: the next job of level 2 reads through the cached view. drv_optics_service: core task - the jobs'
 * reports to the log, the counts since install in *st */
enum {                                      /* the bisection's substages (opticsdrv.c's header), in their order */
    DRV_OPTICS_N, DRV_OPTICS_A0, DRV_OPTICS_A, DRV_OPTICS_B, DRV_OPTICS_C1, DRV_OPTICS_C2, DRV_OPTICS_C3, DRV_OPTICS_W0,
    DRV_OPTICS_W1, DRV_OPTICS_W2, DRV_OPTICS_D, DRV_OPTICS_E, DRV_OPTICS_F, DRV_OPTICS_FULL,
    /* the layer's substages (Bloom and Halation, opticsdrv.c's header), after the probe's: not in a bisection */
    DRV_OPTICS_L0, DRV_OPTICS_L1, DRV_OPTICS_L2, DRV_OPTICS_L3, DRV_OPTICS_L4, DRV_OPTICS_SUBS
};
#define DRV_OPTICS_PROBES (DRV_OPTICS_FULL + 1) /* the bisection's substages: N .. FULL */
#define DRV_OPTICS_TESTS (1u << DRV_OPTICS_C3)  /* tests only: the ones after them do not include them, so a reset there
                                                   does not end the bisection */
#define DRV_OPTICS_WORKER DRV_OPTICS_W0        /* from this substage on the work is done by the worker task */
#define DRV_OPTICS_CRUMB 28                 /* the crumb words: magic, boot, heartbeat ms, state (job << 16 | substage << 8 |
                                               phase), ticks, phases reached (bits), jobs listed, the last job ended; at the
                                               step's entry: psw, sp, the lowest sp seen, task id, its stack base and size,
                                               the request C (mode | RawJpeg << 16 | FileType << 24), the worker's
                                               request | done << 16 (16 bits each); the worker task (16..23): its loops,
                                               wakes with no request, those in a row at once, naps, the last wait's result,
                                               its phase, the ticks then, requests done; (24..27) at its start: its sp, psw,
                                               current | base priority << 16 (its TCB), the flags' ids req | done << 16 */
typedef struct {
    u32 jobs;                               /* jobs reported */
    u32 cached, cached_same;                /* of them: a cached read begun; ended with the same sum as past the cache */
    u32 armed;                              /* the arming not taken yet */
    u32 listed, noroom, lost;               /* steps put into lists, lists with no room, jobs not reported (ring) */
    u32 seconds;                            /* second jobs of RAW+JPEG presses listed without the layer (jobs = first) */
    u32 ended[DRV_OPTICS_SUBS];             /* our jobs ended (H3), by the substage they were listed with */
} drv_optics_info;
int drv_optics_install(u32 level);
/* The optics layer (Bloom and Halation, feature/optics-layer): its settings, given before drv_optics_install (core task;
 * the driver keeps a copy, makes its curves and takes its work buffer from the arena). route: DRV_OPTICS_PAIR - the
 * firmware's Soft Focus pair (enlarge 0x401 into a picture-sized buffer, blend 0x402), DRV_OPTICS_403 - a last step of
 * ours with the pass that enlarges and blends at once (0x403). 0, or a code (1 bad, 2 no memory) */
#define DRV_OPTICS_PAIR 1
#define DRV_OPTICS_403 2
#define DRV_OPTICS_ORDER_AUTO 0xffffffffu  /* the layer's byte positions guessed from the first dump (substage L1) */
typedef struct {
    u32 route;
    u32 width;                              /* the layer's width, 42..400 (the height by the picture's aspect) */
    u32 order;                              /* the bytes of Y, Cb, Cr in a layer word: py | pcb << 8 | pcr << 16, or AUTO */
    u32 gamma;                              /* the curve to linear light, x100 (200..300) */
    u32 tb, th;                             /* thresholds of Bloom and Halation, codes 0..255 */
    u32 sb, sh;                             /* their Gaussians: sigma of the first | of the second << 16, pixels of the
                                               picture (the second 0 - one Gaussian) */
    u32 mixb, mixh;                         /* the second Gaussian's weight, Q8 */
    u32 gb, gh;                             /* their gains, Q8 (the strength in them) */
    u32 dark;                               /* Halation by darkness, Q8 */
    s32 hcb, hcr;                           /* Halation's colour: Cb, Cr a unit of its Y, Q8 */
    u32 read;                               /* read the picture's rows for the sources (1) or not */
    u32 read_us;                            /* the read's time a job */
    u32 cached;                             /* the read through the window's cached view */
    u32 lcached;                            /* the layer read and written (L4) through the window's cached view */
    u32 emb;                                /* Bloom's source, as em (bloom_emission; emission when not given) */
    u32 em;                                 /* the source: 0 - the excess over the threshold; 1..64 - the emission of a
                                               blown pixel standing for em whites (optlayer.h's ol_emission) */
    u32 bdark;                              /* Bloom by darkness, Q8 */
    u32 hfirst;                             /* 1 - Halation's code from the place's own light, Bloom after it */
    u32 st;                                 /* Bloom's tail: sigma, pixels of the picture (0 - none) */
    u32 tmix;                               /* its weight, Q8 (0 - none; at most DRV_OPTICS_TAIL_MAX) */
    u32 haze;                               /* Bloom's haze: the share of all the light in the tail's sources, Q12 (0 -
                                               none; with a tail only) */
    /* The strengths (feature/optics-layer, after card166): a job's Bloom and Halation strengths 0..5 are the look's
     * optics rows' (drv_optics_strength) unless the set gives its own (a test: sbv, shv 0..5; DRV_OPTICS_ROWS - the
     * rows'). Strength k scales the gains gb, gh (those of the strongest step) by steps[0 Bloom, 1 Halation][k - 1]
     * percent; both 0 - the job gets no step at all */
    u32 sbv, shv;
    u32 steps[2][5];
    /* The scene's darkness (a night's lamp stands for many whites, a day's blown metal or window for few): from the layer's
     * Y, its mean and the share of its pixels at the code 200 or above (DRV_OPTICS_DAY_CODE: the Bloom threshold of
     * card167, fixed since card168 so that Bloom's own threshold does not move the day); the day's weight 0..256 grows
     * from 0 at day[0] to 256 at day[1] (mean, codes) or at day[2] .. day[3] (share, permille) - the larger of the two; the gains
     * of a day scene are day[4] (Bloom), day[5] (Halation) percent of the night's. day[4] = day[5] = 100 - off (Bloom's
     * 100 by default since card168: a diffusion filter glows by day as by night) */
    u32 day[6];
    u32 bench;                              /* 1 - the bench of card164/165 in every L4 job (CPU time, a test) */
    /* The strength's curves after the blur (card169; optlayer.h's ol_curve): Bloom's and Halation's toe and ceiling of
     * the added light, Q12 of white (0 each: no curve, the light as before) */
    u32 btoe, bmax, htoe, hmax;
    /* The jobs of a RAW+JPEG press that get the layer (card169): DRV_OPTICS_JOBS_FIRST - the first only (FileType 1,
     * whose picture is the JPEG; the second, FileType 3, makes the ORF's preview: camera's pictures compared), BOTH */
    u32 jobs;
    /* card170. The look's white (optlayer.h's ol_white): DRV_OPTICS_WHITE_OFF - the codes as they are (255), _AUTO - the
     * look's tables' (drv_optics_strength), else the shelf of the layer's Y, _TABLE - the tables' only, _LAYER - the
     * shelf only, or a code 160..255 (a test) */
    u32 white;
    s32 hcb2, hcr2;                         /* the halation's colour at its weak edge, Q8 (hcb, hcr: its strong one) */
    u32 hcode;                              /* the halation's code from which it has the strong colour (0 - one colour) */
    u32 hcore;                              /* 1 - its colour weighted by darkness once more (a white core) */
    u32 bcol;                               /* Bloom's colour: the share of its sources' chromaticity, Q8 (0 - neutral) */
    u32 pool;                               /* the first set's alone: the bytes of the lens's containers (lens_pool_bytes),
                                               0 - none: the worker's buffer is made that large at least and becomes the
                                               optics pool (drv_optics_pool) */
} drv_optics_layer_cfg;
#define DRV_OPTICS_WHITE_OFF 0
#define DRV_OPTICS_WHITE_AUTO 1
#define DRV_OPTICS_WHITE_TABLE 2
#define DRV_OPTICS_WHITE_LAYER 3
#define DRV_OPTICS_JOBS_FIRST 0
#define DRV_OPTICS_JOBS_BOTH 1
#define DRV_OPTICS_ROWS 0xff
#define DRV_OPTICS_TAIL_MAX 230             /* 90 %: the near part keeps 10 % (its share divides the tail, Q8) */
#define DRV_OPTICS_DAY_CODE 200            /* the day's share: the layer's pixels at this code or above */
int drv_optics_layer(const drv_optics_layer_cfg *c);
/* Further sets of the layer's settings, 1..DRV_OPTICS_SETS (core task, after drv_optics_layer): a job takes the set in
 * force when it is listed (drv_optics_set, between presses, as drv_optics_sub); the route, the width, the bytes and the
 * curve are the first set's. 0, or 1 (bad, or no layer) */
#define DRV_OPTICS_SETS 6
int drv_optics_layer_set(u32 k, const drv_optics_layer_cfg *c);
void drv_optics_set(u32 k);                 /* 0 - the first set ([optics]), 1..DRV_OPTICS_SETS - the further ones */
/* The look's optics rows' strengths of the chosen entry (core task, when they change): Bloom, Halation 0..5, and mono 1
 * when the colour tables in force are black and white (isp_mono: the halation's colour then 0 - a light halo on a black-
 * and-white film; its light kept), white - the tables' white (isp_white: a code of Y, 0 - not known). A job takes those in
 * force when it is listed (with its set, as drv_optics_set); mono and white hold for a test's strengths too */
void drv_optics_strength(u32 bloom, u32 halation, u32 mono, u32 white);
/* The lens of the layer (core/lens.c; opticsdrv.c, lensjob.h, lenstab.h): the image engine's programs instead of the
 * CPU's work. A job listed with a lens asks the reduction for the lens's layer (its width, the height by the picture's
 * aspect), then its worker posts the jobs of the lens's containers (omk_lensc.h) one request at a time on slot 0: the
 * cells (LENSC), the kernel band by band (LENSK), the grain (LENSG, when the lens has the look's grain: the route then
 * blends none), the layer (LENSL). Bloom and Halation of that job are not made - the layer is the lens's. Every check
 * comes before the first job (the planes against the containers' geometry, the tables made for the job's set): a
 * refusal there, or of the cells - the chain left out, the picture as without the layer. After the kernel's first job
 * the kernel goes on to its end (a job given up is waited for while the step waits); a failure then - the picture as
 * it is, the layer left out, a warning. Core task, before any job is listed: drv_optics_lens_progs - the containers by
 * kind (DRV_LENS_CELLS ..; cont 0 - none: without the cells or the layer no job gets the lens, without the kernel or the
 * grain those steps are left out), checked and kept for good with the blocks the worker writes (the jobs' parameters,
 * the tables, the preset words: a request given up may still read them), and the layer's width; drv_optics_lens_set -
 * set k (1..DRV_LENS_SETS) once: the variant's record (the arena, kept for good, checked against the containers) and
 * its name for the log; drv_optics_lens: the set of the jobs listed from now on (0 - none); drv_optics_lens_grain: the
 * look's grain for those jobs (gain 0 - none; which still gets it from the engine: its route's, drv_grain_look_lens) */
#define DRV_LENS_SETS 24
#define DRV_LENS_NAME 20
enum { DRV_LENS_CELLS, DRV_LENS_KERNEL, DRV_LENS_GRAIN, DRV_LENS_LAYER, DRV_LENS_PROGS };   /* lensjob.h's LJ_* */
typedef struct {
    u32 cont, cont_bytes;                   /* the group's container in the arena (64-aligned), checked; 0 - none */
    lc_info info;                           /* its check's numbers: the geometry, the jobs, the preset words */
    u32 preset_at;                          /* its first preset word in the block of the preset words */
    u32 recipe;                             /* 1 - its tables' recipe is made; 0 - the same as an earlier group's */
} drv_lens_prog;
typedef struct {
    drv_lens_prog g[DRV_LENS_PROGS];        /* by kind */
    u32 par, par_bytes;                     /* the jobs' block (one request at a time), its bytes: the largest job's */
    u32 tables, tables_vectors;             /* the tables' block (64 bytes a vector), made for a set by the worker */
    u32 preset, presets;                    /* the preset words' block (u32), all the groups' */
    u32 width;                              /* the lens's layer width */
    u32 y_flat;                             /* 1 - the layer's Y blended as it is, without the offset -128 (a debug
                                               build's [optics] lens_y_signed = off, for an L2 that writes Y without its
                                               offset); a release build gives 0: the offset always */
    u32 stop;                               /* a debug build's [optics] lens_jobs: the jobs of a still posted at most, in
                                               the groups' order (0 - all); a release build gives 0 and never reads it */
} drv_lens_progs;
typedef struct {
    u32 rec, rec_bytes;                     /* the variant's record of the lens table (arena) */
    char name[DRV_LENS_NAME];               /* for the job's line: "monocle f/7" */
} drv_lens_set;
int drv_optics_lens_progs(const drv_lens_progs *p);
/* The optics pool (opticsdrv.c, optpool.h): with the lens the worker's buffer of the CPU layer is one block for both
 * users - the layer's planes (Bloom, Halation) and the lens's containers - and holds one of them at a time: a still with
 * a lens gets no Bloom and Halation, one without gets no engine work, and the arena has no room for both next to the
 * grain's tile slot. A job is listed with the lens only while the pool holds the containers, with Bloom and Halation
 * only while it holds the layer's buffer; the worker takes it for a job's work and checks it again. Core task:
 * drv_optics_pool - the block (uncached) and its bytes, 0 - no pool; drv_optics_pool_release - what it holds given up
 * (no job gets it from then on): FREE - nobody uses it (the core task may write it), BUSY - jobs listed with it not
 * ended (rows 1) or the worker on it, ENGINE - a request of the engine pending (the lens's programs may still be read):
 * asked again later; drv_optics_pool_give - after FREE: what it holds from then on (LENS: the containers written in
 * again at their places of drv_optics_lens_progs) */
enum { DRV_POOL_NONE, DRV_POOL_LAYER, DRV_POOL_LENS };
enum { DRV_POOL_FREE, DRV_POOL_BUSY, DRV_POOL_ENGINE };
u8 *drv_optics_pool(u32 *bytes);
u32 drv_optics_pool_release(u32 rows, u32 *was);
void drv_optics_pool_give(u32 what);
int drv_optics_lens_set(u32 k, const drv_lens_set *s);
void drv_optics_lens(u32 k);
void drv_optics_lens_grain(u32 gain, u32 level);
/* Core task: the lens's grain weight by the picture's Y (omk_gmask.h's GM_NODES nodes, 0..1023, of core's mask curve) for
 * the grain program's table (the tables' section LC_TAB_GMASK); the worker makes the tables' block anew for its next job.
 * Until it is given: 1023 everywhere */
void drv_optics_lens_mask(const u16 *nodes);
/* Core task, at every change of the colour tables in force (isp_override; 0 - the camera's own again): the lens's tone
 * from them, the code -> linear light curve of its tables' block (the look's gamma and tone, lenstab.h's lt_look). The
 * worker makes the block anew for its next job. DRV_LENS_TONE_LOOK - the look's curve; else the sRGB curve: _NONE - the
 * tables set not both the gamma and the tone, _DIP - the curve falls too far below what it reached, _WHITE - its white
 * below 160 or its black not below half the white. *t: the white (the curve at full light), the black and the deepest
 * fall, codes x 16 */
enum { DRV_LENS_TONE_LOOK, DRV_LENS_TONE_NONE = 7, DRV_LENS_TONE_DIP, DRV_LENS_TONE_WHITE };   /* lenstab.h's LT_* */
typedef struct {
    u32 white, black, dip;
} drv_lens_tone;
int drv_optics_lens_tone(const void *block, drv_lens_tone *t);
/* The layer's state for the log: the smallest sigma (pixels) the transport gives a picture W wide, 0 - no layer; *wsize
 * the worker's buffer, *wbuf its address (the cached one) */
u32 drv_optics_layer_floor(u32 W, u32 *wsize, u32 *wbuf);
void drv_optics_arm(void);
void drv_optics_service(drv_optics_info *st);
/* The bisection (core 1.34): drv_optics_sub - the substage of the jobs listed from now on (after install: N, no step);
 * drv_optics_crumb - at start, the crumbs of the run before into old[DRV_OPTICS_CRUMB], this run's start (boot) in their
 * place: 1 - they were there (the memory outlived the reset or power-off); drv_optics_beat - core's heartbeat (ms);
 * names of substages and phases for the log */
void drv_optics_sub(u32 sub);
/* The empty loop of C3, W1 and W2 for the jobs listed from now on: n iterations (0 - the default, 1 000 000; at least 10
 * for W2), or for W1 a sleep of sleep_ms in the worker instead (0 - no) - the job waits as long with the CPU free */
void drv_optics_loop(u32 n, u32 sleep_ms);
int drv_optics_crumb(u32 boot, u32 *old);
void drv_optics_beat(u32 ms);
/* The worker task (core 1.37): made once by the core task, CPU 0, priority 56, its stack from the arena; it does the
 * work of the substages from W1 on for the step, which waits for it. 0 - running (*tid its id), or a code: 1 no probe,
 * 2 no memory, 3 no event flag, 4 the task not made, 5 made but not running after the wait */
int drv_optics_worker(u32 *tid);
/* Core task, a test of the worker without a picture ([optics] worker_test): a request of the loop of W2 handed and
 * waited for as the step does. 0 - answered (*us the wait, *work the worker's own time, *state OW_*), -1 no worker */
int drv_optics_worker_test(u32 *us, u32 *work, u32 *state);
const char *drv_optics_sub_name(u32 sub);
const char *drv_optics_phase(u32 phase);
#ifdef OMK_DEBUG
/* The step's probe of the image engine on the still's picture (a debug build's; opticsdrv.c, dspprobe.h): in every job
 * of ours the step hands a band of rows of the picture 0x1000 to the worker task before the layer; the worker adds the
 * band's bytes up on the CPU, posts the program (the DSP service, drv_dsp_run) - which reads a copy of the band in the
 * arena (COPY) or the picture by its bus address (FRAME) - and the job's record in the ring gets both sums and the
 * verdict. drv_optics_dsp - core task, after drv_optics_install, before the jobs get it: the settings and the blocks
 * (the arena's, uncached, kept for good: a request given up may still read them). 0, or -1 no step installed, -2 a bad
 * setting */
#define DRV_OPTICS_DSP_COPY 1
#define DRV_OPTICS_DSP_FRAME 2
#define DRV_OPTICS_DSP_RAW 3                /* the job's RAW by the developments' input (h+36), not the picture */
#define DRV_OPTICS_DSP_MIDDLE 0xffffffffu  /* y: the picture's middle */
typedef struct {
    u32 mode;                               /* DRV_OPTICS_DSP_* */
    u32 rows, y;                            /* the band: 1..256 rows (COPY: 1..64) from row y */
    u32 prog, cst, cst_bytes, cst_local;    /* the program's rows and constants (the image's, dsp_image) */
    u32 par, par_local;                     /* the parameters' block (12 bytes, 64-aligned) and their place in the window */
    u32 res_local;                          /* the result's place in the window (4 words) */
    u32 copy, copy_bytes;                   /* COPY: the block the band is copied into, rows x 10368 bytes */
    u32 wait_ms;                            /* the wait for the engine's answer */
} drv_optics_dsp_cfg;
int drv_optics_dsp(const drv_optics_dsp_cfg *c);
/* A debug build's read-only probes for the effects' pipeline ([debug] fx_probe; fxprobe.c): the still job's image work
 * heap and RAW descriptor at W, at a step of its own before the mask's development (before: 1) and after the
 * development (the optics step), and the heap in the core loop every idle_ms (0 - never); the walk of the heap's nodes
 * reads at most max (1..16) of them. drv_fx_setup - core task at start, mem an arena block of drv_fx_size() bytes:
 * 0, or -2 a bad setting; drv_fx_service - core loop: the records to the log */
u32 drv_fx_size(void);
int drv_fx_setup(u32 before, u32 max, u32 idle_ms, void *mem, u32 bytes);
/* The lease probe B1 (after drv_fx_setup with before on): at the step before the mask's development the JPEG's job of a
 * plain still takes a block of `bytes` of the image work heap without a wait and gives it back there. 0, or -2 */
int drv_fx_lease(u32 bytes);
void drv_fx_service(u32 now);
/* The phase `raw` of the effects' pipeline (fxraw.c; core/fxphase.c, [debug] fx_raw): the executor of omk_fx.h in the
 * JPEG's job of a plain still of the look - a step before the first development leases a block of the image work heap,
 * runs the stages into a copy of the RAW there and gives the developments the copy for their input; a step after the
 * last development (or the job's cleanup gate) gives the input and the lease back. stages: FX_BIT of the stages asked
 * for, ready: of those the phase can run (FX_MIX_STAGE - the copy's program below, FX_MARK); swap 0 - the copy is made
 * but the development keeps the RAW; hold - bytes of a lease alone held through the developments, no stage (0 - the
 * stages); plain - the stills of the look with no grain and no optics layer take the stock plain route with the phase;
 * dump - stills whose bands (fxraw.h: dump_rows rows of the copy at 3 heights, the cells' rows under them in M0 and
 * M) the step after the development copies into the block dump_buf of dump_cap bytes (arena, uncached) before the
 * lease's return, and the core task writes to the card (OMKIT\FX\FXnnnnnn.BIN) when the camera does not use it. The copy's program: its blocks (dsp_probe_load), 16 bytes of
 * parameters (source, destination, row step, rows - 1), 4 words of result (magic, rows, two sums), at most `lines`
 * rows a request. The source's program (FX_CELLS, the probe R7) the same way: 20 bytes of parameters (the band's first
 * RAW row, the plane p00's row, the plane's row pitch, the plane stride, rows of cells - 1), 6 words of result (magic,
 * rows of cells, the planes' lane sums), at most `klines` rows of cells a request. drv_fxr_setup - core task, at start, mem an arena block of drv_fxr_size() bytes: 0, or -2;
 * drv_fxr_service - core loop: the dump handed over (written only when busy is 0: core's card writes may go), the
 * records to the log */
/* The phase's programs of the image engine: the copy (FXC), the cells (FXK), the mix with the layers (FXM), the layers'
 * (their own order: fxphase.c), the lens's (omk_fxlens.h: its layer's FXW, its kernel's FXH and FXL; a level on M's FXGM
 * and FXA; a ring on M's FXO; the kernel of a record without one, FXB), Halation II's FXP (omk_fxh2.h) */
enum { FXR_P_COPY, FXR_P_CELLS, FXR_P_MIX, FXR_P_L0, FXR_P_L1, FXR_P_L2, FXR_P_FXW, FXR_P_FXH, FXR_P_FXL, FXR_P_FXGM,
       FXR_P_FXA, FXR_P_FXO, FXR_P_FXB, FXR_P_FXP, FXR_PROGS };
typedef struct {
    u32 prog, cst, cst_bytes, cst_local;    /* dsp_probe_load's blocks; prog 0 - not loaded */
    u32 par, par_local, res_local;
    u32 par_bytes, res_words, magic, lines; /* its parameters' and result's size, the result's first word, rows a request */
} drv_fxr_prog;
/* drv_fxr_cfg.black: the frame's own black (the RAW's descriptor), the setting's 256 when it is not plausible */
#define DRV_FXR_BLACK_AUTO 0x10000u
typedef struct {
    u32 stages, ready, swap, hold, plain, dump, wait_ms, white, black;
    u32 trace;                              /* [debug] fx_trace: W's, R's and F's steps and requests to the log */
    drv_fxr_prog pg[FXR_PROGS];
    fxbh_set bloom, halation;               /* the layers' settings (omk_fxbh.h), for the strengths 1..5 */
    u32 dump_buf, dump_cap, dump_rows;
    /* the lens on the mosaic: its stages (FX_BIT of FX_LENSK, FX_LENSL; 0 - none), the records of mode raw by set - 1
     * (omk_fxlens.h; the arena, kept for good, checked by core: 0 - none) and their CRC-32s (for the dump) */
    u32 lens;
    u32 lens_rec[DRV_LENS_SETS], lens_crc[DRV_LENS_SETS];
    /* Halation II (omk_fxh2.h): h2 1 - Halation is II (its source from M0 before the lens into its own working memory,
     * the program FXP; its settings h2set), 0 - the first version (halation above) */
    u32 h2;
    fxh2_set h2set;
} drv_fxr_cfg;
u32 drv_fxr_size(void);
int drv_fxr_setup(const drv_fxr_cfg *c, void *mem, u32 bytes);
void drv_fxr_service(u32 now, int busy);
/* Core task: the look's strengths now (the optics rows of the look's chosen entry while the look is active, else 0) and
 * mono 1 when the colour tables in force are black and white (isp_mono: Halation's colour then neutral, fxbh_mono, and
 * the lens without lateral colour or tint); W keeps them for its job (the job's snapshot: a preset changed
 * while the still is processed does not change it). drv_fxr_lens: the lens's set now (lens.c's numbering; 0 - none),
 * W's snapshot the same way */
void drv_fxr_look(u32 bloom, u32 halation, u32 mono);
void drv_fxr_lens(u32 set);
#ifdef OMK_EMU
/* An emulator build alone (the emulator runs no still's development, so no step of ours): the step's hand-over and the
 * worker's probe on a picture of `rows` + 8 rows made in the arena, its record into the ring as a job's. 0, or -1 */
int drv_optics_dsp_emu(void);
#endif
#endif
/* The image memory allocator in its large layout (mode 1, as for the ART filters) or not: the allocator setup hook
 * (platform pictprof.c) installed if needed; a change asks the GUI task for a picture mode rebuild (at the next UI read of
 * 111 or write). 0, or a code. drv_alloc_mode: the mode now (any task, any CPU) */
int drv_alloc_large(int on);
u32 drv_alloc_mode(void);
void drv_prof_prepare(void);               /* core task: the active profile's values into the block the hooks copy */
int drv_prof_take_recent(void);             /* 1 - shooting parameters were built a moment ago: a picture is being made */
/* The live view context the image module uses now: read only */
typedef struct {
    u16 active, last;                       /* slot numbers 0..4 */
    u32 gen;                                /* A+892 */
    u8 mode, mode2, desc, filter, toning;   /* A+260, +261, +954, +263, +264 */
    u8 cc, mc, level, shading, grain;       /* A+705, +730, +731, +732, +733 */
    u8 sat, sharp, grad, contrast;          /* A+752, +753, +754, +756 */
    u16 s12[2];                             /* A+706, +708: the first two of the 12 hue saturations */
    u8 tone[3];                             /* A+792, +793, +794 */
} drv_lv_view;
int drv_prof_lv_read(drv_lv_view *v);       /* 0, or -1: no valid active slot */
/* Pictures of profiles (OMK_PIC_*): height and the largest width (0, or -1 none here); a picture in meaning values
 * (OMK_ICON_*, 4 bits per pixel) put into the firmware's picture table: 0, -1 bad arguments, -2 no memory, -3 the table is
 * not as expected. Mode icons must have the full width */
int drv_prof_picture_size(u32 pic, u32 *w, u32 *h);
int drv_prof_picture(u32 pic, u32 w, u32 h, const u8 *pixels);
int drv_prof_picture_set(u32 pic);          /* 1 - the module's picture is in place */
/* Monochrome profile filter matrix for filter 1..8, level 1..3 (9 x s16; 0 - the camera's own): 0, -1 no room, -3 table */
int drv_prof_mono_matrix(u32 filter, u32 level, const s16 *matrix);
/* The matrices set since the last call take effect for CPU 0 too (one cache push for all of them): core task, at every
 * loop (prof_service); nothing owed - nothing done */
void drv_prof_flush(void);
int drv_prof_mono_matrix_get(u32 filter, u32 level, s16 *matrix);   /* the camera's own, also while replaced */
/* The camera itself is using the card (the media busy flags its own power code waits for): core postpones its writes */
int drv_card_busy(void);
/* An open file of the firmware stays valid only while the card stays mounted: a mount or an unmount (the camera's PC
 * mode, USB) frees every open file without a write, and the freed slot goes to the next fopen of anyone. drv_file_id:
 * the file's identity - nonzero while it is open, another value for another opening; 0 - freed. drv_card_mounted: the
 * card's volume is mounted (1) */
u32 drv_file_id(void *fp);
int drv_card_mounted(void);

/* Kernel tasks and objects of the three CPUs for the task dump (core/taskdump.c). Read only, no
 * locks, core task only. The tasks of other CPUs are read past the cache: a word they wrote a moment ago may still be old.
 * drv_task_read: slot of cpu - 1 a task, 0 an empty slot, 2 the slot's TCB pointer is not RAM (t->sp has it), -1 no more
 * slots (or not the expected layout).
 * drv_task_current: id of the task cpu runs now, -1 unknown; for cpu 0 also from any task of CPU 0 (a few reads of that
 * CPU's kernel words, no state of the driver: the event manager names the caller with it). drv_obj_read: an object waited for, by its DRV_TW_* kind and id
 * (semaphore, event flag, mutex): 0, -1 kind not known to the driver, -2 no such object. drv_mutex_read: mutex slot i of
 * cpu: 1 exists, 0 empty, -1 no more.
 * drv_ui_probe: the application state and the raw input byte; DRV_UI_HALF or DRV_UI_TRANSIENT for the states that should
 * last a moment only, 0 another state, -1 not readable. DRV_APP_SHOOTING: the application state of shooting, idle (the
 * camera after every picture of the test scenario; in the MTP mode of USB the state is not readable) */
#define DRV_TASK_RETS 6
#define DRV_TASK_NAME 20
enum { DRV_TS_RUN = 1, DRV_TS_RDY = 2, DRV_TS_WAI = 4, DRV_TS_SUS = 8, DRV_TS_DMT = 16 };   /* uITRON 4.0 TTS_*: WAI | SUS both */
enum {                                      /* uITRON 4.0 TTW_*, as the kernel keeps them */
    DRV_TW_SLP = 1, DRV_TW_DLY = 2, DRV_TW_SEM = 4, DRV_TW_FLG = 8, DRV_TW_SDTQ = 0x10, DRV_TW_RDTQ = 0x20, DRV_TW_MBX = 0x40,
    DRV_TW_MTX = 0x80, DRV_TW_SMBF = 0x100, DRV_TW_RMBF = 0x200, DRV_TW_MPF = 0x2000, DRV_TW_MPL = 0x4000
};
enum {
    DRV_TF_UNSTABLE = 1,                    /* the words changed while they were read */
    DRV_TF_CTX = 2,                         /* the saved context is the dispatcher's: the return addresses are real frames */
    DRV_TF_FILL = 4,                        /* the stack has the fill pattern: never is known */
    DRV_TF_BADSTACK = 8                     /* stack base, size or saved sp out of range: not scanned */
};
typedef struct {
    u16 id, state, wait, wobj;              /* wait and wobj only while waiting; wobj 0 for sleep and delay */
    u16 pri, bpri;
    u8 cpu, wup, sus, flags;
    u32 tmo;                                /* ticks left + 1, 0 - no timeout */
    u32 wptn, wmode;                        /* event flag wait */
    u32 entry, stk, stksz, sp;
    u32 never;                              /* bytes at the stack bottom never written (DRV_TF_FILL) */
    u32 ret[DRV_TASK_RETS];                 /* return addresses above the saved sp, innermost first, kernel ones left out */
    char name[DRV_TASK_NAME];
} drv_task;
typedef struct {
    u16 id, kind;
    u16 owner, atr;                         /* mutex: owner task id (0 free); attribute byte of the object */
    u32 a, b;                               /* semaphore: count, max; flag: pattern; mutex: ceiling priority */
} drv_obj;
int drv_task_read(u32 cpu, u32 slot, drv_task *t);
int drv_task_current(u32 cpu);
int drv_obj_read(u32 kind, u32 id, drv_obj *o);
int drv_mutex_read(u32 cpu, u32 i, drv_obj *o);
enum { DRV_UI_HALF = 1, DRV_UI_TRANSIENT = 2 };
#define DRV_APP_SHOOTING 0x5100
#define DRV_KEYS_S1_UP 0x02                 /* drv_ui_probe's keys: bit 1 set while the shutter is not half-pressed (camera
                                               logs: 0x14 with the half-press state 0x5101, 0x16 after it) */
int drv_ui_probe(u32 *app, u32 *keys);
/* drv_ui_state: the same answer in both builds, from RAM words only (the application's state by its chain of pointers,
 * the raw input byte) - no register: core's card writes wait in a passing state (power.c's power_ui_hold).
 * drv_ui_probe is the debug build's name of it */
int drv_ui_state(u32 *app, u32 *keys);

/* The debug service (core/debug.c, core 1.40).
 * drv_keep_area: memory that outlives a reset of the camera (not a power-off or the battery taken out), outside the
 * arena: uncached, written by tasks of CPU 0 only. 0 - none on this platform.
 * drv_ptp_add: a vendor operation of the USB picture transfer protocol (PTP) - code, data phase (0 none, 1 to the
 * computer, 2 from it), the handler - registered at every USB connection from then on, without a session; 0, -1 the table
 * is full or the code is there already. drv_ptp_install: the registration hook, once (0, or a code as drv_code_jump).
 * The handlers run in the firmware's PTP task (CPU 0, priority 55, about 1 KB of stack for them): short, no waits, no
 * card. drv_ptp_send: data to the computer, in pieces (the first one with the total length; pieces of odd length only
 * last), from a buffer that drv_ptp_buffer_ok accepts: 1 sent, 0 refused. drv_ptp_recv_len: the length of the data the
 * computer sends (once per operation of phase 2); drv_ptp_recv: len bytes of it into the buffer, 1 or 0.
 * drv_ptp_history: the firmware's own record of the last PTP operations, copied (bytes, 0 - none).
 * drv_mem_readable: where to read len bytes of addr, if that is memory a read cannot fault on (RAM; the cached alias is
 * turned into the uncached one), or 0 - not allowed.
 * drv_rename: a file in the same folder gets the new name (the target must not exist): 0 or the firmware's error */
#define DRV_PTP_PHASE_NONE 0
#define DRV_PTP_PHASE_OUT 1                 /* data to the computer */
#define DRV_PTP_PHASE_IN 2                  /* data from the computer */
typedef struct {
    u32 code, n, p[5];                      /* operation or response code, parameters used, parameters */
} drv_ptp_msg;
typedef void (*drv_ptp_fn)(const drv_ptp_msg *req, drv_ptp_msg *resp);
int drv_keep_area(void **base, u32 *size);
int drv_ptp_add(u32 code, u32 phase, drv_ptp_fn fn);
int drv_ptp_install(void);
int drv_ptp_buffer_ok(const void *buf);
int drv_ptp_send(const void *buf, u32 len, u32 total);
u32 drv_ptp_recv_len(void);
int drv_ptp_recv(void *buf, u32 len);
u32 drv_ptp_history(void *out, u32 max);
const volatile u8 *drv_mem_readable(u32 addr, u32 len);
int drv_rename(const char *from, const char *to);

/* The test scenario (core/shoot.c), core task only, never under drv_lock.
 * drv_shutter: the shutter button half (DRV_SHUTTER_HALF) or fully (DRV_SHUTTER_FULL) pressed (down 1) or released (0) -
 * by the button's own path (DRV_SHUTTER_KEYS: the key image of the key task, as a real press) or by the events of the
 * Wi-Fi remote (DRV_SHUTTER_WIFI); the firmware's answer (keys), 0 (wifi), -1 bad arguments.
 * drv_look_choose: as the user in the picture mode screen - entry `index` and the look on (on 1), or the look off (on 0);
 * core's look service tells the owner at its next loop. 0; -1 no look or a bad index; -4 the stored picture mode is not
 * the base one (as look_set). drv_look_find: the index of the entry of that name (case not minded), -1 none */
enum { DRV_SHUTTER_HALF = 0, DRV_SHUTTER_FULL = 1 };
enum { DRV_SHUTTER_KEYS = 0, DRV_SHUTTER_WIFI = 1 };
int drv_shutter(u32 key, int down, u32 path);
int drv_look_choose(int on, u32 index);
int drv_look_find(const char *name);

/* The restart (the debug service): the firmware's own reboot request, as its PTP operation 0x970A and the Wi-Fi remote's
 * reboot page post it - an event to the application, which, in the PC mode of USB (MTP), does an ordinary power-off with
 * the reason "reboot" (settings saved, the card unmounted, the power hooks run in the application's task) and a wake-up
 * alarm of 1 s. Outside the PC mode the application ignores it. Core task only, never under drv_lock. 0 posted, -1 not on
 * this platform */
int drv_restart_request(void);
/* The restart past the application (the test scenario without hands, core/handsfree.c): the same reboot power-off, run by
 * a firmware task of its own instead of the application's. 0 posted; -2 the firmware takes no such job now (try again
 * soon); -1 not on this platform; -3 no memory */
int drv_restart_hfw(void);
void drv_reset(u32 cause);                  /* the last resort: a reset by the watchdog, nothing saved; does not return */

/* The USB hold (core/handsfree.c): a hook on the firmware's use of its USB choice turns every choice into the mode held -
 * charge only (the camera shoots, no data link) or MTP; the firmware does the rest. The choice's values are the
 * firmware's own: 0 its dialog (or none yet), 1 Storage, 2 MTP, 3 charge only (13 Webcam, others) */
enum { DRV_USB_DIALOG = 0, DRV_USB_STORAGE = 1, DRV_USB_MTP = 2, DRV_USB_CHARGE = 3 };
typedef struct {
    u32 choice;                             /* the USB choice now */
    u32 factor;                             /* the start's factor: 4 - started for the computer (the cable to a host) */
    u32 link;                               /* TPC_CAMC's state byte (0x623a0b04): 1 in MTP, 2 in the dialog and in charge
                                               only (camera); for the log */
    u32 app;                                /* the application state, 0xffffffff - not readable (the PC mode of USB) */
} drv_usb_info;
int drv_usb_hold_install(void);             /* the hook in place: 0; otherwise the driver's code (once is enough) */
void drv_usb_hold(u32 mode);                /* 0 - the firmware's own choice; DRV_USB_CHARGE or DRV_USB_MTP - that one */
u32 drv_usb_hold_get(void);
u32 drv_usb_hold_hits(void);                /* choices the hook changed since the start */
void drv_usb_probe(drv_usb_info *u);
int drv_ok_key(int down);                   /* the OK key, by the keys' own path (as the shutter button): 0 - taken */

/* The DSP service (platform dspdrv.c; both builds - the lens effects of the optics layer use it): our programs on the
 * image engine as job 13 of the firmware's engine harness. All calls from a task of CPU 0; negative codes: -1 not CPU 0, -2 not ready,
 * -3 the table word's change failed, -4 a bad request, -5 the service broken at start, -6 job 13's setter not the stock
 * stub, -7 the last request has no answer yet, or another task of CPU 0 is inside the service (one caller at a time).
 * drv_dsp_init - once: the mailbox, the event, the safe program; drv_dsp_install - our setter in place (drv_dsp_run does
 * it too); drv_dsp_restore - the stock setter back, before a sleep or the power off; drv_dsp_run - post one request and
 * wait for it. Every address is in a region of DRV_MEM_ENGINE that core uses (drv_mem_use), uncached; prog at a 64-byte
 * boundary */
typedef struct {
    u32 prog;                               /* the program's rows (an image's block + its head); 0 - the safe program
                                               (job 13's stock one, it only stops): the setter is meant to refuse */
    u32 par, par_bytes, par_local;          /* parameters into the window at par_local (bytes; 0 bytes - none) */
    u32 cst, cst_bytes, cst_local;          /* the program's constants, the same way */
    u32 res_local, res_words;               /* words of the window the callback copies back (<= 64) */
    u32 slot;                               /* the engine's slot, 0 or 1 */
    u32 wait_ms;                            /* our deadline: the engine's 100 ms and the slot's queue */
    u32 reset;                              /* 1 - the setter resets the slot before the program (the firmware's
                                               reset of a slot, bounded; the debug bench's alone: a release build
                                               refuses it, -4, and res_words too - its callback copies no words) */
} drv_dsp_req;
typedef struct drv_dsp_res_s {              /* tagged: omk_dsp.h names it without this header */
    u32 outcome;                            /* DRV_DSP_* */
    u32 result;                             /* the firmware's result */
    u32 rejected;                           /* the setter's reason (DSP_REJ_*) */
    u32 reset;                              /* the setter's reset: 0 not asked, else status reads (bit 31: not ended) */
    u32 reset_us;
    u32 seq;
    u32 start_us, done_us, waited_us;       /* since the post: the setter, the callback, the end of the wait */
    u32 res_n;                              /* words of the window copied back (the request's res_words, if answered) */
    u32 res[64];
} drv_dsp_res;
/* drv_dsp_res.outcome: the program ran to its end; the setter refused the record and the safe program ran; the engine's
 * deadline passed (the firmware recovered the slot); the firmware refused the post on the way; no answer within our
 * wait (the request stays pending) */
enum { DRV_DSP_OK, DRV_DSP_REJECTED, DRV_DSP_ENGINE_LATE, DRV_DSP_FW_REFUSED, DRV_DSP_GIVEN_UP };
#define DRV_DSP_RESET_FAILED 0x80000000u    /* drv_dsp_res.reset: the slot's reset did not end within its bound */
int drv_dsp_init(void);
int drv_dsp_install(void);
int drv_dsp_restore(void);
int drv_dsp_run(const drv_dsp_req *q, drv_dsp_res *o);
int drv_dsp_pending(void);                  /* 1 - a posted request has no answer yet (one given up too): its blocks stay */
#ifdef OMK_DEBUG
void drv_dsp_cpu1_old(int old);             /* before drv_dsp_init: 1 - the old drop of the table line on CPU 1 (A/B) */
#endif
#ifdef OMK_EMU
int drv_dsp_emu_set(void);                   /* an emulator build alone: the table word from CPU 0, no check on CPU 1 */
int drv_dsp_emu_reset(void);                 /* an emulator build alone: the setter's reset on stand-in registers: 0 ok */
#endif

#endif
