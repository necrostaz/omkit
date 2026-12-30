/* Minimal OM-5 Mk1 (E144) driver, firmware 1.2.
 * Brings up core, config, log, persistent store, memory arena, module loader (HELLO.OMM), and safe power hooks.
 * Imaging, UI editors, DSP, grain, Live ND, PTP import and extensions are stubbed in stubs.c for this phase. */
#include "omk_drv.h"
#include "omk_ev.h"
#include "omk_hook.h"
#include "omk_om5m1.h"
#include "omk_power.h"
#include "omk_log.h"
#include "omk_svc.h"
#include "setlist.h"
#include "regions.h"

#define CRASH_BASE 0x62a87000u
#define CRASH_STEP 0x40u
#define BOOT_COUNT 0xa20c69dc
#define BOOT_EVENTS 0xa20c69e0
#define BOOT_EVENT_SIZE 24
#define BOOT_NAME_LEN 20
#define UNCACHED DRV_UNCACHED

/* Verified silent Resource Record 0 free gap: 0xa36638ce..0xa3791000 (1,234,738 B).
 * Loader reads CORE.BIN into 0xa3670000 (cached 0x63670000); core.ld ceiling 0x636e0000.
 * Arena runs from max(align4k(__image_end + UNCACHED), ARENA_LO) to ARENA_HI - ARENA_TAIL. */
#define ARENA_LO 0xa3690000
#define ARENA_HI 0xa3780000
#ifdef OMK_DEBUG
#define ARENA_TAIL 0x20900                  /* keeps ptp.c drv_keep_area (0xa375ff00..0xa377ff80) and tail crumbs out of the arena */
#else
#define ARENA_TAIL 0x800
#endif
#define GUARD_LO 0x60000200                 /* DbgSup protected range (identical to om5m2) */
#define GUARD_HI 0x60cbe800
#define JMP_D32 0xdc
#define JMP_LEN 5
#define ICACHE_LINE 16
#define DCACHE_LINE 16
/* Section 7 data (LZ4-loaded, outside the DbgSup range), read through the cached view: 256 KiB evicts the 8 KiB data
 * cache. NOT the main image at 0x60021020: the reset head's preload sources lie there (e.g. 0x6002f020 is copied to
 * 0x619e1fe0 at boot) and a read of a preload source is a strict-mode init-read (om-emu src/lab/strict.mjs): on the
 * camera the source need not hold the copied bytes. The value read here is discarded (sum), only the eviction matters. */
#define EVICT_FROM 0x61100000
#define EVICT_SIZE 0x40000

/* Exact 8-byte prologues verified against analysis/om5_1200/main.expanded.bin (E144 v1.2). */
static const struct {
    u32 addr;
    u8 bytes[8];
} fingerprint[] = {
    {0x606ab541, {0x00, 0xcd, 0xb1, 0x13, 0xf0, 0x2c, 0xdf, 0x00}},   /* fopen */
    {0x606ab6d0, {0x47, 0x04, 0x87, 0x82, 0x93, 0xdd, 0x84, 0xea}},   /* fread */
    {0x606ab5c6, {0x47, 0x04, 0x87, 0x82, 0x93, 0xdd, 0x8e, 0xeb}},   /* fwrite */
    {0x606ab54a, {0x93, 0xdd, 0x0e, 0xec, 0x00, 0x00, 0x00, 0x08}},   /* fclose */
    {0x606ab654, {0x93, 0xdd, 0x04, 0xeb, 0x00, 0x00, 0x00, 0x08}},   /* fflush */
    {0x606ab7c8, {0x87, 0x82, 0x93, 0xdd, 0x8e, 0xe9, 0x00, 0x00}},   /* fseek */
    {0x606ab75e, {0x93, 0xdd, 0xfa, 0xe9, 0x00, 0x00, 0x00, 0x08}},   /* ftell */
    {0x606ab906, {0x93, 0xdd, 0x52, 0xe8, 0x00, 0x00, 0x00, 0x08}},   /* remove */
    {0x606ab9a1, {0x93, 0x82, 0xdd, 0xb6, 0xe7, 0x00, 0x00, 0x00}},   /* mkdir */
    {0x606ac7db, {0x3d, 0x51, 0xcd, 0xa4, 0xf5, 0xf0, 0x24, 0xa0}},   /* exists */
    {0x60051a2b, {0x08, 0xdd, 0xcb, 0xf9, 0xfd, 0xff, 0xb0, 0x10}},   /* dly_tsk_wrap */
    {0x602f17a0, {0x1c, 0xcd, 0x08, 0x00, 0xe0, 0x14, 0xdf, 0x00}},   /* setting_read */
    {0x602cfe39, {0x1c, 0xcd, 0xd6, 0x12, 0xe0, 0x10, 0xdf, 0x00}},   /* setting_write */
    {0x602d004a, {0x1c, 0xcd, 0x44, 0x10, 0xf0, 0x14, 0xdf, 0x00}},   /* setting_get */
    {0x6006d884, {0xfc, 0xa5, 0xfc, 0x06, 0xf0, 0x8f, 0x82, 0xfc}},   /* drv_lock */
    {0x6006d8cd, {0x82, 0xfc, 0xa4, 0x40, 0x00, 0xf0, 0x8f, 0xa0}},   /* drv_unlock */
    {0x60023818, {0xfa, 0xc8, 0x80, 0x00, 0xc5, 0x05, 0x00, 0xca}},   /* scheap_malloc */
    {0x6002384a, {0xf1, 0xd0, 0xfc, 0xc8, 0x80, 0xe3, 0xa8, 0xa1}},   /* scheap_free */
    {0x6011126e, {0xdd, 0x3e, 0x0a, 0xf6, 0xff, 0xa0, 0x14, 0xdf}},   /* drv_date */
    {0x608441c0, {0x46, 0x04, 0x83, 0x3c, 0x20, 0x0c, 0x43, 0x08}},   /* dcache_wbinv */
    {0x60051ace, {0x93, 0xf1, 0xe6, 0x82, 0xfc, 0xac, 0xe4, 0x1f}},   /* acre_Event1 */
    {0x60051143, {0x5b, 0x38, 0x93, 0x96, 0x86, 0x42, 0x1c, 0x00}},   /* OlyEvWt */
    {0x60051078, {0x86, 0x83, 0x9a, 0x00, 0xcd, 0xba, 0x28, 0xc0}},   /* OlyEvSt */
    {0x6005123a, {0x86, 0x83, 0x9a, 0x00, 0xcd, 0xf8, 0x26, 0xc0}},   /* OlyEvCl */
    {0x602d9f26, {0xf8, 0xfe, 0xfc, 0x80, 0x6f, 0xdd, 0x64, 0x71}},   /* f_mode_changed (setting 111 rebuild) */
#ifdef OMK_DEBUG
    {0x60023796, {0xfa, 0xc8, 0x80, 0x00, 0xc5, 0x05, 0x00, 0xca}},   /* scheap_alloc */
    {0x6089d9ab, {0xfc, 0xa0, 0xe4, 0x38, 0xe4, 0x61, 0xb0, 0x00}},   /* CameraCommon */
    {0x608588ed, {0x92, 0xfc, 0xce, 0xd8, 0xd5, 0xb4, 0x60, 0x6a}},   /* HFW job constructor */
    {0x608584d4, {0xfc, 0xa0, 0x0c, 0x18, 0xe4, 0x61, 0xb0, 0x00}},   /* HFW callback executor */
    {0x60858597, {0x82, 0x43, 0x04, 0x97, 0xbf, 0x00, 0xc9, 0x05}},   /* HFW job post */
    {0x60058ab4, {0xfc, 0x81, 0xb0, 0x00, 0xf0, 0x8f, 0x80, 0x01}},   /* reset on request */
    {0x60327246, {0x83, 0x86, 0xfc, 0xcc, 0x02, 0x00, 0x0d, 0x00}},   /* key API 0xD0002 */
    {0x60046568, {0x08, 0x1d, 0xf1, 0xe4, 0x89, 0xcd, 0x08, 0x00}},   /* app event */
    {0x60130494, {0x83, 0x00, 0x08, 0xfc, 0xa0, 0xf4, 0x14, 0x69}},   /* dial_slot */
    {0x60130407, {0x87, 0xcd, 0x8c, 0x00, 0xc0, 0x08, 0xf8, 0x92}},   /* dial_step */
#endif
};

extern u32 __image_end[];

const char *drv_platform(void)
{
    return "om5m1";
}

u32 drv_ext_level(void)
{
    return OM5M1_EXT_LEVEL;
}

const char *drv_name(void)
{
    return "om5m1 fw1200";
}

/* Firmware memory the broker may read and change */
#define FW_LO 0x60000200u
#define FW_HI 0x64100000u

static u32 cached(u32 addr)
{
    return addr >= FW_LO + UNCACHED && addr < FW_HI + UNCACHED ? addr - UNCACHED : addr;
}

/* Camera settings saved to flash: keys 34260, 35684, 35668 (0x602f1749..0x602f1780),
 * working cells size 1893 u32 (0x602f1c98..0x602f1cc4). */
#define SAVED_HANDLES 0x620e59c8u
#define SAVED_WORDS_MAX 0x10000u
#define SAVED_WC_WORDS 1893u
#define SAVED_RAM_LO 0x62000000u
#define SAVED_RAM_HI 0x64100000u

int drv_saved_cells(u32 addr, u32 len)
{
    u32 i, a = cached(addr), h, words;

    for (i = 0; i < 3; i++) {
        h = cached(*(volatile const u32 *)(SAVED_HANDLES + 4 * i + UNCACHED));
        words = i == 2 ? SAVED_WC_WORDS : SAVED_WORDS_MAX;
        if (h < SAVED_RAM_LO || h + 4 * words > SAVED_RAM_HI || (h & 3))
            return 1;
        if (a < h + 4 * words && a + len > h)
            return 1;
    }
    return 0;
}

const char *drv_root(void)
{
    return "C:\\OMKIT\\";
}

char drv_sep(void)
{
    return '\\';
}

void *drv_exec_addr(void *p)
{
    u32 a = (u32)p;

    return (void *)(a >= 0xa0000000 && a < 0xc0000000 ? a - UNCACHED : a);
}

void drv_code_sync(void *exec, u32 size)
{
    (void)exec;
    (void)size;
}

int drv_check(void)
{
    u32 i, k;

    for (i = 0; i < sizeof(fingerprint) / sizeof(fingerprint[0]); i++)
        for (k = 0; k < sizeof(fingerprint[0].bytes); k++)
            if (((const volatile u8 *)fingerprint[i].addr)[k] != fingerprint[i].bytes[k])
                return 1;
    return 0;
}

int drv_mem_region(u32 i, drv_mem_area *a)
{
    u32 lo = ((u32)(uptr)__image_end + UNCACHED + 0xfff) & ~0xfffu;

    if (i == 0) {
        if (lo < ARENA_LO)
            lo = ARENA_LO;
        a->base = (void *)lo;
        a->size = ARENA_HI - ARENA_TAIL - lo;
        a->attr = DRV_MEM_ANY | DRV_MEM_ENGINE;
        a->name = "arena";
        return 1;
    }
    if (i == 1 && W1_ON) {
        a->base = (void *)W1_LO;
        a->size = W1_HI - W1_LO;
        a->attr = DRV_MEM_SPARE | DRV_MEM_ENGINE;
        a->name = "W1";
        return 1;
    }
    return 0;
}

#ifdef OMK_DEBUG
int drv_probe_window(u32 i, u8 **lo, u8 **hi)
{
    if (i)
        return 0;
    *lo = (u8 *)W1_LO;
    *hi = (u8 *)W1_HI;
    return 1;
}
#endif

void drv_mem_use(u32 i, int on)
{
    (void)i;
    (void)on;
}

int drv_hook_jump(u32 site, const u8 *before, void *target)
{
    volatile u8 *p = (volatile u8 *)(site + UNCACHED);
    u32 rel = (u32)target - site, st;
    int k;

    if (site / ICACHE_LINE != (site + JMP_LEN - 1) / ICACHE_LINE)
        return 2;
    st = drv_lock();
    for (k = 0; k < JMP_LEN; k++)
        if (p[k] != before[k]) {
            drv_unlock(st);
            return 1;
        }
    for (k = 1; k < JMP_LEN; k++)
        p[k] = rel >> ((k - 1) * 8);
    p[0] = JMP_D32;
    drv_unlock(st);
    return 0;
}

int drv_code_jump(u32 site, const u8 *before, void *target)
{
    int rc = drv_hook_jump(site, before, target);

    if (!rc)
        hook_note("core", site, JMP_LEN);
    return rc;
}

static int fw_range(u32 addr, u32 len)
{
    return addr >= FW_LO && addr + len <= FW_HI && addr + len >= addr;
}

/* OMKit's own memory inside that range, in the cached alias: core image, stack, and arena. */
#define OWN_LO 0x63670000u
#define OWN_HI (ARENA_HI - UNCACHED)

static int own_mem(u32 addr, u32 len)
{
    return addr < OWN_HI && addr + len > OWN_LO;
}

int drv_code_may(u32 kind, u32 addr, u32 len)
{
    if (kind == DRV_OP_JUMP && (len < JMP_LEN || addr / ICACHE_LINE != (addr + JMP_LEN - 1) / ICACHE_LINE))
        return 2;
    if (kind == DRV_OP_WORD && ((addr & 3) || len != 4))
        return 2;
    if (kind == DRV_OP_REGION && ((addr & 3) || !len))
        return 2;
    if (!fw_range(addr, len) || own_mem(addr, len))
        return 3;
    return 0;
}

int drv_code_read(u32 addr, u8 *out, u32 len)
{
    u32 k;

    if (!fw_range(addr, len))
        return -1;
    for (k = 0; k < len; k++)
        out[k] = *(const volatile u8 *)(addr + k + UNCACHED);
    return 0;
}

int drv_dcache_wbinv_fw(u32 addr, u32 len);  /* thunks.s */

static int in_guard(u32 addr)
{
    return addr >= GUARD_LO && addr < GUARD_HI;
}

static void word_put(u32 addr, u32 value)
{
    if (!in_guard(addr))
        drv_dcache_wbinv_fw(addr & ~15u, 16);
    *(volatile u32 *)(addr + UNCACHED) = value;
    if (!in_guard(addr))
        drv_dcache_wbinv_fw(addr & ~15u, 16);
}

int drv_code_word(u32 addr, u32 stock, u32 value)
{
    volatile u32 *u = (volatile u32 *)(addr + UNCACHED);
    u32 st;

    if (drv_code_may(DRV_OP_WORD, addr, 4))
        return 2;
    st = drv_lock();
    if (*u != stock) {
        drv_unlock(st);
        return 1;
    }
    word_put(addr, value);
    drv_unlock(st);
    if (in_guard(addr))
        drv_dcache_evict();
    return *u == value ? 0 : 1;
}

static int op_stock(const drv_code_op *o)
{
    volatile const u8 *p = (volatile const u8 *)(o->addr + UNCACHED);
    u32 k;

    for (k = 0; k < o->len; k++)
        if (p[k] != o->stock[k])
            return 0;
    return 1;
}

int drv_code_commit(const drv_code_op *ops, u32 n, u32 *bad)
{
    u32 i, k, st, evict = 0;

    for (i = 0; i < n; i++)
        if (drv_code_may(ops[i].kind, ops[i].addr, ops[i].len)) {
            *bad = i;
            return 1;
        }
    st = drv_lock();
    for (i = 0; i < n; i++)
        if (!op_stock(&ops[i])) {
            drv_unlock(st);
            *bad = i;
            return 1;
        }
    for (i = 0; i < n; i++)
        if (ops[i].kind == DRV_OP_WORD) {
            word_put(ops[i].addr, ops[i].value);
            evict |= in_guard(ops[i].addr);
        }
    for (i = 0; i < n; i++)
        if (ops[i].kind == DRV_OP_JUMP) {
            volatile u8 *p = (volatile u8 *)(ops[i].addr + UNCACHED);
            u32 rel = ops[i].value - ops[i].addr;

            for (k = 1; k < JMP_LEN; k++)
                p[k] = rel >> ((k - 1) * 8);
            p[0] = JMP_D32;
        }
    drv_unlock(st);
    if (evict)
        drv_dcache_evict();
    for (i = 0; i < n; i++) {
        volatile const u8 *p = (volatile const u8 *)(ops[i].addr + UNCACHED);

        if (ops[i].kind == DRV_OP_WORD ? *(volatile const u32 *)p != ops[i].value : p[0] != JMP_D32) {
            *bad = i;
            return 2;
        }
    }
    return 0;
}

void drv_dcache_evict(void)
{
    volatile const u32 *p = (volatile const u32 *)EVICT_FROM;
    u32 i, sum = 0;

    for (i = 0; i < EVICT_SIZE / 4; i += DCACHE_LINE / 4)
        sum += p[i];
    (void)sum;
}

#define FWHEAP_ISSUED 0xa268e9ac
#define FWHEAP_FREED  0xa268e9bc
#define FWHEAP_CLASSES 3

int drv_fwheap_class(u32 i, u32 *block, u32 *total, u32 *free)
{
    static const u32 blocks[FWHEAP_CLASSES] = {128, 2048, 16384}, totals[FWHEAP_CLASSES] = {178, 21, 43};

    if (i >= FWHEAP_CLASSES)
        return 0;
    *block = blocks[i];
    *total = totals[i];
    *free = totals[i] - ((const volatile u32 *)FWHEAP_ISSUED)[i] + ((const volatile u32 *)FWHEAP_FREED)[i];
    return 1;
}

int drv_boot_event(u32 i, char *name, u32 *time)
{
    const volatile u8 *e = (const volatile u8 *)(BOOT_EVENTS + i * BOOT_EVENT_SIZE);
    u32 k, cnt = *(const volatile u16 *)BOOT_COUNT;

    if (cnt > 196 || i >= cnt)
        return 0;
    for (k = 0; k < BOOT_NAME_LEN; k++)
        name[k] = e[k];
    name[BOOT_NAME_LEN] = 0;
    *time = *(const volatile u32 *)(e + BOOT_NAME_LEN);
    return 1;
}

/* Event hooks. */
typedef struct {
    u32 d0, d1, a0, a1, arg4, result;
} hook_regs;

void drv_tramp_pm(void);
void drv_tramp_s1(void);
u32 drv_orig_pm(hook_regs *r);

#define PM_REJECTED 0x100

static const struct {
    u32 event, site, phases;
    u8 before[JMP_LEN];
    void (*tramp)(void);
} hooks[] = {
    /* default setting availability checker 0x602d7481 (fast-path filters id 111, kind 0) */
    {OMK_EV_PICTMODE_CHECK, 0x602d7481, OMK_PH_NOTIFY_BEFORE | OMK_PH_REPLACE | OMK_PH_FILTER_AFTER | OMK_PH_NOTIFY_AFTER,
     {0xfc, 0xaa, 0x4c, 0x7e, 0x0d}, drv_tramp_pm},
    /* API 0x80001 @ 0x6031f7c1 (mov 0x80001,a0, 6 bytes, inside 0x6031f7c0..0x6031f7cf) */
    {OMK_EV_S1_API, 0x6031f7c1, OMK_PH_NOTIFY_BEFORE, {0xfc, 0xdc, 0x01, 0x00, 0x08}, drv_tramp_s1},
};

#define NHOOKS (sizeof(hooks) / sizeof(hooks[0]))

int drv_ev_supported(u32 event, u32 *phases)
{
    u32 i;

    for (i = 0; i < NHOOKS; i++)
        if (hooks[i].event == event) {
            *phases = hooks[i].phases;
            return 1;
        }
    return 0;
}

int drv_ev_install(u32 event)
{
    u32 i;

    for (i = 0; i < NHOOKS; i++)
        if (hooks[i].event == event)
            return drv_code_jump(hooks[i].site, hooks[i].before, (void *)hooks[i].tramp);
    return 3;
}

static u32 other_cpu_slot[16] __attribute__((aligned(64), section(".data.cpu_shared")));

static volatile u32 *other_cpu_calls(void)
{
    return (volatile u32 *)((u32)other_cpu_slot + UNCACHED);
}

static void pm_orig(void *data, void *ctx)
{
    hook_regs *r = ctx;
    omk_ev_pictmode_check *d = data;

    r->result = drv_orig_pm(r);
    d->allowed = (r->result & 0xffff) == 0;
}

void drv_hook_pm(hook_regs *r)
{
    omk_ev_pictmode_check d;

    if (drv_cpu() != 0) {
        other_cpu_calls()[OMK_EV_PICTMODE_CHECK]++;
        r->result = drv_orig_pm(r);
        return;
    }
    d.mode = r->a0 & 0xffff;
    d.allowed = 1;
    if (!ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, pm_orig, r) || d.allowed != ((r->result & 0xffff) == 0))
        r->result = d.allowed ? 0 : PM_REJECTED;
}

static void s1_orig(void *data, void *ctx)
{
    (void)data;
    (void)ctx;
}

void drv_hook_s1(void)
{
    if (drv_cpu() != 0) {
        other_cpu_calls()[OMK_EV_S1_API]++;
        return;
    }
    ev_dispatch(OMK_EV_S1_API, 0, s1_orig, 0);
}

/* Power hooks: all 5 verified single-icache-line sites. */
void drv_tramp_off(void);
void drv_tramp_card(void);
void drv_tramp_sleep(void);
void drv_tramp_gate(void);
void drv_tramp_wake(void);

static const struct {
    const char *name;
    u32 site;
    u8 before[JMP_LEN];
    void (*tramp)(void);
} power_hooks[] = {
    {"power-off",  0x6089dfb2, {0x97, 0x43, 0x18, 0xf1, 0xe6}, drv_tramp_off},
    {"card off",   0x601b1ba7, {0xfc, 0xdc, 0xe1, 0xdf, 0x20}, drv_tramp_card},
    {"sleep",      0x6089e0a2, {0xfc, 0xcc, 0x03, 0x01, 0x01}, drv_tramp_sleep},
    {"sleep gate", 0x60321d67, {0x82, 0xfc, 0xcc, 0x01, 0x00}, drv_tramp_gate},
    {"wake",       0x60897e7b, {0x00, 0x42, 0x14, 0x8f, 0x23}, drv_tramp_wake},
};

int drv_power_install(u32 i, const char **name)
{
    if (i >= sizeof(power_hooks) / sizeof(power_hooks[0]))
        return -1;
    *name = power_hooks[i].name;
    return drv_code_jump(power_hooks[i].site, power_hooks[i].before, (void *)power_hooks[i].tramp);
}

void drv_hook_power(u32 kind, u32 arg)
{
    if (drv_cpu() == 0)
        power_hook(kind, arg);
}

const char *drv_power_reason(u32 reason)
{
    switch (reason) {
    case 0: return "card unmount";
    case 1: return "power lever";
    case 4: return "deep sleep";
    case 5: return "battery";
    case 10: return "quick sleep";
    case 11: return "reboot";
    }
    return 0;
}

#define LEVER_OFF_FLAG 0x61e4158c

int drv_power_pending(void)
{
    return *(const volatile u32 *)LEVER_OFF_FLAG == 1;
}

static int ram_ptr(u32 p)
{
    return p >= 0x60000000 && p < 0x64000000 && !(p & 3);
}

/* CamApp application state pointer chain (E144 v1.2):
 * *(u32 *)0x61e48de0 -> +0xcc -> +0x6c -> +172 (verified live in om-emu across idle/menu/play/power-off). */
static u32 app_state(void)
{
    u32 p = *(const volatile u32 *)0x61e48de0;

    if (!ram_ptr(p))
        return 0xffffffff;
    p = *(const volatile u32 *)(p + 0xcc);
    if (!ram_ptr(p))
        return 0xffffffff;
    p = *(const volatile u32 *)(p + 0x6c);
    if (!ram_ptr(p))
        return 0xffffffff;
    return *(const volatile u32 *)(p + 172);
}

#define APP_HALF_PRESS 0x5101
#define APP_TRANSITION 0x0002
#define APP_DOWN 0x200c
#define APP_OFF 0x2001
#define APP_SLEEP 0x2002

int drv_ui_state(u32 *app, u32 *keys)
{
    u32 a = app_state();

    if (a == 0xffffffff)
        return -1;
    if (app)
        *app = a;
    if (keys)
        *keys = *(const volatile u8 *)0xa26917c8;
    return a == APP_HALF_PRESS ? DRV_UI_HALF :
           a == APP_TRANSITION ? DRV_UI_TRANSIENT : a == APP_DOWN || a == APP_OFF || a == APP_SLEEP ? DRV_UI_DOWN : 0;
}

#define KEY_INFO 0x1205
int drv_key_up(u32 key);

int drv_safe_held(void)
{
    return drv_key_up(KEY_INFO) == 0;
}

u32 drv_file_id(void *fp)
{
    const volatile u16 *f = (const volatile u16 *)fp;

    if (!fp || f[0] != 1)
        return 0;
    return 0x10000u | f[296 / 2];
}

int drv_card_mounted(void)
{
    return *(const volatile u16 *)0xa25f3f74 == 1;
}

int drv_card_busy(void)
{
    return *(const volatile u32 *)0x61e414e4 == 1 || *(const volatile u32 *)0x61e414e8 != 0;
}

int drv_ev_create(const char *name);
int drv_ev_wait(int id, u32 ms);
int drv_ev_set(int id);
int drv_ev_clear(int id);

#define WAIT_QUICK_US 2000
#define WAIT_FAIL_MAX 50
#define WAIT_SPIN_US 1000000
#define WAIT_SPIN_MAX 500

static int core_flag;
static u32 quick_fails, quick_wakes, wakes_t0;

int drv_wait_init(int on)
{
    if (!on || core_flag)
        return core_flag;
    core_flag = drv_ev_create("OMK_CORE");
    if (core_flag <= 0)
        core_flag = -1;
    return core_flag;
}

int drv_wait(u32 ms)
{
    u32 t0;
    int rc;

    if (core_flag <= 0) {
        drv_sleep(ms);
        return 0;
    }
    t0 = drv_ticks();
    rc = drv_ev_wait(core_flag, ms);
    drv_ev_clear(core_flag);
    if (drv_ticks_since(t0) >= WAIT_QUICK_US || ms < 10) {
        quick_fails = 0;
    } else if (rc) {
        if (++quick_fails >= WAIT_FAIL_MAX) {
            core_flag = -1;
            return 0;
        }
    } else {
        quick_fails = 0;
        if (!quick_wakes || drv_ticks_since(wakes_t0) >= WAIT_SPIN_US) {
            quick_wakes = 0;
            wakes_t0 = t0;
        }
        if (++quick_wakes > WAIT_SPIN_MAX) {
            core_flag = -1;
            return 0;
        }
    }
    return rc == 0;
}

void drv_wake(void)
{
    if (core_flag > 0 && drv_cpu() == 0)
        drv_ev_set(core_flag);
}

int drv_wait_state(void)
{
    return core_flag;
}

/* om5m1.settings (omk_om5m1.h): the settings of setlist.h only, written through f_setting_write and read through
 * f_setting_get */
u32 drv_setting_get(u32 id);                /* thunks.s */

static int st_write(omk_mod *m, const u16 *ids, const s16 *values, u32 n)
{
    u32 i;

    if (drv_cpu() != 0)
        return -3;
    if (!m || sl_cells_ok(ids, values, n))
        return -1;
    for (i = 0; i < n; i++)
        drv_setting_write(ids[i], (u32)(s32)values[i]);
    return 0;
}

static int st_read(const u16 *ids, s16 *values, u32 n)
{
    u32 i;

    if (!ids || !values || !n || n > SL_WRITE_MAX)
        return -1;
    for (i = 0; i < n; i++)
        if (!sl_cell_known(ids[i]))
            return -1;
    while (n--)
        *values++ = (s16)drv_setting_get(*ids++);
    return 0;
}

static const om5m1_settings settings_svc = {OM5M1_SETTINGS_VERSION, sizeof(om5m1_settings), st_write, st_read};

u32 drv_ev_ui_write_id, drv_ev_ui_after_write_id, drv_ev_ui_read_id;

void drv_offers(void)
{
    if (ev_declare_drv(OM5M1_EV_UI_WRITE, OMK_PH_NOTIFY_AFTER, sizeof(om5m1_ui_write), &drv_ev_ui_write_id) ||
        ev_declare_drv(OM5M1_EV_UI_AFTER_WRITE, OMK_PH_NOTIFY_AFTER, 0, &drv_ev_ui_after_write_id) ||
        ev_declare_drv(OM5M1_EV_UI_READ, OMK_PH_NOTIFY_AFTER, sizeof(om5m1_ui_read), &drv_ev_ui_read_id))
        log_printf(OMK_LOG_ERROR, "events: the platform's events not declared");
    if (svc_offer_core(OM5M1_SETTINGS_SVC, OM5M1_SETTINGS_VERSION, &settings_svc, sizeof(settings_svc)))
        log_printf(OMK_LOG_ERROR, "services: the platform's services not offered");
}

#ifdef OMK_DEBUG
int drv_dcache_inv_fw(u32 addr, u32 len);
void drv_fw_reset(u32 cause);

int drv_ui_probe(u32 *app, u32 *keys)
{
    return drv_ui_state(app, keys);
}

int drv_dcache_inv(u32 addr, u32 len)
{
    if (!len || addr < GUARD_LO || addr + len < addr || addr + len > GUARD_HI)
        return -1;
    drv_dcache_inv_fw(addr, len);
    return 0;
}

void drv_reset(u32 cause)
{
    drv_fw_reset(cause);
    for (;;)
        drv_sleep(1000);
}

u32 drv_ev_other_cpu(u32 event)
{
    return event < 16 ? other_cpu_calls()[event] : 0;
}

#define PROBE_CRUMB 0xa377fff0u

volatile u32 *drv_probe_crumb(void)
{
    return (volatile u32 *)PROBE_CRUMB;
}

#define VSC0 0x9c000000u
#define VSC_RSZ_OSD3 0x178u

static u32 vsc(u32 off)
{
    return ((const volatile u32 *)VSC0)[off / 4];
}

u32 drv_gui_state(void);

u32 drv_power_probe(u32 *w, u32 max)
{
    u32 v[7], n;

    v[0] = *(const volatile u32 *)LEVER_OFF_FLAG;
    v[1] = *(const volatile u32 *)0x61e417b0u;
    v[2] = drv_gui_state();
    v[3] = *(const volatile u8 *)0xa26917c8u;
    v[4] = *(const volatile u32 *)0x6214fdfcu;
    v[5] = app_state();
    v[6] = max > 6 ? vsc(VSC_RSZ_OSD3) != 0 : 0;
    for (n = 0; n < max && n < 7; n++)
        w[n] = v[n];
    return n;
}

int drv_key_api(u32 event, u32 state);
void drv_app_event(u32 event, u32 arg);
u32 drv_scheap_alloc(u32 size);
u32 drv_camera_common(void);
u32 drv_hfw_job_off(u32 mem, u32 camera_common);
u32 drv_hfw_executor(void);
void drv_hfw_post(u32 executor, u32 job);

#define EV_REBOOT_REQUEST 0x041B006Bu

int drv_restart_request(void)
{
    drv_app_event(EV_REBOOT_REQUEST, 0);
    return 0;
}

#define HFW_JOBS_REFUSED 820u
#define HFW_JOB_SIZE 28u

int drv_restart_hfw(void)
{
    u32 exec = drv_hfw_executor(), cc, mem;

    if (!ram_ptr(exec))
        return -1;
    if (*(const volatile u16 *)(exec + HFW_JOBS_REFUSED))
        return -2;
    cc = drv_camera_common();
    if (!ram_ptr(cc))
        return -1;
    mem = drv_scheap_alloc(HFW_JOB_SIZE);
    if (!mem)
        return -3;
    drv_hfw_post(exec, drv_hfw_job_off(mem, cc));
    return 0;
}

#define USB_SITE 0x60d120c7u
#define USB_CHOICE 0x621b9420u
#define USB_FACTOR 0x621b94e0u
#define USB_TPC_STATE 0xa2366df0u
#define KEY_OK 0x02000004u

enum { USB_MODE, USB_HITS, USB_LAST, USB_SLOTS = 16 };
static u32 usb_slot[USB_SLOTS] __attribute__((aligned(64), section(".data.cpu_shared")));
static int usb_installed;

void drv_tramp_usb(void);

static volatile u32 *usb(void)
{
    return (volatile u32 *)((u32)usb_slot + UNCACHED);
}

void drv_usb_filter(u32 *d0)
{
    volatile u32 *u = usb();
    u32 mode = u[USB_MODE];

    if (!mode || drv_cpu() != 0)
        return;
    u[USB_LAST] = *d0;
    u[USB_HITS]++;
    *d0 = mode;
    *(volatile u32 *)USB_CHOICE = mode;
}

int drv_usb_hold_install(void)
{
    static const u8 before[JMP_LEN] = {0xdd, 0x34, 0x3e, 0xff, 0xff};
    int rc;

    if (usb_installed)
        return 0;
    rc = drv_code_jump(USB_SITE, before, (void *)drv_tramp_usb);
    usb_installed = !rc;
    return rc;
}

void drv_usb_hold(u32 mode)
{
    usb()[USB_MODE] = mode;
}

u32 drv_usb_hold_get(void)
{
    return usb()[USB_MODE];
}

u32 drv_usb_hold_hits(void)
{
    return usb()[USB_HITS];
}

void drv_usb_probe(drv_usb_info *u)
{
    u32 w[6];

    u->choice = *(const volatile u32 *)USB_CHOICE;
    u->factor = *(const volatile u32 *)USB_FACTOR;
    u->link = *(const volatile u8 *)USB_TPC_STATE;
    u->app = drv_power_probe(w, 6) == 6 ? w[5] : 0xffffffffu;
}

int drv_ok_key(int down)
{
    return drv_key_api(KEY_OK, down ? 0 : 1) & 0xffff;
}

u32 drv_dial_slot(u32 id);
void drv_dial_step(u32 id, u32 detents);
#define DIAL_MAIN 0x02031902u
#define DIAL_SUB 0x02031903u
#define DIAL_MOST 8

int drv_key(u32 code, int down)
{
    switch (code) {
    case DRV_KEY_OK: case DRV_KEY_UP: case DRV_KEY_DOWN: case DRV_KEY_LEFT: case DRV_KEY_RIGHT: case DRV_KEY_INFO:
    case DRV_KEY_MENU: case DRV_KEY_PLAY:
        return drv_key_api(0x02000000u | code, down ? 0 : 1) & 0xffff;
    }
    return -1;
}

int drv_dial(int rear, int detents)
{
    u32 id = rear ? DIAL_SUB : DIAL_MAIN;

    if (!detents || detents > DIAL_MOST || detents < -DIAL_MOST)
        return -1;
    if ((drv_dial_slot(id) & 0xff) == 0xff)
        return -2;
    drv_dial_step(id, (u32)detents);
    return 0;
}

int drv_shutter(u32 key, int down, u32 path)
{
    if (key > DRV_SHUTTER_FULL)
        return -1;
    if (path == DRV_SHUTTER_WIFI) {
        drv_app_event(0x041B0024u + 2 * key + (down ? 0 : 1), 0);
        return 0;
    }
    if (path != DRV_SHUTTER_KEYS)
        return -1;
    return drv_key_api(0x02000100u + key, down ? 0 : 1) & 0xffff;
}

u32 drv_restart_cause(void)
{
    return *(const volatile u32 *)0x8ff000b0u;
}

/* NMI crash record per CPU (identical layout to om5m2 fw1100):
 * CPU 0 vector 0x60030020 -> 0x62a87004/08/0c; CPU 1 0x6005003f -> 0x62a87044; CPU 2 0x600e003f -> 0x62a87084;
 * NMI task writer 0x600561dc -> 0x62a87000; reg saver 0x600552e0 -> +0x10 cause, +0x20..+0x3c d0..d3,a0..a3. */
int drv_crash_read(int cpu, omk_crash *out)
{
    const volatile u32 *src = (const volatile u32 *)(CRASH_BASE + (u32)cpu * CRASH_STEP);
    int i;

    out->task = src[0];
    out->sp = src[1];
    out->psw = src[2];
    out->pc = src[3];
    out->cause = src[4];
    for (i = 0; i < 8; i++)
        out->regs[i] = src[8 + i];
    return out->task > 0 && out->task < 0x1000;
}

/* Subprocessor clock (identical layout to om5m2 fw1100):
 * block id ((0x98e00000) >> 2) & 63 == 42, seconds at 0x98e00098, 1/1024 s in bits 5..14 of 0x98e0009c. */
int drv_rtc(u32 *sec, u32 *frac1024)
{
    volatile const u32 *r = (volatile const u32 *)0x98e00000u;
    u32 s1, f, s2, k;

    if (((r[0] >> 2) & 63) != 42)
        return -1;
    for (k = 0; k < 3; k++) {
        s1 = r[0x98 / 4];
        f = r[0x9c / 4];
        s2 = r[0x98 / 4];
        if (s1 == s2) {
            *sec = s1;
            *frac1024 = (f >> 5) & 0x3ff;
            return 0;
        }
    }
    return -1;
}
#endif
