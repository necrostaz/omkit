/* core services shared by its parts: time, memory, config. */
#ifndef OMK_CORE_H
#define OMK_CORE_H

#include "omk_drv.h"
#include "omk_mem.h"

#define CORE_VERSION "1.48"
#define CORE_KIND OMK_BUILD                  /* "release" or "debug" (omk_types.h): the first line of the log names it */
#ifndef CORE_BUILD                          /* the Makefile: git branch@commit of the build, "-dirty" with changes */
#define CORE_BUILD "unknown"
#endif

/* Milliseconds since camera start. The driver counter wraps every 1073 s, so call this at least once every 17 minutes */
u32 omk_ms(void);
#ifdef OMK_DEBUG
void omk_ms_add(u32 ms);                    /* clock.c: time the tick counter could not see (a long sleep) */
#endif

/* Config C:\OMKIT\OMKIT.INI: sections, key = value, comments ; and #. Names are case-insensitive */
#define CFG_MAX 8192                        /* bytes read of it */
#define CFG_ENTRIES 128                     /* keys */
int cfg_load(void);                     /* 1 - read, 0 - did not exist, sample created, -1 - failed */
const char *cfg_str(const char *section, const char *key, const char *def);
int cfg_int(const char *section, const char *key, int def);
int cfg_bool(const char *section, const char *key, int def);
int cfg_ext_on(const char *name);       /* [extensions]: 1 - the extension loads, 0 - not, -1 - not named, or not on, off or always */
/* The text the file was parsed in, in place: the table's words point into it, at the file's own offsets. len: the bytes
 * read (more than CFG_MAX: a longer file; 0: no file), crc: their CRC-32 */
const char *cfg_raw(u32 *len, u32 *crc);
int cfg_size(const char *section, const char *key, u32 *out);   /* bytes, suffixes K and M: 1 - present, 0 - no such key, -1 - not a number */
u32 cfg_count(void);
void cfg_entry(u32 i, const char **section, const char **key, const char **value);
int cfg_debug_section(const char *section);   /* 1 - a section of the debug build, in a release build */
u32 cfg_bad_lines(u32 *first);          /* how many lines failed to parse, and the number of the first one */
#ifdef OMK_DEBUG
/* A one-shot file of the OMKit folder with keys of one section (no header, or that section's), read after OMKIT.INI:
 * its keys win. 1 read (wrong: its lines not understood), 0 not there, -1 longer than 1 KB (not used). Once per start */
int cfg_once(const char *name, const char *section, u32 *wrong);
void cfg_once_drop(void);                   /* its keys forgotten (it could not be consumed) */
const char *cfg_once_str(const char *section, const char *key);   /* a key of the one-shot file itself, or 0 */
#endif

int str_ieq(const char *a, const char *b);
u32 str_len(const char *s);

#define OMK_PATH_MAX 64
int omk_path(char *out, const char *dir, const char *name);   /* OMKit root + [dir\] + name; -1 - too long */
/* The OMKit folder keeps only OMKIT.INI, CORE.BIN and MODULES; the rest goes into folders */
#define CORE_NAME "CORE.BIN"                /* the image the loader reads (its own copy of the name: the stub's omk_path) */
#define CFG_NAME "OMKIT.INI"                /* the settings */
#define LOG_DIR "LOG"                       /* CORE.LOG, the log of the runs one after another */
#define LOG_NAME "CORE.LOG"
#define STORE_DIR "STORE"                   /* the stores of core and the modules */
u32 omk_file_len(const char *path);         /* the length its folder has for the file, 0 - no such file (or an empty one) */
int omk_dir(const char *dir);               /* OMKit root + dir made if missing: 0, or -1 */
void api_res_batch(int on);                 /* api.c: 1 - module_init runs, its resource reads share one open file */
int omk_name83(char *out, const char *in, int ext);           /* 8.3 name in upper case; -1 - invalid */
int omk_name_core(const char *name);            /* 1 - a name core keeps for itself: no module's */
int omk_name_mod(char *out, const char *key);   /* the module a key of [modules] names, in upper case; -1 - none core loads */
int omk_name_ext(char *out, const char *base, const char *ext);   /* base.ext into out[13]; -1 - not a valid 8.3 name */
int omk_name_long(char *out, const char *in);   /* a long card name as is into out[OMK_NAME_MAX]; -1 - invalid */
u32 crc32_update(u32 crc, const void *data, u32 n);           /* start with 0 */


int core_in_task(void);                     /* main.c: 1 - the caller is the core task (by its stack) */
void core_mark_ended(void);                 /* main.c: the run reached the end of a power-off */
int core_prev_ended(void);                  /* main.c: 1 - the previous run ended with a power-off (or it is not known) */
struct omk_store;
struct omk_store *core_store_handle(void);  /* main.c: core's own store (CORE), or 0 */
int mod_start_safe(void);                   /* module.c: the safe key asked, the start record judged; 1 - safe mode */
int mod_start_step(const char *name, u32 crc);   /* module.c, the start record: a step begins; 1 - it is off, skip it */
void mod_start_done(void);                  /* module.c: every extension and module loaded and the camera runs */
#ifdef OMK_DEBUG
const char *core_run(void);                 /* main.c: this power-on's name (8 hex digits) */
#endif
/* debug.c: core is about to write to the card (begin 1) or is done (0) - the log, a store, a file of the debug service;
 * what - the path. Snapshots of the file tasks around it when the debug service is on; nothing otherwise, and nothing at
 * all in a release build */
#ifdef OMK_DEBUG
void core_card_write(int begin, const char *what);
#else
#define core_card_write(begin, what) ((void)0)
#endif

/* grain.c: the look's grain - the tile containers, the slot and the driver's hooks; its work from the core loop */
void grain_service(u32 now);
struct omk_mod;
u32 grain_list(struct omk_mod *m, char (*files)[13], u32 max);   /* API 17: the grain containers; the first call takes the service */
void grain_fx(void);                        /* after the modules: the hooks for the effects in RAW when no grain put them in */
int grain_hooked(void);                     /* 1: the look's job hooks in (by the grain or for the effects) */
const char *grain_owner(void);              /* the grain service's module, 0 - none (core's summary, main.c) */
void grain_drop_module(struct omk_mod *m);  /* the owner failed module_init: no grain, the service is free */
int grain_look(u32 entry, s32 tile, u32 level);   /* the look owner's choice (look.c checks the owner): 0, -1 bad, -2 no service */

/* fxphase.c: the phase `raw` of the effects' pipeline (both build kinds: a release build's effects with their defaults,
 * a debug build's probes and keys too). The effects are the look's: fxphase_boot at start reads the keys alone (a debug
 * build's probes and early modes set up there); fxphase_setup - once, from look_enable before the look's hooks (it
 * starts the DSP service, loads the programs and the lens's records); fxphase_lost - the look's hooks failed after it:
 * the phase off; fxphase_modules - after the modules: the effects asked for but no module owns the look (one line);
 * fxphase_early - 1: a debug build's keys want the phase or a probe at start, without a look (main.c: spare memory at
 * start too). Its service in the core loop; fxphase_plain - 1: the stills of the look with no grain take the plain
 * route with the phase (grain.c keeps the allocator's large layout for them); fxphase_look - the look's strengths or
 * lens, or the ISP block in force (black and white or colour) changed: to the driver now (look.c, isp.c) */
void core_spare(void);                      /* main.c: spare memory taken, once (look_enable; a debug build's probes) */
/* main.c: core's summary after the modules, two INFO lines - each within the log's line (log.c LINE_MAX) at the longest
 * names (8) and numbers (10 digits): the services' modules ("-" none); the effects, the DSP service, the look's job
 * hooks, spare memory (used of size, "untouched" - not taken, "none" - the platform has none) and the arena */
#define CORE_SERVICES_FMT "core: services: profiles %s, look %s, ISP %s, grain %s"
#define CORE_STATE_FMT "core: effects in RAW %s, DSP %s, the look's job hooks %s; spare memory %s; arena %u of %u used"
#define CORE_STATE_USED_FMT \
    "core: effects in RAW %s, DSP %s, the look's job hooks %s; spare memory %u of %u used; arena %u of %u used"
void fxphase_boot(void);
void fxphase_setup(void);
void fxphase_lost(void);
void fxphase_modules(void);
int fxphase_early(void);
void fxphase_service(u32 now, int busy);   /* busy: core's card writes wait (power_writes_wait) */
int fxphase_on(void);                       /* 1: the phase set up (its steps need the look's job hooks, grain_fx) */
int fxphase_plain(void);
void fxphase_look(void);

/* main.c: boot timing, a debug build's (CONTRIBUTING 4.2). boot_poll: the camera's half-press looked for now, between
 * the steps of the boot (module.c after each module); the service loop looks for it and for the first still after ready */
#ifdef OMK_DEBUG
void boot_poll(void);
#else
#define boot_poll() ((void)0)
#endif

#endif
