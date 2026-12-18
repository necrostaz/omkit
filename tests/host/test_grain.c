/* The look's job hooks and the effects in RAW (core/grain.c): the hooks are the effects' too, so they go in whatever the
 * grain's settings - by the grain's owner with tiles, or after the modules for the effects alone (grain_fx): no grain
 * asked ([FILMLOOK] grain = off or enable_edits = off: no grain_list), an empty OMKIT\GRAIN, a container left out.
 * The driver's side is counted here. One case a run (the service's state is the process's):
 *
 *   test_grain <dir> off | none | empty | bad | tile | fail
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utime.h>
#include <sys/stat.h>
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "host_drv.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* ---- the driver and the phase, counted ---- */

static int fx_on, fx_plain = 1, install_rc;
static u32 installs, large_on, large_off, large_last = 2, gains;

int fxphase_on(void)
{
    return fx_on;
}

int fxphase_plain(void)
{
    return fx_on && fx_plain;
}

int drv_grain_install(const drv_grain_cfg *c)
{
    CHECK(c && c->key < 12 && c->type == 0x1000);
    installs++;
    return install_rc;
}

int drv_alloc_large(int on)
{
    if (on)
        large_on++;
    else
        large_off++;
    large_last = (u32)on;
    return 0;
}

u32 drv_alloc_mode(void)
{
    return large_last == 1;
}

void drv_grain_look_gain(u32 gain)
{
    (void)gain;
    gains++;
}

void drv_grain_route(u32 route, u32 chroma, u32 tag)
{
    (void)route, (void)chroma, (void)tag;
}

int drv_grain_route_state(u32 *freed, u32 *live)
{
    *freed = *live = 0;
    return 0;
}

void drv_grain_service(u32 now)
{
    (void)now;
}

int drv_grain_slot_begin(u32 *gen)
{
    *gen = 0;
    return 0;
}

void drv_grain_slot_ready(u32 gen, const u8 *src, u32 side, u32 mean, const char *name)
{
    (void)gen, (void)src, (void)side, (void)mean, (void)name;
}

int drv_isp_grain_mask(u32 key, const u16 *w)
{
    (void)key, (void)w;
    return -3;
}

u32 drv_isp_tone_seq(void)
{
    return 0;
}

int drv_look_grain(u32 entry, s32 tile, u32 level)
{
    (void)entry, (void)tile, (void)level;
    return 0;
}

int drv_look_grain_tiles(const char *const *names, u32 count)
{
    (void)names, (void)count;
    return 0;
}

void modules_power(u32 event)               /* power.c's call into module.c, not in this program */
{
    (void)event;
}

int core_prev_ended(void)                   /* main.c's (a debug build's level test at the hooks' install) */
{
    return host_prev_ended;
}

/* ---- the card ---- */

static const char *logtext(void)
{
    static char t[65536];
    char path[512];
    FILE *f;
    size_t n;

    log_flush();
    snprintf(path, sizeof(path), "%s/LOG/CORE.LOG", host_dir);
    t[0] = 0;
    f = fopen(path, "rb");
    if (!f)
        return t;
    n = fread(t, 1, sizeof(t) - 1, f);
    t[n] = 0;
    fclose(f);
    return t;
}

static void host_mkdir(const char *path)
{
#ifdef _WIN32
    mkdir(path);
#else
    mkdir(path, 0777);
#endif
}

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
    put16(p, v & 0xffff);
    put16(p + 2, v >> 16);
}

/* OMKIT\GRAIN (empty), with a container of a 128 x 128 tile (good: 1, else its header's CRC wrong) */
static void card_grain(int file, int good)
{
    static u8 b[64 + 128 * 128];
    char path[512];
    FILE *f;
    u32 i;

    snprintf(path, sizeof(path), "%s/GRAIN", host_dir);    /* (the host's root is OMKIT) */
    host_mkdir(path);
    if (!file)
        return;
    memset(b, 0, sizeof(b));
    for (i = 0; i < 128 * 128; i++)
        b[64 + i] = (u8)(i * 7 % 60);
    put32(b, 0x52474d4fu);
    put16(b + 4, 2);
    put16(b + 6, 64);
    put32(b + 8, 64 + 128 * 128);
    memcpy(b + 16, "Test", 4);
    put16(b + 40, 128);
    put16(b + 42, 30 << 8);
    b[44] = 59;
    put16(b + 46, 512);
    put32(b + 56, crc32_update(0, b + 64, 128 * 128));
    put32(b + 12, crc32_update(0, b, 64) ^ (good ? 0 : 1));   /* the CRC field 0 while it is computed */
    snprintf(path, sizeof(path), "%s/GRAIN/TEST.GRN", host_dir);
    f = fopen(path, "wb");
    if (!f)
        return;
    fwrite(b, 1, sizeof(b), f);
    fclose(f);
}

/* The look's owner loads (module_init): grain_list when it asks for grain; the tiles it gets */
static u32 owner_grain(void)
{
    static omk_mod m;
    char files[OMK_GRAIN_TILES][13];

    memset(&m, 0, sizeof(m));
    strcpy(m.name, "FILMLOOK");
    m.state = MOD_LOADING;
    return grain_list(&m, files, OMK_GRAIN_TILES);
}

#ifdef OMK_DEBUG
/* The grain headers' index, as power-ons in one folder: written at the first, used at the next, a changed
 * container read again, a removed one dropped, a damaged index read past */
extern u32 grain_heads_read, grain_idx_written;
u32 grain_scan_test(void);
const char *grain_name_test(u32 k);

static void grn_make(const char *file, u32 side, const char *name)
{
    char path[OMK_PATH_MAX];
    static u8 px[192 * 192];
    u8 h[64];
    u32 crc, k, n = side * side;
    void *fp;

    memset(h, 0, sizeof(h));
    memset(px, 7, n);
#define W16(o, v) (h[o] = (u8)(v), h[(o) + 1] = (u8)((v) >> 8))
#define W32(o, v) (W16(o, (v) & 0xffff), W16((o) + 2, (u32)(v) >> 16))
    W32(0, 0x52474d4fu);
    W16(4, 2);
    W16(6, 64);
    W32(8, 64 + n);
    for (k = 0; name[k]; k++)
        h[16 + k] = (u8)name[k];
    W16(40, side);
    W16(42, 7 * 256);
    h[44] = 7;
    W16(46, 100);
    W32(56, crc32_update(0, px, n));
    crc = crc32_update(0, h, 12);
    crc = crc32_update(crc, "\0\0\0\0", 4);
    crc = crc32_update(crc, h + 16, 48);
    W32(12, crc);
    omk_dir("GRAIN");
    omk_path(path, "GRAIN", file);
    drv_remove(path);
    fp = drv_fopen(path, "wb");
    drv_fwrite(h, 1, 64, fp);
    drv_fwrite(px, 1, n, fp);
    drv_fclose(fp);
}

static void index_phase(int phase)
{
    char path[OMK_PATH_MAX], real[1024];
    void *fp;

    omk_dir(STORE_DIR);
    if (phase == 1) {                       /* no index: every header from its file, the index written */
        grn_make("A.GRN", 128, "ALPHA");
        grn_make("B.GRN", 128, "BETA");
        grn_make("C.GRN", 128, "GAMMA");
        CHECK(grain_scan_test() == 3 && grain_heads_read == 3 && grain_idx_written == 1);
    } else if (phase == 2) {                /* the index: no header read, nothing written */
        CHECK(grain_scan_test() == 3 && grain_heads_read == 0 && grain_idx_written == 0);
    } else if (phase == 3) {                /* B of another size: B alone from its file */
        grn_make("B.GRN", 192, "BETA 2");
        CHECK(grain_scan_test() == 3 && grain_heads_read == 1 && grain_idx_written == 1);
        CHECK(grain_scan_test() == 3 && grain_heads_read == 0 && grain_idx_written == 0);
    } else if (phase == 4) {                /* C gone: the index again without it */
        omk_path(path, "GRAIN", "C.GRN");
        drv_remove(path);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 1);
    } else if (phase == 6) {                /* A replaced by another tile of the same size: its stamp tells */
        struct utimbuf ut = {2000000000, 2000000000};

        grn_make("A.GRN", 128, "ALPHA 2");
        snprintf(real, sizeof(real), "%s/GRAIN/A.GRN", host_dir);
        utime(real, &ut);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 1 && grain_idx_written == 1);
        CHECK(!strcmp(grain_name_test(0), "ALPHA 2"));
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 0);
    } else if (phase == 7) {                /* a bad container: listed as bad, not read nor the index written again */
        omk_path(path, "GRAIN", "D.GRN");
        fp = drv_fopen(path, "wb");
        drv_fwrite("not a grain container, not at all, no header here......................", 1, 70, fp);
        drv_fclose(fp);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 1 && grain_idx_written == 1);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 0);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 0);
        drv_remove(path);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 1);
    } else {                                /* a damaged index: every header from its file */
        omk_path(path, STORE_DIR, "GRAIN.IDX");
        drv_remove(path);
        fp = drv_fopen(path, "wb");
        drv_fwrite("OMGI", 1, 4, fp);
        drv_fclose(fp);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 2 && grain_idx_written == 1);
        CHECK(grain_scan_test() == 2 && grain_heads_read == 0 && grain_idx_written == 0);
    }
}

#endif

int main(int argc, char **argv)
{
    const char *c = argc > 2 ? argv[2] : "";
    u32 n;

    host_dir = argc > 1 ? argv[1] : ".";
    mem_init();
    cfg_load();
    omk_dir(LOG_DIR);
    log_setup(1, OMK_LOG_DEBUG);
    host_look_active = 1;
    host_find = 1;                          /* the folder listed (the containers) */
    if (!strncmp(c, "index", 5)) {
#ifdef OMK_DEBUG
        index_phase(atoi(c + 5));
#endif
        if (failed)
            fprintf(stderr, "%d checks failed\n", failed);
        else
            printf("ok\n");
        return failed != 0;
    }
    fx_on = strcmp(c, "off") != 0;
    install_rc = strcmp(c, "fail") ? 0 : 70 + 2;
    if (!strcmp(c, "off") || !strcmp(c, "none") || !strcmp(c, "fail")) {
        /* the owner without grain ([FILMLOOK] grain = off, enable_edits = off): no grain_list */
    } else if (!strcmp(c, "empty")) {
        card_grain(0, 0);
        CHECK(owner_grain() == 0 && installs == 0);         /* no containers: no hooks by the grain */
    } else if (!strcmp(c, "bad")) {
        card_grain(1, 0);
        CHECK(owner_grain() == 0 && installs == 0);         /* the only container left out */
        CHECK(strstr(logtext(), "TEST.GRN: header CRC mismatch") != 0);
    } else if (!strcmp(c, "tile")) {
        card_grain(1, 1);
        CHECK(owner_grain() == 1 && installs == 1);         /* the grain's hooks, as before */
    } else {
        fprintf(stderr, "case: off | none | empty | bad | tile | fail\n");
        return 2;
    }
    /* after the modules (main.c) */
    grain_fx();
    grain_fx();                                             /* once */
    n = !strcmp(c, "off") ? 0 : 1;
    CHECK(installs == n);
    if (!strcmp(c, "fail")) {
        CHECK(strstr(logtext(), "fx: effects in RAW off: the look's job hooks not installed (step 72)") != 0);
        grain_service(1000);
        CHECK(!large_on);                                   /* no hooks: nothing of the look's */
    } else if (!strcmp(c, "off")) {
        CHECK(!strstr(logtext(), "job hooks"));             /* no phase: nothing put in, nothing said */
        grain_service(1000);
        CHECK(!large_on && !large_off);
    } else {
        if (strcmp(c, "tile"))
            CHECK(strstr(logtext(), "grain: no grain; the look's job hooks in for the effects in RAW") != 0);
        else
            CHECK(!strstr(logtext(), "no grain; the look's job hooks"));
        /* the look on: the image allocator's large layout for the plain route (its lease), off with the look */
        grain_service(1000);
        CHECK(large_on == 1 && large_last == 1);
        CHECK(strstr(logtext(), "large layout (mode 1): the look's stills have the effects in RAW") != 0);
        grain_service(1100);
        CHECK(large_on == 1);
        host_look_active = 0;
        grain_service(1200);
        CHECK(large_last == 0 && large_off == 1);
        /* the plain route off (a debug build's [debug] fx_plain = off): no large layout for the effects alone */
        fx_plain = 0;
        host_look_active = 1;
        grain_service(1300);
        CHECK(large_on == 1 && large_last == 0);
        CHECK(!gains);                                      /* no grain chosen: no gain ever given */
    }
    if (!failed)
        puts("ok");
    return failed != 0;
}
