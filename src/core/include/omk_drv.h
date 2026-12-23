/* Driver interface: everything core knows about the camera. Implementation: OMKit/src/platform/<platform>/<firmware>/. */
#ifndef OMK_DRV_H
#define OMK_DRV_H

#include "omk_types.h"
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
u32 drv_ext_level(void);                    /* its driver table's level for extensions (omk_ext.h) */
const char *drv_platform(void);             /* the owner name of its own services ("om5m2"): "<platform>.*" */
int drv_saved_cells(u32 addr, u32 len);     /* 1 - the range holds settings the camera saves to flash itself, in
                                               either alias (docs/platform/<platform>/storage.md) */
const char *drv_root(void);                /* OMKit folder on the card, with a trailing separator */
char drv_sep(void);                        /* directory separator */
int drv_check(void);                    /* 0: the firmware is the one the driver was built for */

#define DRV_UNCACHED 0x40000000u           /* cached address + this = the same memory, past the data cache */
#define DRV_TICKS_MASK 0x3fffffffu          /* drv_ticks: microseconds, 30 bits, wraps every ~1073 s */

void *drv_fopen(const char *path, const char *mode);   /* wb does not truncate the file */
/* The same for a path whose last part is a long name (FAT LFN, printable ASCII): the firmware's long-name walk. Read only:
 * that open refuses w, a and + (its own mode table), and no call of the firmware makes, renames or removes a long name.
 * Never with the truncation flag 2: that frees the file's clusters and leaves its entry as it was (emulator) */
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
 * Debug build's [core] fw_cache_inv only: the firmware function also discards the CPU's bus buffer, with writes
 * still on their way to memory. After a write through the uncached alias push the line out by reading or with
 * 0x60844232 (docs/platform/om5m2/memory.md, section 6) */
int drv_dcache_inv(u32 addr, u32 len);      /* drop data cache lines of this CPU (firmware code and data range only): 0, -1 out of range */
void drv_dcache_evict(void);                /* push this CPU's data cache out by reading 256 KB through it: after a write past the cache */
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
void drv_setting_write(u32 id, u32 value);  /* the settings server's write (CPU 0, a task): nddrv.c's one repair alone */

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

/* jmp in firmware code to target. 0 - installed; 1 - unexpected bytes in place; 2 - crosses a cache line. Core's own
 * hooks: the site is noted with the broker as core's (omk_hook.h) */
int drv_code_jump(u32 site, const u8 *before, void *target);

/* The broker's primitives (core/hook.c). DRV_JUMP_LEN bytes of a jump.
 * drv_code_may: every rule of the driver for a site, before anything is written (the broker's check phase and its
 * declarations): 0 - a jump (DRV_OP_JUMP, len its stock bytes) or a word (DRV_OP_WORD) or a region (DRV_OP_REGION) may go
 * there; 2 - a jump across an instruction cache line, or a word not aligned; 3 - not firmware memory the broker may
 * change (docs/platform/<platform>/memory.md), or OMKit's own memory; 4 - a section of it not loaded now.
 * drv_code_commit: one claim's writes, all or nothing. Under one lock every op's stock bytes are compared; if all are
 * stock, the words are written, then the jumps (each jump's first byte last), before the lock is let go. 0 all written;
 * 1 op *bad was not stock - nothing written; 2 op *bad did not read back after the writes - everything stays written (a
 * jump or word in place is never taken out: a task of another CPU may be inside it).
 * drv_hook_jump - core's drv_code_jump without the note (the broker keeps the claim).
 * drv_code_word - a firmware data word from stock to value, the driver's way (past the cache, under the lock, the
 * writing CPU's line written back and dropped under the same lock, never a bare invalidate: memory.md section 6), read
 * back: 0; 1 not stock; 2 not a firmware word. CPUs 1 and 2 are not asked: only words no task of theirs writes through
 * its cache may be claimed (memory.md). drv_code_read - len bytes as they are in memory, past the cache: 0, -1 not
 * firmware memory. Core task, or a CPU 0 task (drv_code_word from hook_word_set) */
#define DRV_JUMP_LEN 5
enum { DRV_OP_JUMP = 1, DRV_OP_WORD = 2, DRV_OP_REGION = 3 };
typedef struct {
    u32 addr;
    u32 kind;                               /* DRV_OP_JUMP or DRV_OP_WORD */
    u32 len;                                /* a jump: its stock bytes (DRV_JUMP_LEN or more); a word: 4 */
    const u8 *stock;
    u32 value;                              /* the jump's target, the word's new value */
} drv_code_op;
int drv_code_may(u32 kind, u32 addr, u32 len);
int drv_code_commit(const drv_code_op *ops, u32 n, u32 *bad);
int drv_hook_jump(u32 site, const u8 *before, void *target);
int drv_code_word(u32 addr, u32 stock, u32 value);
int drv_code_read(u32 addr, u8 *out, u32 len);
/* drv_core_site: core's i-th site in firmware memory (cached alias), whatever sets it and whenever: every code site it
 * jumps from (*kind DRV_OP_JUMP, all the bytes it displaces) and every firmware table, record or pointer word it replaces
 * (*kind DRV_OP_REGION, a range covering them). 0; 1 past the last; 2 none at i now (a table that moves, not in place):
 * go on with i + 1. The broker notes them all before the first extension loads (hook_core_sites) */
int drv_core_site(u32 i, u32 *addr, u32 *len, u32 *kind);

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
    u32 first_take;                         /* drv_ticks of the first still's parameter build since power-on, | 1; 0 none */
} drv_prof_info;
int drv_prof_count(u32 *colors, u32 *monos);
int drv_prof_install(int cache_inv);        /* cache_inv: drv_dcache_inv instead of the read eviction */
void drv_prof_set(u32 prof);
/* 1 - the UI is not told of the active profile yet: its reads of the picture mode answer the camera's own, the shooting,
 * live view and the rebuild have the profile all the same. For the time before the profile's sign is there: a screen that
 * read the profile's mode without its picture drew nothing and did not ask again. 0 - told, at the next read */
void drv_prof_ui_hide(int on);
u32 drv_prof_get(void);
int drv_prof_base(void);
u32 drv_prof_stored_mode(void);            /* the stored picture mode as the driver reads it (for the log) */
void drv_prof_stats(drv_prof_info *st);
int drv_prof_service(void);
/* The film look (core/look.c, platform pictprof.c): a stock picture mode of the strip (the slot,
 * by name - drv_look_slots lists them) shows the look. drv_look_install: 0; -1 no such slot; 1..3 as drv_prof_install;
 * 4 the slot's column is not the one known; above 20 the UI pointers. drv_look_list: the entries' names (copied), the
 * chosen one: 0, -1 bad, -2 no memory. drv_look_stats: seq changes when the user turns the look on or off (ui_on), pick
 * when a dial on the look's item chooses an entry (index: the working entry - not a favourite's, which is shown only
 * while the cursor is on the favourites row). drv_look_active: any task on CPU 0 */
typedef struct {
    u32 seq, ui_on, active, pick, index, count, swallowed, swallow_kind, dial_last;
} drv_look_info;
int drv_look_install(int cache_inv, const char *slot);
const char *drv_look_slots(void);
int drv_look_slot(const char *slot);        /* 1: a slot of that name here (drv_look_install would not answer -1) */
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
/* API 26, the favourites row (core task): drv_look_settle - the slot the cursor's coming or a dial's steps left on the
 * row, put in force once the hand has stopped (its event for the module); drv_look_due_ms - how soon the core loop is to
 * run again for it, ms (0 - nothing waits) */
void drv_look_settle(void);
u32 drv_look_due_ms(void);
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
/* Live ND beyond the camera's own steps (API 22, core/nd.c; platform nddrv.c). drv_nd_supported: the highest step the
 * platform can give (6 - ND64), 0 - none. drv_nd_install: steps up to max in the menus, the CP button and the exposure, once
 * (0; 1 - unexpected values in place, nothing changed; 2 - a jump or the UI's hooks could not go in; -1 bad max).
 * drv_nd_service: core loop, puts back what the firmware's unpacking of its GUI data took (1 - put back). drv_nd_state
 * (debug build): the highest step installed (0 - none), the ND number now, the times put back.
 * The camera's settings hold ND16 for a step beyond it, the step itself is core's to keep: drv_nd_choice - the steps
 * chosen now (0 none), one word for the store, given back to drv_nd_install at the next start. drv_nd_adopt: the settings
 * of a camera that still holds such steps itself (LIVEND 1.0) put right, once the modules run (what was changed, 0
 * nothing). Core task */
int drv_nd_supported(void);
int drv_nd_install(u32 max, u32 choice);
u32 drv_nd_choice(void);
u32 drv_nd_adopt(void);
int drv_nd_service(void);
void drv_nd_state(u32 *max, u32 *number, u32 *put);
/* Every frame of the steps beyond the camera's own merged by OMKit ([LIVEND] merge), after drv_nd_install: log 1 (debug
 * build, else ignored) writes every event of those shots to the log (0, or as drv_nd_install; -1 no memory or not
 * installed). drv_nd_merge_service: core loop, each shot's summary (and events) to the log once the camera is quiet */
int drv_nd_merge(u32 log);
void drv_nd_merge_service(void);
/* Between the UI hooks' file (pictprof.c) and nddrv.c: the two settings whose values are nddrv.c's. drv_nd_ui_read: what
 * the UI gets for the stored value; drv_nd_ui_write: what is stored for the UI's. drv_ui_share: the hooks in, with or
 * without the profiles (0, else the step that failed); drv_ui_share_service: kept in while nothing else does it */
#define DRV_ND_ID_NUMBER 1710               /* the Live ND number */
#define DRV_ND_ID_CP 2228                   /* the CP button's mode */
u32 drv_nd_ui_read(u32 id, u32 stored);
u32 drv_nd_ui_write(u32 id, u32 value);
int drv_ui_share(void);
int drv_ui_share_service(void);
/* The look's Color + Level row (API 26, platform pictprof.c): drv_look_flags - OMK_LOOK_FLAG_* of every entry (copied,
 * count <= OMK_LOOK_MAX); the row is installed at the first call. 0; -1 bad or no look; -2 the row not available (not
 * installed: the column has none). drv_look_filter_labels: 1 - its "Level" dial label picture is in place. Core task */
int drv_look_flags(const u8 *flags, u32 count);
int drv_look_filter_labels(void);
/* The look's favourites row (API 26, platform pictprof.c): drv_look_favs - its slots and what it and the hints show
 * (copied; checked by core). 0; -1 bad or no look; -2 the row not available (not installed). Core task */
struct omk_look_favs;
int drv_look_favs(const struct omk_look_favs *f);
#define DRV_FAV_SUM_WORDS ((OMK_FAV_SUM + 3) / 4)   /* a slot's summary with its zero in words: the row's drawing */
/* The look's optics rows (API 20, platform pictprof.c): drv_look_optics - entry's strengths (OMK_OPTICS_ROWS of
 * 0..OMK_OPTICS_MAX) to show; another entry than the UI shows: dropped (0). 0, -1 bad, -2 the rows are not available
 * (not installed on this firmware). Core task */
int drv_look_optics(u32 entry, const u8 *strength);
/* The optics rows wanted (core task, before the look is installed): only with the effects in RAW on ([optics] effects,
 * core/fxphase.c); without them they are not installed at all and drv_look_optics answers -3 */
void drv_look_rows(int on);
int drv_look_picture_size(u32 pic, u32 *w, u32 *h);
int drv_look_picture(u32 pic, u32 w, u32 h, const u8 *pixels);
/* The EXIF UserComment of the following pictures (S+0xf7c, written in the shooting parameter reader's filter): text up to
 * 117 printable characters, 0 - the camera's own. 0, -1 no shared state (neither profiles nor look installed).
 * drv_exif_count: pictures that got it */
int drv_exif_text(const char *t);
u32 drv_exif_count(void);
/* The phase `raw`'s flag (platform fxraw.c, CPU 0): t[n] into the last n characters of UserComment in S, while a
 * module's text is in force there (a text reaching into them ends in '~'). 1 written, 0 not */
int drv_exif_flag(u8 *s, const char *t, u32 n);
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
int drv_isp_camera_gamma(u32 still, u16 *out, u32 *id);   /* API 25: the camera's own gamma, 0, -1 none yet, -3 */
int drv_isp_camera_tone(u32 still, u16 *out, u32 *id);    /* API 25: the camera's own tone, 0, -1 none yet, -3 */
/* API 25: a picture mode's tone and Cb/Cr gains on the last job's block, the camera's own gains; 0, -1 none yet, -3, -4 */
int drv_isp_mode_base(u32 still, u32 mode, u16 *tone, u16 *gains, u32 *code);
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
/* The lens's sets (core/lens.c: type x variant, 1..DRV_LENS_SETS; 0 - none; DRV_LENS_ABSENT - a lens asked for whose
 * table is not on the card: refused at the stills) */
#define DRV_LENS_SETS 24
#define DRV_LENS_ABSENT 0xffu
#ifdef OMK_DEBUG
/* A debug build's read-only probes for the effects' pipeline ([debug] fx_probe; fxprobe.c): the still job's image work
 * heap and RAW descriptor at W and at a step of its own before the mask's development (before: 1), and the heap in the
 * core loop every idle_ms (0 - never); the walk of the heap's nodes
 * reads at most max (1..16) of them. drv_fx_setup - core task at start, mem an arena block of drv_fx_size() bytes:
 * 0, or -2 a bad setting; drv_fx_service - core loop: the records to the log */
u32 drv_fx_size(void);
int drv_fx_setup(u32 before, u32 max, u32 idle_ms, void *mem, u32 bytes);
/* The lease probe B1 (after drv_fx_setup with before on): at the step before the mask's development the JPEG's job of a
 * plain still takes a block of `bytes` of the image work heap without a wait and gives it back there. 0, or -2 */
int drv_fx_lease(u32 bytes);
void drv_fx_service(u32 now);
#endif
/* The phase `raw` of the effects' pipeline (fxraw.c, both build kinds; core/fxphase.c): the executor of omk_fx.h in the
 * JPEG's job of a plain still of the look - a step before the first development leases a block of the image work heap,
 * runs the stages into a copy of the RAW there and gives the developments the copy for their input; a step after the
 * last development (or the job's cleanup gate) gives the input and the lease back. stages: FX_BIT of the stages asked
 * for, ready: of those the phase can run (FX_MIX_STAGE - the copy's program below, FX_MARK); swap 0 - the copy is made
 * but the development keeps the RAW; hold (a debug build's) - bytes of a lease alone held through the developments, no
 * stage (0 - the stages); plain - the stills of the look with no grain take the stock plain route
 * with the phase; dump, trace (a debug build's) - stills whose bands (fxraw.h: dump_rows rows of the copy at 3 heights, the cells' rows under them in M0 and
 * M) the step after the development copies into the block dump_buf of dump_cap bytes (arena, uncached) before the
 * lease's return, and the core task writes to the card (OMKIT\FX\FXnnnnnn.BIN) when the camera does not use it. The copy's program: its blocks (dsp_prog_load), 16 bytes of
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
    u32 prog, cst, cst_bytes, cst_local;    /* dsp_prog_load's blocks; prog 0 - not loaded */
    u32 par, par_local, res_local;
    u32 par_bytes, res_words, magic, lines; /* its parameters' and result's size, the result's first word, rows a request */
} drv_fxr_prog;
/* drv_fxr_cfg.black: the frame's own black (the RAW's descriptor), the setting's 256 when it is not plausible */
#define DRV_FXR_BLACK_AUTO 0x10000u
typedef struct {
    u32 stages, ready, swap, hold, plain, dump, wait_ms, white, black;
    u32 trace;                              /* [debug] fx_trace: W's, R's and F's steps and requests to the log */
    u32 fail;                               /* [debug] fx_fail: FX_BIT of the stages refused at their start (a probe of
                                               the ways a still goes on without a stage; 0 in a release build) */
    drv_fxr_prog pg[FXR_PROGS];
    fxbh_set bloom;                         /* Bloom's settings (omk_fxbh.h), for the strengths 1..5 */
    u32 dump_buf, dump_cap, dump_rows;
    /* the lens on the mosaic: its stages (FX_BIT of FX_LENSK, FX_LENSL; 0 - none), the records of mode raw by set - 1
     * (omk_fxlens.h; the arena, kept for good, checked by core: 0 - none) and their CRC-32s (for the dump) */
    u32 lens;
    u32 lens_rec[DRV_LENS_SETS], lens_crc[DRV_LENS_SETS];
    /* Halation (II, omk_fxh2.h: its source from M0 before the lens into its own working memory, the program FXP) - its
     * settings */
    fxh2_set h2set;
} drv_fxr_cfg;
u32 drv_fxr_size(void);
int drv_fxr_setup(const drv_fxr_cfg *c, void *mem, u32 bytes);
void drv_fxr_service(u32 now, int busy);
/* Core task: the look's strengths now (the optics rows of the look's chosen entry while the look is active, else 0) and
 * mono 1 when the colour tables in force are black and white (isp_mono: Halation's colour then neutral, fxh2_mono, and
 * the lens without lateral colour or tint); W keeps them for its job (the job's snapshot: a preset changed
 * while the still is processed does not change it). drv_fxr_lens: the lens's set now (lens.c's numbering; 0 - none),
 * W's snapshot the same way */
void drv_fxr_look(u32 bloom, u32 halation, u32 mono);
void drv_fxr_lens(u32 set);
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
int drv_prof_picture_fresh(u32 pic);        /* 1 - no picture of ours there yet (a first set, safe under a screen) */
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
 * last a moment only, DRV_UI_DOWN going to power-off or sleep, 0 another state, -1 not readable. DRV_APP_SHOOTING: the application state of shooting, idle (the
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
/* DRV_UI_DOWN: the camera going to power-off or sleep - only the write hold takes it (power_ui_hold, card_busy); the
 * rescue, the task dump and the debug snapshots see it as a lasting state */
enum { DRV_UI_HALF = 1, DRV_UI_TRANSIENT = 2, DRV_UI_DOWN = 3 };
#define DRV_APP_SHOOTING 0x5100
#define DRV_KEYS_S1_UP 0x02                 /* drv_ui_probe's keys: bit 1 set while the shutter is not half-pressed (camera
                                               logs: 0x14 with the half-press state 0x5101, 0x16 after it) */
int drv_ui_probe(u32 *app, u32 *keys);
/* drv_ui_state: the same answer in both builds, from RAM words only (the application's state by its chain of pointers,
 * the raw input byte) - no register: core's card writes wait in a passing state (power.c's power_ui_hold).
 * drv_ui_probe is the debug build's name of it */
int drv_ui_state(u32 *app, u32 *keys);
int drv_safe_held(void);                    /* 1 - the platform's safe key is held at core's start: nothing loads */
/* The platform's named events (ev_declare_drv) and core's services for it (svc_offer_core), declared before any extension
 * loads (module.c) */
void drv_offers(void);
extern u32 drv_ev_ui_write_id, drv_ev_ui_after_write_id, drv_ev_ui_read_id;   /* om5m2's events: 0 - not declared */
/* Drawing on a screen (the service "core.draw", omk_draw.h): the picture mode screen's strip (256 x 256) or the whole
 * screen (720 x 480, the camera's C3D kind 7), in core's Color Creator renderer on CPU 1 (editor.c). drv_ui_draw: checked
 * whole, then published to the renderer - 0; -1 refused (or the other size while one is up); -3 the renderer still reads
 * the other buffer; -4 not on this firmware or no memory. drv_ui_draw_off: no drawing, the strip its own again */
#define DRV_DRAW_RECORDS 512
#define DRV_DRAW_BYTES 98304
int drv_ui_draw(const void *cani, u32 size);
void drv_ui_draw_off(void);
void drv_draw_service(u32 now);             /* the core loop, while neither the profiles nor the look have an owner (their
                                               services do it otherwise): the drawing's upkeep */
struct omk_mod;
void drv_draw_drop(struct omk_mod *m);      /* core.draw's owner failed to start: no callback of its own is called again */
void drv_still_drop(struct omk_mod *m);     /* the same for the values a failed owner put into the profiles' stills */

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
/* The ui scripts of the test scenario (core/shoot.c ui:<NAME>), core task only, never under drv_lock. drv_key: a key by
 * its code in the firmware's key names table (DRV_KEY_*; others refused), down 1 pressed, 0 released: the API's answer
 * (0 - taken), -1 a key not allowed. drv_dial: detents (-8..8, not 0) of the front (rear 0) or rear (rear 1) dial: 0; -1
 * bad arguments; -2 the dial not there. drv_look_item_now: the item under the cursor of the picture mode screen (2148,
 * the item of ours in place of the strip it stores). drv_gui_state: the GUI's screen, group << 8 | state (the GUI
 * object's bytes 0 and 1, read past the cache) */
#define DRV_KEY_OK 0x0004
#define DRV_KEY_UP 0x0005
#define DRV_KEY_DOWN 0x0006
#define DRV_KEY_LEFT 0x0007
#define DRV_KEY_RIGHT 0x0008
#define DRV_KEY_PLAY 0x0087
#define DRV_KEY_MENU 0x0089
#define DRV_KEY_INFO 0x1205
int drv_key(u32 code, int down);
int drv_dial(int rear, int detents);
u32 drv_look_item_now(void);
u32 drv_gui_state(void);

/* The DSP service (platform dspdrv.c; both builds - the phase `raw` uses it, fxraw.c): our programs on the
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
                                               refuses it, -4) */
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
#ifdef OMK_EMU
int drv_dsp_emu_set(void);                   /* an emulator build alone: the table word from CPU 0, no check on CPU 1 */
int drv_dsp_emu_reset(void);                 /* an emulator build alone: the setter's reset on stand-in registers: 0 ok */
#endif

#endif
