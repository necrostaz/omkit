/* Module loader: [modules] in OMKIT.INI, files MODULES\NAME.OMM.
 * A failing module logs its reason, the others still load. Module code runs only after the CRC32 check. */
#include "omk_core.h"
#include "omk_debug.h"
#include "omk_ev.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_power.h"
#include "omk_store.h"
#include "omk_prof.h"
#include "omk_look.h"
#include "omk_isp.h"
#include "omk_ext.h"
#include "omk_svc.h"
#include "omk_hook.h"

#define MOD_DIR "MODULES"
#define MAX_IMAGE (2u << 20)
#define MAX_RES (2u << 20)
#define MAX_RES_COUNT 1024
#define MAX_DISK (64u << 20)
#define RELOC_CHUNK 64
/* The on-demand data of a module is kept in memory while its module_init runs (see load_file): at most DISK_KEEP_MAX
 * bytes, and only when the arena's largest free piece is DISK_KEEP_FREE larger than the copy - a short-lived copy is not
 * worth a module's own allocations running short. The bundled modules have 67 KB (41 profile pictures) and 15 KB (12
 * look pictures); the arena is about 3 MB */
#define DISK_KEEP_MAX (256u << 10)
#define DISK_KEEP_FREE (512u << 10)

static omk_mod mods[MOD_MAX];
static u32 nmods;

/* The names core keeps for itself: its folders on the card (OMKIT\LOG, STORE, MODULES, EXT, GRAIN, LENS, DSP, FX),
 * its sections of OMKIT.INI ([core], [modules], [grain], [optics], [debug], [shoot]), its store (STORE\CORE.*) and the
 * card's folder itself. A module of such a name would share them: its folder, its section and its store are its name's
 * (tools/mkmod.py refuses them too) */
static const char *const core_names[] = {"CORE", "MODULES", "EXT", "LOG", "STORE", "GRAIN", "LENS", "DSP", "FX",
                                         "OPTICS", "DEBUG", "SHOOT", "OMKIT"};

static int core_name(const char *name)
{
    u32 i;

    for (i = 0; i < sizeof(core_names) / sizeof(core_names[0]); i++)
        if (str_ieq(name, core_names[i]))
            return 1;
    return str_ieq(name, drv_platform());   /* "om5m2.*" events and services are the driver's */
}

static int call_entry(void *entry, const omk_api *api, omk_mod *m)
{
    return ((int (*)(const omk_api *, omk_mod *))entry)(api, m);
}

int (*module_call)(void *entry, const omk_api *api, omk_mod *m) = call_entry;

static int call_ext(void *entry, const omk_api *api, omk_mod *m, const void *x)
{
    return ((int (*)(const omk_api *, omk_mod *, const void *))entry)(api, m, x);
}

int (*ext_call)(void *entry, const omk_api *api, omk_mod *m, const void *x) = call_ext;
static u32 nexts;

u32 extensions_count(void)
{
    return nexts;
}

u32 modules_count(void)
{
    return nmods;
}

omk_mod *module_at(u32 i)
{
    return i < nmods ? &mods[i] : 0;
}

static int read_exact(void *fp, void *buf, u32 n)
{
    u8 *p = buf;
    u32 got;

    while (n) {
        got = drv_fread(p, 1, n, fp);
        if (!got)
            return -1;
        p += got;
        n -= got;
    }
    return 0;
}

static u32 get32(const u8 *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static void put32(u8 *p, u32 v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

/* String table: {u16 count, u16 0, u16 offsets[count]}, zero-terminated ASCII strings; the last byte of the table is zero,
 * so every string ends inside it. 0 - valid */
static int check_strings(omk_mod *m, const u8 *t, u32 size)
{
    u32 count, i, off;

    if (size < 4 || t[size - 1])
        return -1;
    count = t[0] | t[1] << 8;
    if (4 + 2 * count > size)
        return -1;
    for (i = 0; i < count; i++) {
        off = t[4 + 2 * i] | t[5 + 2 * i] << 8;
        if (off < 4 + 2 * count || off >= size)
            return -1;
    }
    m->strings = t;
    m->nstrings = count;
    return 0;
}

/* Reads of the on-demand data for its CRC: 4 KB at a time (each fread is a request to the firmware file server). Cached
 * core memory: modules load in the core task only.
 * The data has to pass through here for the CRC anyway, so it is also copied into a block of core's (m->disk) that lives
 * until module_init returns: api->res_read is served from it without touching the card. A module that sets its pictures
 * at start read them one by one before - a seek and a read each, 41 times for the profiles. Without the block (too
 * large, no room) res_read reads the file as it does after module_init */
static u8 crc_chunk[4096];

/* An extension's claims resource (omk_mod.h OMK_RES_CLAIMS), while its file is in memory: every declared site is its stock
 * and nobody else's now, the memory it needs is there. 0 or the reason */
static const char *ext_declare(omk_mod *m)
{
    const omx_claim *c;
    omk_mem_info mi;
    u32 i, n = 0, total, used, largest, len;
    const u8 *at = 0;
    int rc;

    for (i = 0; i < m->res_count; i++)
        if (m->dir[i].type == OMK_RES_CLAIMS && m->dir[i].id == 0 && !(m->dir[i].flags & OMM_RES_ONDEMAND)) {
            at = m->res + m->dir[i].offset;
            if (m->dir[i].size < 4)
                return "its claims resource is damaged";
            mem_copy(&n, at, 4);
            if (n > (m->dir[i].size - 4) / sizeof(omx_claim) || m->dir[i].size != 4 + n * sizeof(omx_claim))
                return "its claims resource is damaged";        /* n checked first: n * size could wrap */
            break;
        }
    if (!at)
        return "its file declares no claims (res/claims.txt)";
    c = (const omx_claim *)(at + 4);
    for (i = 0; i < n; i++, c++) {
        if (c->kind != OMX_CLAIM_MEMORY && c->kind != HOOK_DECL_JUMP && c->kind != HOOK_DECL_WORD &&
            c->kind != HOOK_DECL_REGION)
            return "its claims resource has a kind this core does not know";
        if (c->kind == OMX_CLAIM_MEMORY) {  /* its limit, unless [NAME] memory sets a smaller one */
            mem_info(m->owner, &mi);
            mem_arena(&total, &used, &largest);
            if (c->addr > largest + mi.used)
                return "the memory it declares is not free in the arena";
            if (!mi.limit || mi.limit > c->addr) {
                if (mem_owner_limit(m->owner, c->addr))
                    return "its image alone is larger than the memory it declares";
            }
            continue;
        }
        mem_copy(&len, c->stock, 4);
        rc = hook_declare(m->name, c->kind, c->addr, c->kind == HOOK_DECL_REGION ? len : c->len, c->stock);
        if (rc == -2)
            return "a declared site is not its stock (another firmware, or patched by something else)";
        if (rc == -3)
            return "a declared site is held by another owner (the log names it)";
        if (rc == -5)
            return "a declared word or region holds settings the camera saves to flash itself";
        if (rc)
            return "a declared site is not firmware memory, or not loaded, or no room";
    }
    return 0;
}

/* OMKIT\CLAIMS.TXT: other loaders' claims, "OWNER ADDRESS LENGTH" a line (hex address, decimal length; # comments), so a
 * clash with one is refused and named. Read once, before the extensions */
#define CLAIMS_TEXT 2048
static char claims_text[CLAIMS_TEXT];

static u32 hex_or_dec(const char **p)
{
    const char *s = *p;
    u32 v = 0, base = 10;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }
    for (;; s++) {
        u32 d = *s >= '0' && *s <= '9' ? (u32)(*s - '0') : base == 16 && (*s | 0x20) >= 'a' && (*s | 0x20) <= 'f' ?
                (u32)((*s | 0x20) - 'a' + 10) : 99;

        if (d >= base)
            break;
        v = v * base + d;
    }
    *p = s;
    return v;
}

static void foreign_claims(void)
{
    char path[OMK_PATH_MAX];
    char *s, *owner;
    const char *q;
    void *fp;
    u32 n, site, len, count = 0;

    omk_path(path, 0, "CLAIMS.TXT");
    fp = drv_fopen(path, "r");
    if (!fp)
        return;
    n = drv_fread(claims_text, 1, CLAIMS_TEXT - 1, fp);
    drv_fclose(fp);
    claims_text[n] = 0;
    for (s = claims_text; *s;) {
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
            s++;
        if (!*s)
            break;
        if (*s == '#') {
            while (*s && *s != '\n')
                s++;
            continue;
        }
        owner = s;
        while (*s && *s != ' ' && *s != '\t' && *s != '\n')
            s++;
        if (*s)
            *s++ = 0;                       /* the owner's name stays in claims_text */
        while (*s == ' ' || *s == '\t')
            s++;
        q = s;
        site = hex_or_dec(&q);
        while (*q == ' ' || *q == '\t')
            q++;
        len = hex_or_dec(&q);
        s = (char *)q;
        while (*s && *s != '\n')
            s++;
        if (site && len) {
            hook_foreign(owner, site, len);
            count++;
        }
    }
    log_printf(OMK_LOG_INFO, "hooks: %u claims of other loaders (CLAIMS.TXT)", count);
}

/* Reads and checks the file, loads the image and resources. 0 or the reason text; the caller frees the owner's memory */
static const char *load_file(omk_mod *m, void *fp)
{
    omm_head h;
    u32 crc, i, k, n, off[RELOC_CHUNK], base, extra, total, used, largest;

    char tag[OMX_TAG];
    u32 pcrels = 0;
    const char *plat;

    if (read_exact(fp, &h, sizeof(h)))
        return "file shorter than header";
    if (h.magic != (m->ext ? OMX_MAGIC : OMM_MAGIC) || h.format != OMM_FORMAT)
        return m->ext ? "not an OMKit extension or unknown format" : "not an OMKit module or unknown format";
    if (m->ext) {                           /* the platform tag: the driver's name, exactly */
        if (read_exact(fp, tag, sizeof(tag)))
            return "file shorter than header";
        plat = drv_name();
        for (i = 0; i < OMX_TAG; i++)
            if (tag[i] != (i < str_len(plat) ? plat[i] : 0))
                return "built for another platform or firmware";
        if ((h.reserved[1] & OMX_LEVEL_MASK) > drv_ext_level())
            return "needs a newer extension API level of this platform";
        if ((h.reserved[1] & OMX_LEVEL_MASK) < OMK_EXT_MIN)
            return "has no extension API level";
        m->ext_level = h.reserved[1];
        pcrels = h.reserved[0];
    } else if (h.reserved[0] || h.reserved[1])
        return "sizes in the header are out of range";
    for (i = 0; i < OMM_NAME; i++)
        if (h.name[i] != (i < str_len(m->name) ? m->name[i] : 0))
            return "name in the file differs from the file name";
    if (h.api > OMK_API_VERSION)
        return "needs a newer core API";
    if (mod_start_step(m->name, h.crc))     /* from here its file's contents run through core, then its code */
        return "off (the start record)";
    /* h.image >= 4: the relocation bound below is h.image - 4 (an image of 1..3 bytes would make it wrap) */
    if (h.image < 4 || h.image > MAX_IMAGE || h.bss > MAX_IMAGE || h.entry >= h.image || h.relocs > h.image / 4 + 1 ||
        h.res_count > MAX_RES_COUNT || h.res_bytes > MAX_RES || h.res_disk > MAX_DISK || pcrels > h.image / 4 + 1)
        return "sizes in the header are out of range";
    m->res_bytes = h.res_bytes;
    m->res_disk = h.res_disk;
    m->disk_at = OMM_HEAD + (m->ext ? OMX_TAG : 0) + h.image + (h.relocs + pcrels) * 4 + h.res_count * sizeof(omm_res) +
                 h.res_bytes;
    m->version = h.version;
    m->image_size = h.image;
    m->bss = h.bss;
    m->entry = h.entry;
    crc = h.crc;
    h.crc = 0;
    h.crc = crc32_update(0, &h, sizeof(h));
    if (m->ext)
        h.crc = crc32_update(h.crc, tag, sizeof(tag));
    /* Whole cache lines (MEM_LINES): the image is written here through the arena's uncached address, but the module
     * runs at the cached alias (m->exec), and the relocations below point its own variables there too - its data and
     * bss go through the data cache of CPU 0, the only CPU module code runs on. Every other block of the arena is
     * used past the cache. A line shared with a neighbour would be written back with the neighbour's bytes as they
     * were when the line was read: the fault that corrupted a module when core's stack shared lines with the arena */
    m->image = mem_alloc_for(m->owner, h.image + h.bss, MEM_IMAGE | MEM_LINES);
    if (!m->image)
        return "no memory for the image";
    m->exec = drv_exec_addr(m->image);
    base = (u32)(uptr)m->exec;
    if (read_exact(fp, m->image, h.image))
        return "file ends inside the image";
    h.crc = crc32_update(h.crc, m->image, h.image);
    for (i = 0; i < h.relocs; i += n) {
        n = h.relocs - i < RELOC_CHUNK ? h.relocs - i : RELOC_CHUNK;
        if (read_exact(fp, off, n * 4))
            return "file ends inside relocations";
        h.crc = crc32_update(h.crc, off, n * 4);
        for (k = 0; k < n; k++) {
            if (off[k] > h.image - 4)
                return "relocation outside the image";
            put32(m->image + off[k], get32(m->image + off[k]) + base);
        }
    }
    /* an extension's calls and jumps to the firmware: linked at 0, the field is the target less its offset; at base it
     * must be the target less (base + offset) */
    for (i = 0; i < pcrels; i += n) {
        n = pcrels - i < RELOC_CHUNK ? pcrels - i : RELOC_CHUNK;
        if (read_exact(fp, off, n * 4))
            return "file ends inside relocations";
        h.crc = crc32_update(h.crc, off, n * 4);
        for (k = 0; k < n; k++) {
            if (off[k] > h.image - 4)
                return "relocation outside the image";
            put32(m->image + off[k], get32(m->image + off[k]) - base);
        }
    }
    if (h.res_count) {
        m->dir = mem_alloc_for(m->owner, h.res_count * sizeof(omm_res) + h.res_bytes, MEM_IMAGE);
        if (!m->dir)
            return "no memory for resources";
        m->res = (u8 *)(m->dir + h.res_count);
        if (read_exact(fp, m->dir, h.res_count * sizeof(omm_res) + h.res_bytes))
            return "file ends inside resources";
        h.crc = crc32_update(h.crc, m->dir, h.res_count * sizeof(omm_res) + h.res_bytes);
        for (i = 0; i < h.res_count; i++) {
            omm_res *r = &m->dir[i];
            u32 limit = r->flags & OMM_RES_ONDEMAND ? h.res_disk : h.res_bytes;

            if (r->offset > limit || r->size > limit - r->offset)
                return "resource outside the resource data";
            if (r->type == OMK_RES_STRINGS && r->id == 0) {
                if (r->flags & OMM_RES_ONDEMAND)
                    return "string table must stay in memory";
                if (check_strings(m, m->res + r->offset, r->size))
                    return "string table damaged";
            }
        }
        m->res_count = h.res_count;
    }
    if (h.res_disk && h.res_disk <= DISK_KEEP_MAX) {
        mem_arena(&total, &used, &largest);
        if (largest >= h.res_disk + DISK_KEEP_FREE)
            m->disk = mem_alloc(h.res_disk);    /* core's block: load_one frees it, whatever becomes of the module */
    }
    for (i = 0; i < h.res_disk; i += n) {   /* on-demand data: its CRC, and the copy for module_init when there is one */
        n = h.res_disk - i < sizeof(crc_chunk) ? h.res_disk - i : sizeof(crc_chunk);
        if (read_exact(fp, crc_chunk, n))
            return "file ends inside on-demand resources";
        h.crc = crc32_update(h.crc, crc_chunk, n);
        if (m->disk)
            mem_copy(m->disk + i, crc_chunk, n);
    }
    if (drv_fread(&extra, 1, 1, fp))
        return "file longer than the header says";
    if (h.crc != crc)
        return "checksum mismatch";
    mem_set(m->image + h.image, 0, h.bss);
    drv_code_sync(m->exec, h.image + h.bss);
    m->crc = crc;
    return 0;
}

/* Safe mode: the start record (docs/extensions.md, section 6), one for the extensions and the modules, in core's store
 * (CORE, key KEY_START: two copies with a CRC, rewritten in place). Before each one's file is read past its header,
 * core writes its name and its file's CRC there: the step covers the rest of its file, its declarations, its init and
 * the time until the next one's step. "*" covers core's own event hooks; an extension's install() is its own step.
 * Once the camera runs with them all the record says so (mod_start_done, after "ready": no write more before it). Found
 * unfinished at the next start, after a run that did not end with a power-off, under the same core:
 *  - the first stop in a name (its file's CRC): tried again, said;
 *  - the second, with no start that went through in between: off - that file is not loaded (for "*": core's event hooks
 *    are not put in) until a new version of the file, a new core, or a start with the safe key held. Other files may
 *    have stopped between the two: each has a strike of its own.
 * A record a different core wrote starts again. The platform's safe key held at start (drv_safe_held, om5m2: INFO)
 * loads no extension or module that start and forgets every "off". Written only where core writes to the card. A
 * power-off that comes while a step runs is no stop, however long the step takes: the card-off gate writes the run's end
 * itself then (power.c, power_step) */
#define KEY_START 8                         /* store CORE; main.c has 1, 4, 5 */
#define REC_MAX 4
enum { REC_IDLE = 0, REC_STARTING = 1, REC_RUNNING = 2 };
typedef struct {
    char name[OMM_NAME];                    /* "*": core's event hooks; empty: a free entry */
    u32 crc;                                /* its file's */
} rec_file;
typedef struct {
    u32 core;                               /* core_id of the core that wrote it */
    u32 state;
    rec_file now;                           /* whose step runs */
    rec_file strike[REC_MAX];               /* a start stopped in it, none went through since; the oldest first */
    rec_file off[REC_MAX];                  /* off; the oldest first */
} start_rec;
static start_rec rec;
static int rec_safe;                        /* the safe key: nothing loads this start */
static int rec_judged;                      /* rec_start has read the record this start */
static int rec_on;                          /* the record is kept (core's store is open, the card is core's to write) */

/* This core: its version, its kind and its build - a fixed core of the same version tries everything again */
static u32 core_id(void)
{
    static const char id[] = CORE_VERSION " " CORE_KIND " " CORE_BUILD;

    return crc32_update(0, id, sizeof(id) - 1);
}

/* On the card now, while the camera runs: with a power-off begun the card is the gate's */
static void rec_write(void)
{
    omk_store *s = core_store_handle();

    if (!rec_on || !s)
        return;
    if (store_set(s, KEY_START, &rec, sizeof(rec), OMK_STORE_PERSIST)) {
        log_printf(OMK_LOG_WARN, "start record: no room in core's store");
        rec_on = 0;
        return;
    }
    if (power_running())
        store_save_now(s);
}

static void rec_set(rec_file *f, const char *name, u32 crc)
{
    u32 i;

    for (i = 0; i < OMM_NAME; i++)
        f->name[i] = *name ? *name++ : 0;
    f->crc = crc;
}

static int rec_is(const rec_file *f, const char *name, u32 crc)
{
    u32 i;

    if (f->crc != crc)
        return 0;
    for (i = 0; i < OMM_NAME; i++) {
        if (f->name[i] != *name)
            return 0;
        if (*name)
            name++;
    }
    return !*name;
}

static const char *rec_what(const rec_file *f, char *buf)
{
    if (f->name[0] == '*')
        return f->name[1] ? "the last run's profile at the start" : "core's event hooks";
    mem_copy(buf, f->name, OMM_NAME);
    buf[OMM_NAME] = 0;
    return buf;
}

/* A list's entry of that file, or -1 */
static int rec_find(const rec_file *list, const char *name, u32 crc)
{
    int i;

    for (i = 0; i < REC_MAX; i++)
        if (list[i].name[0] && rec_is(&list[i], name, crc))
            return i;
    return -1;
}

static void rec_drop(rec_file *list, int i)
{
    for (; i < REC_MAX - 1; i++)
        list[i] = list[i + 1];
    rec_set(&list[REC_MAX - 1], "", 0);
}

static void rec_add(rec_file *list, const rec_file *f)
{
    int i;

    for (i = 0; i < REC_MAX && list[i].name[0]; i++)
        ;
    if (i == REC_MAX) {                     /* full: the oldest gives way */
        rec_drop(list, 0);
        i--;
    }
    list[i] = *f;
}

/* The safe key: every "off" forgotten, nothing loads */
static void rec_forget(void)
{
    char n[OMM_NAME + 1];
    u32 i;

    for (i = 0; i < REC_MAX; i++)
        if (rec.off[i].name[0])
            log_printf(OMK_LOG_WARN, "start record: %s is on again (the safe key)", rec_what(&rec.off[i], n));
    mem_set(&rec, 0, sizeof(rec));
    rec.core = core_id();
    power_step(0);                          /* a step may be open: the last run's profile, the key seen after it */
    rec_write();
}

/* At the start, before anything loads: the record read and judged. With [debug] card_writes = off it is neither read nor
 * kept: what is on the card would be judged again and again, and nothing could clear it */
static void rec_start(void)
{
    char n[OMM_NAME + 1], name[OMM_NAME + 1];
    omk_store *s = core_store_handle();
    u32 i, id = core_id();
    int k;

    rec_judged = 1;
    if (!s || !core_card_ok())
        return;                             /* no store, no record: everything loads */
    rec_on = 1;
    if (store_get(s, KEY_START, &rec, sizeof(rec)) != (int)sizeof(rec))
        mem_set(&rec, 0, sizeof(rec));
    if (rec_safe) {
        rec_forget();
        return;
    }
    if (rec.core != id) {
        if (rec.core)
            log_printf(OMK_LOG_INFO, "start record: written by another core, started again");
        mem_set(&rec, 0, sizeof(rec));
        rec.core = id;
        return;
    }
    for (i = 0; i < REC_MAX; i++)
        if (rec.off[i].name[0])
            log_printf(OMK_LOG_ERROR, "start record: %s is off: two starts stopped in it (a new version of its file, a "
                       "new core, or a start with the safe key held tries it again)", rec_what(&rec.off[i], n));
    if (rec.state != REC_STARTING || !rec.now.name[0])
        return;
    if (core_prev_ended())                  /* a power-off while loading: not a stop; the name forgotten below, so that a
                                               stop before this start's first step is not put on it */
        log_printf(OMK_LOG_INFO, "start record: the last start was cut short by a power-off, not a stop");
    else {
        mem_copy(name, rec.now.name, OMM_NAME);
        name[OMM_NAME] = 0;
        k = rec_find(rec.strike, name, rec.now.crc);
        if (k >= 0) {
            rec_drop(rec.strike, k);
            rec_add(rec.off, &rec.now);
            log_printf(OMK_LOG_ERROR, "start record: a second start stopped in %s: off from now on (a new version of its "
                       "file, a new core, or a start with the safe key held tries it again)", rec_what(&rec.now, n));
        } else {
            rec_add(rec.strike, &rec.now);
            log_printf(OMK_LOG_WARN, "start record: the last start stopped in %s: tried again (a second time turns it off)",
                       rec_what(&rec.now, n));
        }
    }
    rec_set(&rec.now, "", 0);
    rec.state = REC_IDLE;
    rec_write();
}

/* The start's first question, before the last run's profile and before any file: is the safe key held? Then the record is
 * judged. main.c asks first, before the profile's hooks go in (a step of the record too), extensions_load once more: the
 * key's first report may come between the two. Once seen it stays. 1 - safe mode */
int mod_start_safe(void)
{
    int seen = rec_safe;

    if (!rec_safe && drv_safe_held())
        rec_safe = 1;
    if (!rec_judged)
        rec_start();
    else if (rec_safe && !seen)
        rec_forget();
    return rec_safe;
}

/* The start record: name's step (its file's CRC; "*" and 0: core's event hooks; "*PROF" and 0: the last run's profile,
 * its hooks and the time until the first file's step) begins. 1 - it is off: skip it */
int mod_start_step(const char *name, u32 crc)
{
    if (rec_find(rec.off, name, crc) >= 0)
        return 1;
    if (rec.state == REC_STARTING && rec_is(&rec.now, name, crc))
        return 0;                           /* the same step still: no write */
    rec.state = REC_STARTING;
    rec_set(&rec.now, name, crc);
    power_step(rec_on);
    rec_write();
    return 0;
}

/* The camera runs with them all (main.c, after the whole load, past its "ready"): the strikes are forgotten */
void mod_start_done(void)
{
    u32 i;

    power_step(0);
    if (rec.state != REC_STARTING && !rec.strike[0].name[0])
        return;
    rec.state = REC_RUNNING;
    rec_set(&rec.now, "", 0);
    for (i = 0; i < REC_MAX; i++)
        rec_set(&rec.strike[i], "", 0);
    rec_write();
}

static void load_one(const char *key, int ext)
{
    char name[OMM_NAME + 1], file[OMM_NAME + 5], path[OMK_PATH_MAX];
    omk_mod *m;
    const char *why, *kind = ext ? "extension" : "module";
    void *fp;
    u32 limit = 0, i;
    int rc;
    u32 t0, kept;
#ifdef OMK_DEBUG
    u32 tl = omk_ms();
#endif

#ifdef OMK_EMU
    /* An emulator build's: a pause before each file, as long as a camera's card reads take - the emulator's take none, and
     * the camera's screens would first look at anything after the whole loading */
    if (cfg_int("debug", "emu_load_wait", 0) > 0)
        drv_sleep((u32)cfg_int("debug", "emu_load_wait", 0));
#endif
    if (omk_name83(name, key, 0)) {
        log_printf(OMK_LOG_WARN, "%s %s: name must be 1-8 of A-Z 0-9 _", kind, key);
        return;
    }
    if (core_name(name)) {                  /* before its file is read: nothing of it runs */
        log_printf(OMK_LOG_WARN, "%s %s: the name is core's (its folder, INI section or store) or its platform driver's, "
                   "not loaded", kind, name);
        return;
    }
    for (i = 0; i < nmods; i++)
        if (str_ieq(mods[i].name, name)) {
            if (mods[i].ext != ext)         /* one name space: an extension and a module of one name would share a
                                               section, a store and a folder */
                log_printf(OMK_LOG_WARN, "%s %s: the name is an %s's already, not loaded", kind, name,
                           ext ? "module" : "extension");
            return;
        }
    if (nmods == MOD_MAX || (ext && nexts == EXT_MAX)) {
        log_printf(OMK_LOG_WARN, "%s %s: more than %u %ss", kind, name, ext ? EXT_MAX : MOD_MAX, kind);
        return;
    }
    if (omk_name_ext(file, name, ext ? "OMX" : "OMM")) {
        log_printf(OMK_LOG_WARN, "%s %s: not an 8.3 name", kind, name);
        return;
    }
    omk_path(path, ext ? EXT_DIR : MOD_DIR, file);
    fp = drv_fopen(path, "r");
    if (!fp) {
        log_printf(OMK_LOG_WARN, "%s %s: no file %s\\%s", kind, name, ext ? EXT_DIR : MOD_DIR, file);
        return;
    }
    m = &mods[nmods];
    mem_set(m, 0, sizeof(*m));
    mem_copy(m->name, name, str_len(name) + 1);
    mem_copy(m->path, path, str_len(path) + 1);
    m->ext = ext;
    if (cfg_size(name, "memory", &limit) < 0)
        log_printf(OMK_LOG_WARN, "config: [%s] memory is not a size, no limit", name);
    m->owner = mem_owner(name, limit);
    if (m->owner < 0) {
        drv_fclose(fp);
        log_printf(OMK_LOG_ERROR, "%s %s: no memory owner slot", kind, name);
        return;
    }
    why = load_file(m, fp);
    drv_fclose(fp);
    if (why) {
        log_printf(OMK_LOG_ERROR, "%s %s: %s, not loaded", kind, name, why);
        mem_free(m->disk);
        m->disk = 0;
        mem_free_owner(m->owner, 0);           /* the image never ran: the cache has not seen it */
        return;
    }
    if (ext && (why = ext_declare(m)) != 0) {  /* its declared sites, before any of its code runs */
        log_printf(OMK_LOG_ERROR, "%s %s: %s, not loaded", kind, name, why);
        hook_undeclare(m->name);
        mem_free(m->disk);
        m->disk = 0;
        mem_free_owner(m->owner, 0);
        return;
    }
    nmods++;
    nexts += ext ? 1 : 0;
    m->state = MOD_LOADING;
#ifdef OMK_DEBUG
    m->load_ms = omk_ms() - tl;
#endif
    log_printf(OMK_LOG_INFO, "%s %s %u.%u: image %u, bss %u, resources %u, at %x", kind, name, m->version >> 16,
               m->version & 0xffff, m->image_size, m->bss, m->res_count, (u32)(uptr)m->exec);
    if (ext)                                /* out of OMKit's tree: third-party, with the level it was built for */
        log_printf(OMK_LOG_INFO, "extension %s: %s, extension API level %u of %s", name, m->ext_level & OMX_THIRD_PARTY ?
                   "third-party (built outside OMKit)" : "OMKit's own", m->ext_level & OMX_LEVEL_MASK, drv_name());
    log_checkpoint("%s %s: calling %s", kind, name, ext ? "ext_init" : "module_init");
    t0 = omk_ms();
    api_res_batch(1);
    rc = ext ? ext_call(m->exec + m->entry, omk_api_get(), m, omk_ext_get()) :
         module_call(m->exec + m->entry, omk_api_get(), m);
    api_res_batch(0);
#ifdef OMK_DEBUG
    m->init_ms = omk_ms() - t0;
#endif
    mem_free(m->disk);                      /* from now on res_read reads the module file */
    m->disk = 0;
    log_checkpoint("%s %s: %s returned %d in %u ms", kind, name, ext ? "ext_init" : "module_init", rc, omk_ms() - t0);
    (void)t0;                               /* a release build has no checkpoints */
    kept = ext ? hook_init_done(m->name) : 0;  /* claims it left uncommitted dropped; committed ones stay */
    if (rc) {
        m->state = MOD_FAILED;
        log_printf(OMK_LOG_ERROR, "%s %s: %s returned %d, unloaded", kind, name, ext ? "ext_init" : "module_init", rc);
        if (kept)                           /* a CPU may be inside them at any time: in until power-off, with the image and
                                               the memory their code uses (docs/extensions.md, the broker's rules) */
            log_printf(OMK_LOG_ERROR, "extension %s: %u committed claim%s stay in until power-off, with its memory; it "
                       "must commit as the last step of ext_init", name, kept, kept == 1 ? "" : "s");
        else if (ext)
            hook_undeclare(m->name);
        ev_drop_module(m);
        svc_drop_module(m);
        m->power_fn = 0;
        m->tick_fn = 0;
        prof_drop_module(m);
        look_drop_module(m);
        drv_draw_drop(m);
        drv_still_drop(m);
        grain_drop_module(m);               /* after the look: its entries are gone, then the grain chosen for them */
        isp_drop_module(m);
        if (m->store)
            store_close(m->store);
        m->store = 0;
        if (kept)
            return;                         /* nothing freed: its hooks run its code on its memory */
        mem_free_owner(m->owner, m->image);    /* the image stays allocated: the cache may hold its lines */
        m->image = m->exec = 0;
        m->dir = 0;
        m->res = 0;
        m->res_count = 0;
        m->strings = 0;
        m->nstrings = 0;
        return;
    }
    m->state = MOD_RUNNING;
}

/* The versions of the running modules, for the run's header in CORE.LOG (main.c, log_header): "modules: NAME 1.5, ...",
 * as many lines as they take */
static void log_versions(void)
{
    char line[120];
    u32 i, n = 0, k, v;
    const char *p;

    for (i = 0; i < nmods; i++) {
        if (mods[i].state != MOD_RUNNING)
            continue;
        if (n > sizeof(line) - 24) {        /* room for ", NAME 65535.65535" */
            line[n] = 0;
            log_printf(OMK_LOG_INFO, "modules: %s", line);
            n = 0;
        }
        if (n) {
            line[n++] = ',';
            line[n++] = ' ';
        }
        for (p = mods[i].name; *p; p++)
            line[n++] = *p;
        line[n++] = ' ';
        for (k = 0; k < 2; k++) {           /* major.minor */
            char digits[5];
            u32 m = 0;

            v = k ? mods[i].version & 0xffff : mods[i].version >> 16;
            do {
                digits[m++] = '0' + v % 10;
                v /= 10;
            } while (v);
            while (m)
                line[n++] = digits[--m];
            if (!k)
                line[n++] = '.';
        }
    }
    if (n) {
        line[n] = 0;
        log_printf(OMK_LOG_INFO, "modules: %s", line);
    }
}

static int ext_stopped(void)
{
    log_printf(OMK_LOG_INFO, "extensions: a power-off or a sleep began, the rest loads when the camera runs again");
    return 0;
}

/* [extensions]: NAME = on | off, line order is load order, OMKIT\EXT\NAME.OMX each (omk_ext.h). Once, from the first
 * modules_load, before any module. Core's whole site list is noted first (hook_core_sites: the sites of the services
 * whose hooks go in later, at their owners' module_init, too), so an extension's claims see every site core holds or
 * will hold, and its services and events exist before the modules look for them.
 * 1 - done. 0 - a power-off or a sleep began before a file (CLAIMS.TXT, an extension): the rest is not read, as in
 * modules_load, and the next call goes on from there */
static int extensions_load(void)
{
    static int done, begun;
    static u32 next;                        /* the first line of OMKIT.INI not looked at yet */
    const char *sec, *key, *val;
    u32 i, running = 0;
    int on;

    if (done)
        return 1;
    if (!begun) {
        if (!power_running())
            return ext_stopped();
        begun = 1;
        if (mod_start_safe()) {             /* before anything else: whatever stops the start, this key gets past it. Once
                                               a start: a load that goes on later does not come here */
            log_printf(OMK_LOG_WARN, "safe mode (the platform's safe key held at start): no extension or module loads");
            prof_unboot();                  /* the key reported only after main.c asked: what went in then goes back */
            done = 1;
            return 1;
        }
        hook_core_sites();
        drv_offers();                       /* the platform's events and core's services for it, before anyone looks */
        foreign_claims();
    }
    if (!cfg_bool("modules", "enabled", 1)) {  /* OMKit's own switch: no extension either */
        log_printf(OMK_LOG_INFO, "extensions: none loaded ([modules] enabled = off)");
        done = 1;
        return 1;
    }
    for (i = next; i < cfg_count(); i++) {
        cfg_entry(i, &sec, &key, &val);
        if (!str_ieq(sec, "extensions"))
            continue;
        if (!power_running()) {
            next = i;
            return ext_stopped();
        }
        on = cfg_bool("extensions", key, -1);
        if (on < 0) {
            if (cfg_str("extensions", key, 0) == val)
                log_printf(OMK_LOG_WARN, "config: [extensions] %s = %s, expected on or off", key, val);
            continue;
        }
        if (on)
            load_one(key, 1);
    }
    done = 1;
    if (!nexts)
        return 1;
    for (i = 0; i < nmods; i++)
        running += mods[i].ext && mods[i].state == MOD_RUNNING;
    log_printf(OMK_LOG_INFO, "extensions: %u running, %u failed", running, nexts - running);
    hook_census();
    return 1;
}

/* First the extensions (extensions_load), then [modules]: enabled = off disables everything; NAME = on | off, line order is load order, on a repeat the last value wins.
 * 1 - done. 0 - a power-off or a sleep began between two modules: the rest is not read (a module takes up to seconds of
 * card reads and of its module_init, and the card-off gate waits for the core task one second at most); the caller
 * calls again when the camera runs, and the loading goes on from the next line. The modules already started are
 * running and get the power events; the event hooks go in only when all are loaded */
int modules_load(void)
{
    static u32 next;                        /* the first line of OMKIT.INI not looked at yet */
    const char *sec, *key, *val;
    u32 i, loaded = 0, failed = 0;
    int on;

    if (!extensions_load())
        return 0;
    log_checkpoint(next ? "modules: loading the rest" : "modules: loading");
    if (!cfg_bool("modules", "enabled", 1)) {
        log_printf(OMK_LOG_INFO, "modules: disabled in OMKIT.INI");
        prof_loaded();
        ev_activate();
        return 1;
    }
    if (rec_safe) {
        log_printf(OMK_LOG_WARN, "modules: none loaded this start (safe mode)");
        ev_activate();
        return 1;
    }
    for (i = next; i < cfg_count(); i++) {
        if (!power_running()) {
            next = i;
            log_printf(OMK_LOG_INFO, "modules: a power-off or a sleep began, the rest loads when the camera runs again");
            return 0;
        }
        cfg_entry(i, &sec, &key, &val);
        if (!str_ieq(sec, "modules") || str_ieq(key, "enabled"))
            continue;
        on = cfg_bool("modules", key, -1);
        if (on < 0) {
            if (cfg_str("modules", key, 0) == val)
                log_printf(OMK_LOG_WARN, "config: [modules] %s = %s, expected on or off", key, val);
            continue;
        }
        if (on) {
            load_one(key, 0);
            boot_poll();
        }
    }
    for (i = 0; i < nmods; i++) {
        if (mods[i].ext)
            continue;
        if (mods[i].state == MOD_RUNNING)
            loaded++;
        else
            failed++;
    }
    log_printf(OMK_LOG_INFO, "modules: %u running, %u failed", loaded, failed);
    log_versions();
    svc_log();
    prof_loaded();                          /* the last run's profile without an owner: the camera's own */
    log_checkpoint("modules: activating event hooks");
    ev_activate();
    log_checkpoint("modules: event hooks active");
    return 1;
}

#ifdef OMK_DEBUG
static u32 put_text(char *buf, u32 at, u32 cap, const char *s)
{
    while (*s && at + 1 < cap)
        buf[at++] = *s++;
    return at;
}

static u32 put_dec(char *buf, u32 at, u32 cap, u32 v)
{
    char tmp[11];
    u32 n = 0;

    do {
        tmp[n++] = '0' + v % 10;
        v /= 10;
    } while (v);
    while (n && at + 1 < cap)
        buf[at++] = tmp[--n];
    return at;
}

void modules_boot_times(char *buf, u32 cap)
{
    u32 i, at = 0;

    if (!cap)
        return;
    for (i = 0; i < nmods; i++) {
        if (i)
            at = put_text(buf, at, cap, ", ");
        at = put_text(buf, at, cap, mods[i].name);
        at = put_text(buf, at, cap, " ");
        at = put_dec(buf, at, cap, mods[i].load_ms);
        at = put_text(buf, at, cap, "+");
        at = put_dec(buf, at, cap, mods[i].init_ms);
    }
    buf[at] = 0;
}
#endif

int module_every(omk_mod *m, u32 ms, void (*fn)(void *ctx), void *ctx)
{
    if (!m || (ms && !fn))
        return -1;
    m->tick_fn = ms ? fn : 0;
    m->tick_ctx = ctx;
    m->tick_ms = ms;
    m->tick_at = omk_ms();
    return 0;
}

#define TICK_SLOW_MS 100                    /* a periodic call slower than this gets a warning */

/* The core loop, while the camera runs: each module's periodic call when it is due */
void modules_tick(u32 now)
{
    u32 i, t0, ms;
    omk_mod *m;

    for (i = 0; i < nmods; i++) {
        m = &mods[i];
        if (m->state != MOD_RUNNING || !m->tick_fn || now - m->tick_at < m->tick_ms)
            continue;
        m->tick_at = now;
        t0 = drv_ticks();
        m->tick_fn(m->tick_ctx);
        ms = drv_ticks_since(t0) / 1000;
        if (ms > TICK_SLOW_MS)
            log_printf(OMK_LOG_WARN, "%s: the periodic call took %u ms", m->name, ms);
    }
}

#define POWER_SLOW_MS 50                    /* a handler slower than this gets a warning */

static const char *const power_names[] = {"?", "power-off", "resume", "sleep", "wake"};

void modules_power(u32 event)
{
    u32 k, i, t0, ms;
    int back = event == OMK_POWER_OFF || event == OMK_POWER_SLEEP;
    omk_mod *m;

    for (k = 0; k < nmods; k++) {
        i = back ? nmods - 1 - k : k;
        m = &mods[i];
        if (m->state != MOD_RUNNING || !m->power_fn)
            continue;
        t0 = drv_ticks();
        m->power_fn(event, m->power_ctx);
        ms = drv_ticks_since(t0) / 1000;
        log_printf(ms > POWER_SLOW_MS ? OMK_LOG_WARN : OMK_LOG_DEBUG, "power: %s %s took %u ms%s", m->name,
                   event < sizeof(power_names) / sizeof(power_names[0]) ? power_names[event] : "?", ms,
                   ms > POWER_SLOW_MS ? ", too slow" : "");
    }
}
