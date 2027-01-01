/* Modules: the .OMM file format and the core loader.
 * File: 64-byte header | image (code, constants, data; linked at address 0) | relocations u32[relocs] |
 * resource directory omm_res[res_count] | in-memory resource data res_bytes | on-demand data res_disk.
 * CRC32 of the whole file with zero in place of the crc field.
 * Relocation: add the image execution address to the word at the offset (may be unaligned: an immediate in an instruction).
 *
 * A platform extension, OMKIT\EXT\NAME.OMX (omk_ext.h, tools/mkmod.py --ext): magic OMX_MAGIC, the platform tag (OMX_TAG
 * bytes, zero-padded: the driver's drv_name()) right after the header, then as above, with a second relocation list
 * u32[pcrels] after the first: 32-bit fields of PC-relative jumps and calls to the firmware, from which the loader takes
 * the image's execution address. reserved[0] - pcrels, reserved[1] - the platform's extension API level it was built
 * for (OMX_LEVEL_MASK) and OMX_THIRD_PARTY for one built outside OMKit's tree. */
#ifndef OMK_MOD_H
#define OMK_MOD_H

#include "omk_api.h"
#include "omk_core.h"

#define OMM_MAGIC 0x4d4b4d4f                /* 'OMKM' */
#define OMX_MAGIC 0x584b4d4f                /* 'OMKX': a platform extension */
#define OMX_TAG 16
#define OMX_LEVEL_MASK 0xffffu              /* reserved[1]: the platform's extension API level it was built for ... */
#define OMX_THIRD_PARTY 0x80000000u         /* ... and this bit: built outside OMKit's tree (mkmod.py without --in-tree) */
#define EXT_DIR "EXT"
#define EXT_MAX 4
/* An extension's claims resource (mkmod.py from res/claims.txt): every site and RAM region it may claim, and the memory
 * it needs, checked by core before its ext_init (module.c ext_declare). {u32 count, omx_claim[count]} */
#define OMK_RES_CLAIMS 0x8001
/* A module's settings for the menu page (res/settings.txt), id 0: {u16 version 1, u16 count}, count of these; a later
 * kind may have more after them. Core takes them when the module runs (modsw.c) and leaves out a kind it does not know */
#define OMK_RES_SETTINGS 0x8002
#define OMM_SET_SWITCH 1                    /* kind: on or off */
#define OMM_SETS 8                          /* settings of a module at most */
typedef struct {
    u8 kind, def, nvalues, reserved;        /* def: without a line in OMKIT.INI; nvalues, reserved: 0 */
    char key[16], label[20];                /* zero-terminated: the key in [NAME]; at most OMM_SET_LABEL characters */
} omm_setting;
#define OMM_SET_LABEL 14
#define OMX_CLAIM_MEMORY 4                  /* kind: addr = the bytes of arena memory it allocates at most (its image too) */
typedef struct {
    u8 kind, len;                           /* HOOK_DECL_JUMP / WORD / REGION (omk_hook.h), OMX_CLAIM_MEMORY; stock bytes */
    u16 reserved;
    u32 addr;                               /* the site; a region's start */
    u8 stock[8];                            /* a jump's or word's stock bytes; a region: its length (u32) */
} omx_claim;
#define OMM_FORMAT 1
#define OMM_HEAD 64
#define OMM_NAME 8
#define OMM_RES_ONDEMAND 1                  /* resource read from the card on demand: the offset is within the res_disk data */
#define OMK_RES_STRINGS 0x8000             /* string table, id 0: {u16 count, u16 0, u16 offsets[count]}, zero-terminated strings */

typedef struct {
    u32 magic;
    u16 format, api;                        /* api: API version the module was built with; must not be newer than core */
    char name[OMM_NAME];                    /* upper case, zero-padded; matches the file name */
    u32 version;                            /* upper 16 bits: major, lower: minor */
    u32 image, bss, entry;                  /* image size, size of bss after it, module_init offset */
    u32 relocs, res_count, res_bytes;
    u32 flags, crc;
    u32 res_disk;                           /* bytes of on-demand data at the end of the file */
    u32 reserved[2];                        /* an extension: pcrels, the extension API level; a module: 0 */
} omm_head;

typedef struct {
    u16 type, id, reserved, flags;          /* no languages: strings are English only */
    u32 offset, size;                       /* within the in-memory data or, with OMM_RES_ONDEMAND, within the on-demand data */
} omm_res;

#define MOD_MAX 16

enum { MOD_LOADING = 1, MOD_RUNNING, MOD_FAILED };

struct omk_mod {
    char name[OMM_NAME + 1];
    int owner, state;
    u32 version, image_size, bss, entry;
    u8 *image;                              /* write address */
    u8 *exec;                               /* execution address */
    omm_res *dir;
    u8 *res;
    u32 res_count, res_bytes, res_disk, disk_at;   /* disk_at: where the on-demand data is in the file */
    u8 *disk;                               /* the on-demand data in memory while module_init runs (module.c), else 0 */
    const u8 *strings;                      /* string table or 0 */
    u32 nstrings;
    char path[OMK_PATH_MAX];                /* module file: for reading resources on demand */
    omk_store *store;
    omk_power_fn power_fn;                  /* api->on_power */
    void *power_ctx;
    void (*tick_fn)(void *ctx);             /* api->every */
    void *tick_ctx;
    u32 tick_ms, tick_at;
    int dir_made;                           /* its folder OMKIT/NAME is there (api.c, the first file call) */
    int ext;                                /* a platform extension (omk_ext.h), loaded before the modules */
    u32 ext_level;                          /* its header's level word (OMX_LEVEL_MASK, OMX_THIRD_PARTY) */
    u32 crc;                                /* its file's CRC (the header's): the start record keeps a file off by it */
    u32 load_ms, init_ms;                   /* a debug build's boot timing: open, read and check of the file; module_init */
};

int mod_runs(const char *name);              /* 1 - a module of that name runs */
int modules_load(void);                     /* from [modules] in OMKIT.INI, in the core task; 0 - stopped by a power-off or
                                               a sleep: call again when the camera runs */
u32 modules_count(void);
/* A debug build's boot timing for the log: "NAME load+init, ..." of every module loaded, in load order, into buf (cut to cap - 1) */
void modules_boot_times(char *buf, u32 cap);
omk_mod *module_at(u32 i);

/* Calls module_init; host tests replace it, module code cannot run there */
extern int (*module_call)(void *entry, const omk_api *api, omk_mod *m);
/* Calls an extension's ext_init (the table is an omk_ext_api); host tests replace it */
extern int (*ext_call)(void *entry, const omk_api *api, omk_mod *m, const void *x);
const void *omk_ext_get(void);              /* ext.c: the driver table for extensions */
u32 extensions_count(void);

const omk_api *omk_api_get(void);

/* power.c: tell the running modules about a power state (OMK_POWER_*), in the order of api->on_power */
void modules_power(u32 event);

#endif
