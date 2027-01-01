/* Module loader on the host: a real HELLO.OMM (built by GCC for MN10300); module code is not executed:
 * module_call is replaced with a C function that checks the address relocation and uses the API like a module.
 * Run: test_mod <empty directory> <HELLO.OMM>; tests/host/run.sh runs it (make test) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_mod.h"
#include "omk_modsw.h"
#include "omk_power.h"
#include "omk_prof.h"
#include "omk_store.h"
#include "omk_ev.h"
#include "omk_isp.h"
#include "omk_nd.h"
#include "omk_svc.h"
#include "omk_hook.h"
#include "omk_ext.h"
#include "host_drv.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* A check of something only a debug build has (a line of the debug level, the rescue, the clock correction): the programs
 * are built and run for both kinds (OMKit/Makefile, BUILD) */
#ifdef OMK_DEBUG
#define CHECK_DEBUG(x) CHECK(x)
#else
#define CHECK_DEBUG(x) ((void)0)
#endif

static const u32 svc_tab[3] = {1, 2, 3};

/* The platform's offers (module.c calls drv_offers before the extensions): the host declares one event and offers one
 * service, as om5m2's driver does */
static const u32 host_svc[2] = {1, 8};
static u32 host_offers, host_ev_id;

static int host_safe;                       /* the platform's safe key held at start */
static u32 host_safe_asked;

int drv_safe_held(void)
{
    host_safe_asked++;
    return host_safe;
}

void drv_offers(void)
{
    host_offers++;
    CHECK(ev_declare_drv("host.ui_write", OMK_PH_NOTIFY_AFTER, 8, &host_ev_id) == 0);
    CHECK(ev_declare_drv("host.ui_write", OMK_PH_NOTIFY_AFTER, 8, &host_ev_id) == -2);
    CHECK(ev_declare_drv("noplatform", OMK_PH_NOTIFY_AFTER, 8, &host_ev_id) == -1);
    CHECK(svc_offer_core("core.draw", 1, host_svc, sizeof(host_svc)) == 0);
}

static const omk_api *the_api;
static int ext_mode;                        /* test_ext: HELLO finds the extension's service in its init */
static u32 named_id, named_installs, named_orig, named_seen;
static omk_mod *named_ext;

static int named_install(u32 id)
{
    named_installs++;
    return id == named_id ? 0 : 9;
}

static void named_orig_fn(void *data, void *ctx)
{
    (void)ctx;
    named_orig++;
    ((u32 *)data)[1] = 77;
}

static void h_named_before(omk_ev *ev, void *data, void *ctx)
{
    (void)ev;
    (void)ctx;
    named_seen += ((u32 *)data)[0];
    ((u32 *)data)[0] = 0;                   /* a copy */
}

static void h_named_replace(omk_ev *ev, void *data, void *ctx)
{
    (void)ctx;
    if (((u32 *)data)[0] == 5)             /* taken: the firmware's function is not called */
        return;
    the_api->next(ev);
}
static u32 ext_inits, ext_seen_mod;

static char trace[64];
static u32 ntrace, orig_calls, deferred, after_allowed;

static void orig_pm(void *data, void *ctx);

static void mark(char c)
{
    if (ntrace < sizeof(trace) - 1)
        trace[ntrace++] = c;
    trace[ntrace] = 0;
}

static void h_notify_before(omk_ev *ev, void *data, void *ctx)
{
    omk_ev_pictmode_check *d = data;

    (void)ev;
    (void)ctx;
    mark('n');
    d->mode = 1234;                         /* a copy: the original data does not change */
}

static void h_replace_hi(omk_ev *ev, void *data, void *ctx)
{
    omk_ev_pictmode_check *d = data;

    (void)ctx;
    mark('R');
    if (d->mode == 5) {                     /* decided on its own: the original is not called */
        d->allowed = 0;
        return;
    }
    if (d->mode == 9)                       /* re-entry into the same event: the original only */
        ev_dispatch(OMK_EV_PICTMODE_CHECK, d, orig_pm, 0);
    if (d->mode == 11) {                    /* another task gets to the hook while this one is in its handlers */
        host_task++;
        CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, d, orig_pm, 0) == 1);
        host_task--;
    }
    the_api->next(ev);
}

static void h_replace_lo(omk_ev *ev, void *data, void *ctx)
{
    (void)data;
    (void)ctx;
    mark('r');
    the_api->next(ev);
}

static void h_filter_after(omk_ev *ev, void *data, void *ctx)
{
    omk_ev_pictmode_check *d = data;

    (void)ev;
    (void)ctx;
    mark('f');
    if (d->mode == 7)
        d->allowed = 0;
}

static void job(void *arg)
{
    deferred += (u32)(uptr)arg;
}

static u32 again_runs, again_stop;

/* A deferred call that defers itself, as a module polling for something would */
static void again(void *arg)
{
    again_runs++;
    if (!again_stop)
        CHECK(the_api->defer((omk_mod *)arg, again, arg) == 0);
}

static void h_notify_after(omk_ev *ev, void *data, void *ctx)
{
    omk_ev_pictmode_check *d = data;

    (void)ev;
    mark('a');
    after_allowed = d->allowed;
    the_api->defer((omk_mod *)ctx, job, (void *)3);
}

static void h_s1(omk_ev *ev, void *data, void *ctx)
{
    (void)ev;
    (void)data;
    (void)ctx;
    mark('s');
}

static void orig_pm(void *data, void *ctx)
{
    omk_ev_pictmode_check *d = data;

    (void)ctx;
    mark('O');
    orig_calls++;
    if (d)
        d->allowed = 1;
}

static unsigned char *orig;
static long orig_len;
#define SVC_COPY ((sizeof(svc_tab) + 15) / 16 * 16 + 16)   /* core's copy of hello.greet's table: a block of the arena */
static int calls, fail_rc;
static const uptr *kept_fn;             /* a finder's kept copy of hello.fn (test_fail) */
static int off_in_init;                 /* fake_init: a power-off begins while the module starts */
static u32 power_seen[8], power_ctx_ok;
static u32 prof_seen, prof_calls;

static void h_prof(u32 prof, void *ctx)
{
    prof_calls++;
    prof_seen = prof;
    CHECK(ctx == &prof_seen);
}

static void h_power(u32 event, void *ctx)
{
    if (event < 8)
        power_seen[event]++;
    power_ctx_ok += ctx == &power_seen;
}

static void write_bin(const char *rel, const void *data, long n)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/%s", host_dir, rel);
    f = fopen(p, "wb");
    fwrite(data, 1, n, f);
    fclose(f);
}

static char *read_text(const char *rel)
{
    char p[512];
    FILE *f;
    long n;
    char *b;

    snprintf(p, sizeof(p), "%s/%s", host_dir, rel);
    f = fopen(p, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = calloc(1, n + 1);
    fread(b, 1, n, f);
    fclose(f);
    return b;
}

static u32 get32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static void edit_crc(unsigned char *b, long *n);

/* Variant of the file MODULES/<name>.OMM: name in the header = name, a patch, CRC recomputed (except edit_crc, which corrupts after it) */
static void variant(const char *name, void (*edit)(unsigned char *b, long *n))
{
    unsigned char *b = malloc(orig_len + 16);
    long n = orig_len;
    u32 crc;
    char rel[64];

    memcpy(b, orig, orig_len);
    memset(b + 8, 0, 8);
    memcpy(b + 8, name, strlen(name));
    if (edit != edit_crc)
        edit(b, &n);
    memset(b + 48, 0, 4);
    crc = crc32_update(0, b, n);
    memcpy(b + 48, &crc, 4);
    if (edit == edit_crc)
        edit(b, &n);
    snprintf(rel, sizeof(rel), "MODULES/%s.OMM", name);
    write_bin(rel, b, n);
    free(b);
}

static void edit_api(unsigned char *b, long *n)
{
    (void)n;
    b[6] = 99;                              /* requires API version 99 */
}

static void edit_reloc(unsigned char *b, long *n)
{
    u32 image = get32(b + 20);

    (void)n;
    memcpy(b + 64 + image, &image, 4);      /* first relocation outside the image */
}

/* An image of 3 bytes with one relocation: the bound of a relocation (image - 4) must not wrap */
static void edit_tiny(unsigned char *b, long *n)
{
    static const unsigned char three[4] = {3, 0, 0, 0}, one[4] = {1, 0, 0, 0}, any[4] = {0x40, 0x42, 0x0f, 0};

    (void)n;
    memcpy(b + 20, three, 4);               /* image */
    memset(b + 28, 0, 4);                   /* entry */
    memcpy(b + 32, one, 4);                 /* relocations */
    memcpy(b + 64 + 3, any, 4);             /* the relocation: 1000000 bytes past the image */
}

static void edit_crc(unsigned char *b, long *n)
{
    (void)n;
    b[200] ^= 1;                            /* after the CRC is computed */
}

static void edit_long(unsigned char *b, long *n)
{
    b[(*n)++] = 0;
}

static void edit_short(unsigned char *b, long *n)
{
    (void)b;
    *n -= 3;
}

static void (*in_init)(void);               /* called as the last thing of fake_init */

/* Instead of module_init: check the image and use the API the way a module does */
static int fake_init(void *entry, const omk_api *api, omk_mod *m)
{
    u32 image = get32(orig + 20), relocs = get32(orig + 32), i, off, n = 0;
    const char *text;
    omk_store *st;
    omk_mem_info mi;
    void *p, *q;
    omk_file *f;

    calls++;
    /* the image has cache lines of its own (MEM_LINES): it starts and ends on a 64-byte boundary, at both addresses */
    CHECK(((uptr)m->image & 63) == 0 && ((uptr)m->exec & 63) == 0);
    CHECK(api->version == OMK_API_VERSION && api->size == sizeof(omk_api));
    CHECK(m->state == MOD_LOADING && !strcmp(m->name, "HELLO"));
    CHECK((u8 *)entry == m->exec + get32(orig + 28));
    CHECK(relocs > 10);
    for (i = 0; i < relocs; i++) {          /* every relocated word = original + execution address */
        off = get32(orig + 64 + image + 4 * i);
        CHECK(get32(m->image + off) == get32(orig + 64 + off) + (u32)(uptr)m->exec);
    }
    for (i = 0; i < m->bss; i++)
        CHECK(m->image[image + i] == 0);

    /* Live ND steps (API 22): the stock ones need nothing, more are installed once and kept, the platform's top caps */
    CHECK(api->nd_steps(m, 3) == OMK_ND_STOCK && !host_nd_installs);
    CHECK(api->nd_steps(m, 9) == 6 && host_nd_installs == 1 && host_nd_max == 6);
    CHECK(host_nd_merge == 1);              /* the merge of every frame, by default, no log */
    CHECK(api->nd_steps(m, 5) == 6 && host_nd_installs == 1);
    {
        /* services (API 23): the module's own names only, once each; found by version; a table and a size */
        const void *t = 0;
        u32 sz = 0;

        CHECK(api->svc_offer(m, "hello.greet", 2, svc_tab, sizeof(svc_tab)) == 0);
        CHECK(api->svc_offer(m, "hello.greet", 3, svc_tab, sizeof(svc_tab)) == -2);
        CHECK(api->svc_offer(m, "other.greet", 1, svc_tab, sizeof(svc_tab)) == -1);
        CHECK(api->svc_offer(m, "hello.", 1, svc_tab, sizeof(svc_tab)) == -1);
        CHECK(api->svc_offer(m, "hello.Greet", 1, svc_tab, sizeof(svc_tab)) == -1);
        CHECK(api->svc_offer(m, "helloX.greet", 1, svc_tab, sizeof(svc_tab)) == -1);
        CHECK(api->svc_offer(m, "hello.a_very_long_name_x", 1, svc_tab, sizeof(svc_tab)) == -1);
        CHECK(api->svc_offer(m, "hello.none", 1, 0, 4) == -1);
        CHECK(api->svc_find(m, "hello.greet", 2, &t, &sz) == 0 && t != svc_tab && !memcmp(t, svc_tab, sizeof(svc_tab)) &&
              sz == sizeof(svc_tab));               /* core's copy of the table */
        CHECK(api->svc_find(m, "hello.greet", 3, &t, &sz) == -1 && !t && !sz);
        CHECK(api->svc_find(m, "creatprf.none", 0, &t, 0) == -1);
        CHECK(api->svc_find(m, 0, 0, &t, 0) == -3);
        if (fail_rc) {
            /* a table with a function in the module's image: a finder keeps core's copy (test_fail) */
            uptr fn[1];

            fn[0] = (uptr)m->exec + 16;
            CHECK(api->svc_offer(m, "hello.fn", 1, fn, sizeof(fn)) == 0);
            CHECK(api->svc_find(m, "hello.fn", 1, &t, 0) == 0 && ((const uptr *)t)[0] == fn[0]);
            kept_fn = t;
        }
        if (ext_mode) {                     /* the extension loaded first: its service is there for the module */
            CHECK(api->svc_find(m, "hellox.greet", 1, &t, &sz) == (ext_mode == 1 ? 0 : -1));
            ext_seen_mod = ext_inits;
            the_api = api;
            /* named events (API 24): the extension's, by name, in the phases it allows */
            CHECK(api->on_named(m, "hellox.tick", OMK_PH_NOTIFY_BEFORE, 0, h_named_before, 0) == (ext_mode == 1 ? 0 : -1));
            CHECK(api->on_named(m, "hellox.tick", OMK_PH_REPLACE, 0, h_named_replace, 0) == (ext_mode == 1 ? 0 : -1));
            CHECK(api->on_named(m, "hellox.tick", OMK_PH_FILTER_AFTER, 0, h_named_replace, 0) == (ext_mode == 1 ? -2 : -1));
            CHECK(api->on_named(m, "hellox.none", OMK_PH_REPLACE, 0, h_named_replace, 0) == -1);
        }
    }
    api->log(m, OMK_LOG_INFO, "fake init, greeting %s", api->cfg_str(m, "greeting", "?"));
    CHECK(api->cfg_int(m, "number", 0) == 42);
    st = api->store_open(m, 64);
    CHECK(st && api->store_open(m, 64) == st);
    CHECK(api->store_set(st, 1, "abc", 3, OMK_STORE_PERSIST) == 0);
    p = api->alloc(m, 500);
    q = api->alloc(m, 100000);              /* larger than the memory = 64K limit */
    CHECK(p && !q);
    api->mem_info(m, &mi);
    CHECK(mi.limit == 64 * 1024 && mi.fails == 1);
    api->free(m, (char *)p + 8);
    api->free(m, p);
    text = api->res(m, 1, 1, &n);
    CHECK(text && n == 24 && !memcmp(text, "Text resource of HELLO", 22));
    CHECK(api->res(m, 1, 2, &n) == 0);
    {
        u8 part[8];

        /* strings: res/strings.txt of HELLO, identical texts share one pointer */
        CHECK(!strcmp(api->str(m, 0), "Hello from OMKit") && !strcmp(api->str(m, 1), "Have a nice shot"));
        CHECK(api->str(m, 2) == api->str(m, 0));
        CHECK(!strcmp(api->str(m, 3), "") && !strcmp(api->str(m, 999), ""));
        /* on-demand: res/disk/2_1.dat, 5000 bytes, byte i = 7i + 3. While module_init runs the data is in memory
         * (m->disk): the module file is not opened for it */
        u32 opens = host_fopens;

        CHECK(m->disk != 0);
        CHECK(api->res(m, 2, 1, &n) == 0 && n == 5000);
        CHECK(api->res_read(m, 2, 1, 4000, part, 8) == 8 && part[0] == 0x63 && part[1] == 0x6a && part[7] == 0x94);
        CHECK(api->res_read(m, 2, 1, 4997, part, 8) == 3 && part[2] == (u8)(4999 * 7 + 3));
        CHECK(api->res_read(m, 2, 1, 5000, part, 8) == 0);
        CHECK(api->res_read(m, 1, 1, 0, part, 8) == 0);    /* in memory: read through res */
        CHECK(host_fopens == opens);
    }
    f = api->file_open(m, "out.txt", "w");
    CHECK(f != 0);
    CHECK(api->file_write(f, "data", 4) == 4);
    api->file_close(f);
    CHECK(api->file_open(m, "../x", "r") == 0);
    CHECK(api->file_open(m, "TOOLONGNAME.TXT", "r") == 0);
    CHECK(api->file_open(m, "A.TXT", "rw") == 0);
    host_unmounted = 1;                     /* USB Storage: no file of a module opens, the one there is untouched */
    CHECK(api->file_open(m, "out.txt", "w") == 0 && api->file_open(m, "out.txt", "r") == 0);
    {
        char n13[2][13], nl[2][OMK_NAME_MAX];

        host_find = 1;                      /* the same listing with the volume mounted finds the file */
        CHECK(api->file_list(m, "*.TXT", n13, 2) == 0 && api->file_list_long(m, "*.TXT", nl, 2) == 0);
        host_unmounted = 0;
        CHECK(api->file_list(m, "*.TXT", n13, 2) == 1 && !strcmp(n13[0], "OUT.TXT"));
        host_find = 0;
    }
    f = api->file_open(m, "out.txt", "r");
    CHECK(f != 0);
    api->file_close(f);
    the_api = api;
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_NOTIFY_BEFORE, 0, h_notify_before, 0) == 0);
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_REPLACE, 1, h_replace_lo, 0) == 0);
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_REPLACE, 10, h_replace_hi, 0) == 0);    /* earlier: higher priority */
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_FILTER_AFTER, 0, h_filter_after, 0) == 0);
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_NOTIFY_AFTER, 0, h_notify_after, m) == 0);
    CHECK(api->on(m, OMK_EV_S1_API, OMK_PH_NOTIFY_BEFORE, 0, h_s1, 0) == 0);
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, OMK_PH_FILTER_BEFORE, 0, h_filter_after, 0) == -2);
    CHECK(api->on(m, OMK_EV_S1_API, OMK_PH_REPLACE, 0, h_s1, 0) == -2);
    CHECK(api->on(m, 99, OMK_PH_NOTIFY_BEFORE, 0, h_s1, 0) == -1);
    CHECK(api->on(m, OMK_EV_PICTMODE_CHECK, 3, 0, h_s1, 0) == -2);     /* two phases at once */
    CHECK(api->on_power(m, h_power, &power_seen) == 0);
    {
        u32 colors = 0, monos = 0;

        /* picture profiles (API 6): owner, validation, the base picture mode */
        CHECK(api->prof_count(&colors, &monos) == 6 && colors == 3 && monos == 3);
        CHECK(api->prof_set(m, OMK_PROF_COLOR(1)) == -1);               /* not the owner yet */
        CHECK(api->prof_enable(m, h_prof, &prof_seen) == 0 && host_prof_installs == 1);
        CHECK(api->prof_enable(m, h_prof, 0) == -2);
        CHECK(api->prof_set(m, OMK_PROF_COLOR(4)) == -1 && api->prof_set(m, 0x22) == -1);
        host_prof_base = 0;
        colors = api->prof_get();                                       /* the last run's, set by core at the start, or none */
        CHECK(api->prof_set(m, OMK_PROF_MONO(2)) == -4 && api->prof_get() == colors);
        host_prof_base = 1;
        CHECK(api->prof_set(m, OMK_PROF_MONO(2)) == 0 && api->prof_get() == OMK_PROF_MONO(2));
    }
    {
        /* pictures of profiles (API 8): sizes, the owner only, mode icons of full width, labels up to it */
        extern u32 host_icons;
        static const u8 px[(124 + 1) / 2 * 60];
        u32 w = 0, h = 0, before = host_icons;

        CHECK(api->prof_picture_size(OMK_PIC_MODE(OMK_PROF_COLOR(1), OMK_PROF_ICON_NORMAL), &w, &h) == 0 && w == 66 && h == 50);
        CHECK(api->prof_picture_size(OMK_PIC_LABEL(OMK_PROF_MONO(2), 1), &w, &h) == 0 && w == 124 && h == 39);
        CHECK(api->prof_picture_size(0x777, &w, &h) == -1);
        CHECK(api->prof_picture_size(OMK_PIC_PANEL(OMK_PROF_COLOR(3), 0), &w, &h) == 0 && w == 128 && h == 39);
        {
            static const s16 mx[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
            extern u32 host_matrices;

            CHECK(api->prof_mono_matrix(m, 3, 2, mx) == 0 && host_matrices == 1);
            CHECK(api->prof_mono_matrix(m, 9, 2, mx) == -1 && api->prof_mono_matrix(m, 3, 4, mx) == -1);
            CHECK(api->prof_mono_matrix(m, 0, 1, mx) == -1 && api->prof_mono_matrix(m, 3, 2, 0) == 0);
        }
        CHECK(api->prof_picture_size(OMK_PIC_SHOOT(OMK_PROF_MONO(1), 1), &w, &h) == 0 && w == 80 && h == 36);
        CHECK(api->prof_picture(m, OMK_PIC_MODE(OMK_PROF_MONO(1), OMK_PROF_ICON_LARGE), 80, 60, px) == 0);
        CHECK(api->prof_picture(m, OMK_PIC_LABEL(OMK_PROF_COLOR(1), 0), 107, 39, px) == 0);
        CHECK(api->prof_picture(m, OMK_PIC_LABEL(OMK_PROF_COLOR(1), 0), 125, 39, px) == -1);     /* too wide */
        CHECK(api->prof_picture(m, OMK_PIC_LABEL(OMK_PROF_COLOR(1), 0), 107, 40, px) == -1);     /* wrong height */
        CHECK(api->prof_picture(m, 0x777, 66, 50, px) == -1);
        {   /* -4: a picture set again waits, except on the plain shooting screen and for another profile than the
             * active one (MONO(2) here); a first set goes through under any screen */
            extern int host_pic_fresh;
            u32 was = host_app, mode = OMK_PIC_MODE(OMK_PROF_MONO(1), OMK_PROF_ICON_LARGE), n = host_icons;

            host_app = 0x5911;              /* the control panel */
            host_pic_fresh = 1;
            CHECK(api->prof_picture(m, mode, 80, 60, px) == 0 && host_icons == n + 1);
            host_pic_fresh = 0;
            CHECK(api->prof_picture(m, mode, 80, 60, px) == -4);
            host_app = 0x5704;              /* the picture mode screen */
            CHECK(api->prof_picture(m, mode, 80, 60, px) == -4);
            host_app = 0x5800;              /* a settings screen */
            CHECK(api->prof_picture(m, mode, 80, 60, px) == -4);
            host_app = 0x5100;
            host_ui_state = DRV_UI_TRANSIENT;   /* a passing state */
            CHECK(api->prof_picture(m, mode, 80, 60, px) == -4);
            host_ui_state = -1;             /* not readable */
            CHECK(api->prof_picture(m, mode, 80, 60, px) == -4);
            host_ui_state = 0;              /* the plain shooting screen */
            CHECK(api->prof_picture(m, mode, 80, 60, px) == 0 && host_icons == n + 2);
            CHECK(api->prof_picture(m, OMK_PIC_SHOOT(OMK_PROF_MONO(2), 0), 80, 36, px) == -4);    /* the active sign */
            CHECK(api->prof_picture(m, OMK_PIC_PANEL(OMK_PROF_MONO(2), 1), 128, 39, px) == -4);
            CHECK(api->prof_picture(m, OMK_PIC_SHOOT(OMK_PROF_MONO(1), 0), 80, 36, px) == 0);     /* another's */
            host_app = was;
            host_icons = n;                 /* the count below as before */
        }
        CHECK(api->prof_picture(module_at(1), OMK_PIC_MODE(OMK_PROF_COLOR(1), 0), 66, 50, px) == -1 || module_at(1) == m);
        CHECK(host_icons == before + 2 + (module_at(1) == m));   /* after an extension, HELLO is the second */
    }
    /* the ISP service: not available on the host unless the test says so (test_fail: taken, then released) */
    CHECK(api->isp_scope(m, OMK_ISP_STILLS) == (host_isp_ok ? 0 : -3));
    if (in_init)
        in_init();
    if (off_in_init)
        power_hook(POWER_HOOK_OFF, 1);      /* the lever, while the module was starting */
    return fail_rc;
}

/* Event calls after loading: phase and priority order, the next chain, replacement without next, nested call, defer */
static void test_events(void)
{
    omk_ev_pictmode_check d;
    char *t;

    CHECK(host_installs[OMK_EV_PICTMODE_CHECK] == 1 && host_installs[OMK_EV_S1_API] == 0);   /* s1 is disabled in the INI */
    CHECK(ev_register(module_at(0), OMK_EV_S1_API, OMK_PH_NOTIFY_BEFORE, 0, h_s1, 0) == -3);

    d.mode = 7;
    d.allowed = 1;
    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, orig_pm, 0) == 1);
    CHECK(!strcmp(trace, "nRrOfa"));
    CHECK(d.mode == 7 && d.allowed == 0 && after_allowed == 0 && orig_calls == 1);

    d.mode = 5;
    d.allowed = 1;
    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, orig_pm, 0) == 0);
    CHECK(!strcmp(trace, "nRfa") && d.allowed == 0 && orig_calls == 1);

    d.mode = 9;
    d.allowed = 0;
    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, orig_pm, 0) == 1);
    CHECK(!strcmp(trace, "nROrOfa") && d.allowed == 1 && orig_calls == 3);

    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_S1_API, 0, orig_pm, 0) == 1);
    CHECK(!strcmp(trace, "O"));             /* the s1 handler is disabled in the INI: the original only */

    CHECK(deferred == 0);
    CHECK(host_wakes == 3);                 /* every defer woke the core task */
    ev_service(100000);
    CHECK(deferred == 9);                   /* three calls of 3 each */

    /* a call from another task while the handlers run: the original only, counted apart from the nested ones; the
     * event is free again afterwards (the next call gets its handlers) */
    d.mode = 11;
    d.allowed = 0;
    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, orig_pm, 0) == 1);
    CHECK(!strcmp(trace, "nROrOfa") && d.allowed == 1 && orig_calls == 6);
    d.mode = 7;
    ntrace = 0;
    CHECK(ev_dispatch(OMK_EV_PICTMODE_CHECK, &d, orig_pm, 0) == 1 && !strcmp(trace, "nRrOfa"));
    ev_service(200000);
    CHECK(deferred == 15);

    /* a deferred call that defers itself runs once a pass: the pass ends, the core loop goes on */
    CHECK(ev_defer(module_at(0), again, module_at(0)) == 0);
    ev_service(200001);
    CHECK(again_runs == 1);
    CHECK(ev_defer(module_at(0), job, (void *)1) == 0);     /* queued behind the call's own repeat: still this pass */
    ev_service(200002);
    CHECK(again_runs == 2 && deferred == 16);
    again_stop = 1;
    ev_service(200003);
    ev_service(200004);
    CHECK(again_runs == 3);
    ev_service(300000);                     /* the counters' line (every 10 s) */
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "event pictmode_check: 1. HELLO replace priority 10"));
    CHECK(t && strstr(t, "event pictmode_check: 2. HELLO replace priority 1"));
    CHECK(t && strstr(t, "event pictmode_check: hook installed, 5 handlers"));
    CHECK(t && strstr(t, "event s1_api: HELLO handler off in OMKIT.INI"));
    CHECK_DEBUG(t && strstr(t, "event pictmode_check: 3 calls, 0 without handlers on another cpu, 1 nested"));
    CHECK_DEBUG(t && strstr(t, "event pictmode_check: 5 calls, 0 without handlers on another cpu, 1 nested"));
    CHECK(t && strstr(t, " W event pictmode_check: 1 calls came from another task while the handlers were running"));
    CHECK(t && !strstr(t, "defer queue full"));
    CHECK(t && strstr(t, "phase 3 not allowed"));
    free(t);
}

static int count(const char *t, const char *what)
{
    int n = 0;

    while ((t = strstr(t, what)) != 0) {
        n++;
        t++;
    }
    return n;
}

static void write_ini(const char *text)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/OMKIT.INI", host_dir);
    f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

static void prepare(void)
{
    char p[512];
    unsigned char *b;

    snprintf(p, sizeof(p), "%s/MODULES", host_dir);
    mkdir(p, 0777);
    snprintf(p, sizeof(p), "%s/HELLO", host_dir);
    mkdir(p, 0777);
    write_bin("MODULES/HELLO.OMM", orig, orig_len);
    write_bin("MODULES/COPY.OMM", orig, orig_len);          /* the name in the file is HELLO */
    variant("NEWAPI", edit_api);
    variant("OTHER", edit_reloc);
    variant("TINY", edit_tiny);
    variant("LONG", edit_long);
    variant("SHORT", edit_short);
    variant("CRC", edit_crc);
    b = malloc(orig_len);
    memcpy(b, orig, orig_len);
    b[0] ^= 1;
    write_bin("MODULES/MAGIC.OMM", b, 64);
    free(b);
}

/* Normal load: one working module and every kind of failure */
static void test_load(void)
{
    char *t;
    u32 total, used, largest;
    omk_mem_info mi;

    write_ini("[modules]\n"
              "MAGIC = on\nNEWAPI = on\nCOPY = on\nLONG = on\nSHORT = on\nCRC = on\nMISSING = on\nCORE = on\nOTHER = on\n"
              "TINY = on\n"
              "bad.name = on\nSKIPPED = off\nHELLO = on\nHELLO = on\n"
              "[HELLO]\ngreeting = test\nnumber = 42\nmemory = 64K\nevent_s1_api = off\n");
    CHECK(cfg_load() == 1);
    CHECK(modules_load() == 1);
    CHECK(calls == 1);
    CHECK(modules_count() == 1 && module_at(0)->state == MOD_RUNNING);
#ifdef OMK_DEBUG
    {
        /* a debug build's boot timing: "NAME load+init" of each module, cut to the buffer */
        char t[40], small[8];
        omk_mod *m = module_at(0);

        m->load_ms = 87;
        m->init_ms = 283;
        modules_boot_times(t, sizeof(t));
        CHECK(!strcmp(t, "HELLO 87+283"));
        modules_boot_times(small, sizeof(small));
        CHECK(!strcmp(small, "HELLO 8"));
    }
#endif
    CHECK(!strcmp(nd_owner(), "HELLO"));
    {
        /* after the modules: a running provider is found by anyone, an offer is refused */
        const void *t = 0;

        CHECK(svc_count() == 3 && svc_find(module_at(0), "hello.greet", 1, &t, 0) == 0 && !memcmp(t, svc_tab, sizeof(svc_tab)));
        CHECK(svc_offer(module_at(0), "hello.late", 1, svc_tab, sizeof(svc_tab)) == -3);
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "services: hello.greet 2 (HELLO, 12 bytes)"));
        free((void *)t);
    }
    host_nd_unpacked = 1;                   /* the firmware unpacked its GUI data again: put back by the core loop, once */
    nd_service(5000);
    nd_service(5100);
    CHECK(host_nd_puts == 1 && !host_nd_unpacked);
    {
        /* the step chosen beyond the camera's own: in the module's store at the next pass, the old settings looked at once */
        u32 c = 0;

        CHECK(host_nd_adopts == 1);
        host_nd_choice = 0x0805;
        nd_service(5200);
        CHECK(store_get(module_at(0)->store, 0x4e44, &c, sizeof(c)) == sizeof(c) && c == 0x0805);
        host_nd_choice = 0;                 /* back to one of the camera's */
        nd_service(5300);
        CHECK(store_get(module_at(0)->store, 0x4e44, &c, sizeof(c)) == sizeof(c) && !c && host_nd_adopts == 1);
    }
    {
        /* whole lines for the image: 64 in front of it is not its own block's data, the block ends on a boundary */
        omk_mod *m = module_at(0);
        omk_mem_info mi;
        u32 lines = (m->image_size + m->bss + 63) / 64 * 64;

        mem_info(m->owner, &mi);
        CHECK(lines % 64 == 0 && (((uptr)m->image + lines) & 63) == 0 && mi.used >= lines + 16);
    }
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "module MAGIC: not an OMKit module"));
    CHECK(t && strstr(t, "module NEWAPI: needs a newer core API"));
    CHECK(t && strstr(t, "module COPY: name in the file differs"));
    CHECK(t && strstr(t, "module LONG: file longer than the header says"));
    CHECK(t && strstr(t, "module SHORT: file ends inside"));
    CHECK(t && strstr(t, "module CRC: checksum mismatch"));
    CHECK(t && strstr(t, "module MISSING: no file MODULES"));
    CHECK(t && strstr(t, "module CORE: the name is core's"));
    CHECK(t && strstr(t, "module bad.name: name must be"));
    CHECK(t && strstr(t, "module OTHER: relocation outside the image"));
    CHECK(t && strstr(t, "module TINY: sizes in the header are out of range"));
    CHECK(t && !strstr(t, "SKIPPED"));
    CHECK(t && count(t, "module HELLO 1.0:") == 1);
    CHECK(t && strstr(t, " I HELLO: fake init, greeting test"));
    CHECK(t && strstr(t, " W memory: HELLO wants 100000 bytes, over its limit"));
    CHECK(t && strstr(t, " E memory: HELLO frees "));
    CHECK_DEBUG(t && strstr(t, "TOOLONGNAME.TXT"));
    CHECK(t && strstr(t, "modules: 1 running, 0 failed"));
    free(t);
    t = read_text("HELLO/OUT.TXT");
    CHECK(t && !strcmp(t, "data"));
    free(t);
    /* rejected modules have their memory freed: only HELLO is left in the arena */
    mem_arena(&total, &used, &largest);
    mem_info(module_at(0)->owner, &mi);
    CHECK(mi.used && used == mi.used + SVC_COPY);   /* + core's copy of its service table */
    {
        /* after module_init the copy of the on-demand data is gone (the arena check above): the same bytes come from
         * the module file, opened for the read */
        const omk_api *api = omk_api_get();
        omk_mod *m = module_at(0);
        u32 opens = host_fopens;
        u8 part[8];

        CHECK(m->disk == 0);
        CHECK(api->res_read(m, 2, 1, 4000, part, 8) == 8 && part[0] == 0x63 && part[1] == 0x6a && part[7] == 0x94);
        CHECK(api->res_read(m, 2, 1, 4997, part, 8) == 3 && part[2] == (u8)(4999 * 7 + 3));
        CHECK(host_fopens == opens + 2);
    }
    test_events();

    /* power states (API 5): the handler gets every event with its ctx; registering after module_init is refused */
    modules_power(OMK_POWER_OFF);
    modules_power(OMK_POWER_RESUME);
    modules_power(OMK_POWER_SLEEP);
    modules_power(OMK_POWER_WAKE);
    CHECK(power_seen[OMK_POWER_OFF] == 1 && power_seen[OMK_POWER_RESUME] == 1 && power_seen[OMK_POWER_SLEEP] == 1 &&
          power_seen[OMK_POWER_WAKE] == 1 && power_ctx_ok == 4);
    CHECK(omk_api_get()->on_power(module_at(0), h_power, 0) == -3);

    /* the user picks a profile in the UI: the owner hears it in the core task, once per change */
    CHECK(omk_api_get()->prof_enable(module_at(0), h_prof, 0) == -3);
    host_prof_ui = OMK_PROF_COLOR(3);
    host_prof_seq++;
    prof_service(1000);
    prof_service(1100);
    CHECK(prof_calls == 1 && prof_seen == OMK_PROF_COLOR(3));
    host_prof_ui = OMK_PROF_NONE;
    host_prof_seq++;
    prof_service(1200);
    CHECK(prof_calls == 2 && prof_seen == OMK_PROF_NONE);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK_DEBUG(t && strstr(t, "power: HELLO power-off took ") && strstr(t, "power: HELLO wake took "));
    CHECK(t && strstr(t, "HELLO: on_power only from module_init"));
    CHECK(t && strstr(t, "profiles: 3 colour and 3 monochrome, owned by HELLO; stored picture mode 1"));
    CHECK(t && strstr(t, "profiles: the stored picture mode (5) is not the base one, monochrome profile 2 not applied"));
    CHECK(t && strstr(t, "profiles: the user chose colour 3"));
    free(t);
}

/* module_init returned an error: the module is unloaded, the store closed, the image stays allocated */
static void test_fail(void)
{
    char *t;
    u32 total, used, largest, image;

    fail_rc = 5;
    host_isp_ok = 1;                        /* the module takes the ISP service before it fails ... */
    host_isp_busy = 1;                      /* ... and the driver refuses the first "back to stock" as too soon */
    write_ini("[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    CHECK(modules_load() == 1);
    CHECK(calls == 1 && modules_count() == 1 && module_at(0)->state == MOD_FAILED);
    {                                       /* and its settings never shown */
        const void *table;

        CHECK(!svc_find(module_at(0), OMK_MODSW_SVC, 2, &table, 0) && !((const omk_modsw *)table)->settings(1));
    }
    CHECK(host_draw_dropped == module_at(0));   /* core.draw calls none of its callbacks again */
    CHECK(host_still_dropped == module_at(0));  /* its values are out of the profiles' stills */
    CHECK(host_isp_stock == 1);             /* the ISP service released: stock tables asked for, refused (-2) ... */
    isp_service(1000);
    CHECK(host_isp_stock == 2);             /* ... asked again from the core loop, taken ... */
    isp_service(2000);
    CHECK(host_isp_stock == 2);             /* ... and not again */
    modules_power(OMK_POWER_OFF);           /* the failed module registered a handler: it was dropped */
    CHECK(power_seen[OMK_POWER_OFF] == 0);
    CHECK(host_prof == OMK_PROF_NONE);      /* it owned the profiles: released, the profile it set is off */
    store_service(100000);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "module HELLO: module_init returned 5, unloaded"));
    CHECK(t && strstr(t, "isp: HELLO failed to start, the service is free"));
    CHECK(t && strstr(t, "modules: 0 running, 1 failed"));
    CHECK(t && strstr(t, "services: hello.greet withdrawn (HELLO)") && svc_count() == 2);   /* API 23 */
    CHECK(t && strstr(t, "services: hello.fn withdrawn (HELLO): 1 functions refuse from now on"));
    /* the kept copy: the function in the failed module's image now refuses */
    CHECK(kept_fn && ((int (*)(void))kept_fn[0])() == -3);
    free(t);
    t = read_text("STORE/HELLO.STA");
    CHECK(!t);
    free(t);
    image = (get32(orig + 20) + get32(orig + 24) + 63) / 64 * 64 + 16;    /* whole 64-byte lines and the block header */
    mem_arena(&total, &used, &largest);
    CHECK(used == image + 2 * SVC_COPY);    /* core's copies of the withdrawn tables stay: a finder may hold them (hello.fn's
                                               one word takes a block of the same size) */
}

/* Platform extensions (omk_ext.h): EXT\HELLOX.OMX, built for "om5m2 fw1100", retagged for the host's driver ("host").
 * Loaded before the modules, its firmware calls relocated, its claims and services, refusals, failure */
static unsigned char *ext_orig;
static long ext_len;

/* claim_kind: the kind of its one claim (0: the host word); claim_n: its count as the resource says (0: 1) */
static u32 claim_kind, claim_n, claim_mem;
static u32 ext_crc;                         /* the last ext_variant's */

static void ext_variant(const char *name, const char *tag, u32 ext_api)
{
    unsigned char *b = malloc(ext_len);
    u32 crc;
    char rel[64];

    memcpy(b, ext_orig, ext_len);
    memset(b + 8, 0, 8);
    memcpy(b + 8, name, strlen(name));
    memset(b + 64, 0, 16);
    memcpy(b + 64, tag, strlen(tag));
    memcpy(b + 60, &ext_api, 4);
    {                                       /* HELLOX declares only memory (om5m2's sites are not the host's): its claims
                                               resource gets the host word fake_ext_init claims, the same size */
        u32 image = get32(b + 20), relocs = get32(b + 32), pcrels = get32(b + 56), nres = get32(b + 36), i;
        unsigned char *dir = b + 64 + 16 + image + 4 * (relocs + pcrels), *data = dir + 16 * nres;

        for (i = 0; i < nres; i++)
            if ((get32(dir + 16 * i) & 0xffff) == OMK_RES_CLAIMS && get32(dir + 16 * i + 12) == 4 + sizeof(omx_claim)) {
                omx_claim c;

                u32 n = claim_n ? claim_n : 1;

                memset(&c, 0, sizeof(c));
                c.kind = claim_kind ? claim_kind : HOOK_DECL_WORD;
                c.len = 4;
                c.addr = claim_mem ? claim_mem : HOST_FW_BASE + 0x40;
                memcpy(data + get32(dir + 16 * i + 8) + 4, &c, sizeof(c));
                memcpy(data + get32(dir + 16 * i + 8), &n, 4);
            }
    }
    memset(b + 48, 0, 4);
    crc = crc32_update(0, b, ext_len);
    memcpy(b + 48, &crc, 4);
    ext_crc = crc;
    snprintf(rel, sizeof(rel), "EXT/%s.OMX", name);
    write_bin(rel, b, ext_len);
    free(b);
}

static int ext_fail;
static int (*ext_install)(u32 id) = named_install;   /* hellox.tick's install */
static const void *fn_held;                 /* core's copy of hellox.fn, as a finder keeps it */

static int fake_ext_init(void *entry, const omk_api *api, omk_mod *m, const void *xp)
{
    const omk_ext_api *x = xp;
    u32 image = get32(ext_orig + 20), relocs = get32(ext_orig + 32), pcrels = get32(ext_orig + 56), i, off, exec;
    const unsigned char *body = ext_orig + 64 + 16;
    static const u32 tab[1] = {9};
    int c;

    ext_inits++;
    exec = (u32)(uptr)m->exec;
    CHECK(m->ext && m->state == MOD_LOADING && !strcmp(m->name, "HELLOX"));
    CHECK((u8 *)entry == m->exec + get32(ext_orig + 28));
    CHECK(x->version == HOST_EXT_LEVEL && x->size == sizeof(omk_ext_api));   /* the platform's level */
    {                                       /* the platform's own offers, there before any extension */
        const void *tb;

        CHECK(host_offers == 1 && svc_find(m, "core.draw", 1, &tb, 0) == 0 && tb == host_svc);
        CHECK(api->on_named(m, "host.ui_write", OMK_PH_NOTIFY_AFTER, 0, h_named_before, 0) == 0);
        CHECK(api->on_named(m, "host.ui_write", OMK_PH_REPLACE, 0, h_named_replace, 0) == -2);
    }
    CHECK(relocs > 5 && pcrels == 1);
    for (i = 0; i < relocs; i++) {          /* data and code addresses: + the execution address */
        off = get32(body + image + 4 * i);
        CHECK(get32(m->image + off) == get32(body + off) + exec);
    }
    for (i = 0; i < pcrels; i++) {          /* calls to the firmware: - the execution address */
        off = get32(body + image + 4 * (relocs + i));
        CHECK(off + 4 <= image && get32(m->image + off) == get32(body + off) - exec);
    }
    /* the broker through the table: a claim in its own name, released with the extension when it fails */
    c = x->hook_begin(m);
    CHECK(c >= 0 && x->hook_word(c, HOST_FW_BASE + 0x80, 0, 0x1234) == -1);   /* not declared */
    CHECK(x->hook_region(c, HOST_FW_BASE + 0x60, 8) == -1);                  /* not declared */
    CHECK(x->hook_word(c, HOST_FW_BASE + 0x40, 0, 0x1234) == 0);
    CHECK(x->hook_commit(c) == 0);
    CHECK(host_fw[0x40] == 0x34);
    CHECK(x->hook_release(c) == -3);        /* committed: in until power-off */
    CHECK(x->word_set(c, HOST_FW_BASE + 0x40, 0, 6) == -2 && host_fw[0x40] == 0x34);   /* not what it expects */
    CHECK(x->word_set(c, HOST_FW_BASE + 0x44, 0, 6) == -1);                           /* not the claim's */
    CHECK(x->word_set(c, HOST_FW_BASE + 0x40, 0x1234, 0x1235) == 0 && host_fw[0x40] == 0x35);
    CHECK(x->word_set(c, HOST_FW_BASE + 0x40, 0x1235, 0x1234) == 0);
    {
        int d = x->hook_begin(m);           /* a claim left uncommitted: dropped when ext_init returns */

        CHECK(d >= 0 && x->hook_word(d, HOST_FW_BASE + 0x40, 0x1234, 0x1234) == 0);
    }
    CHECK(x->hook_begin(module_at(0) == m ? 0 : module_at(0)) == -3 || module_at(0) == m);
    CHECK(api->svc_offer(m, "hellox.greet", 1, tab, sizeof(tab)) == 0);
    {                                       /* a table with a function of its image: finders get core's copy */
        static uptr fn_tab[3];
        const void *held;

        fn_tab[0] = 1;
        fn_tab[1] = sizeof(fn_tab);
        fn_tab[2] = (uptr)(m->exec + 4);
        CHECK(api->svc_offer(m, "hellox.fn", 1, fn_tab, sizeof(fn_tab)) == 0);
        CHECK(api->svc_find(m, "hellox.fn", 1, &held, 0) == 0 && held != fn_tab && ((const uptr *)held)[2] == fn_tab[2]);
        fn_held = held;
    }
    /* core's own names: "core." or the platform's ("host"), nothing else */
    CHECK(svc_offer_core("other.x", 1, tab, sizeof(tab)) == -1);
    CHECK(svc_offer_core("core.Bad", 1, tab, sizeof(tab)) == -1);
    {
        u32 id;

        CHECK(ev_declare_drv("other.ev", OMK_PH_NOTIFY_AFTER, 0, &id) == -1);
        CHECK(ev_declare_drv("hostx.ev", OMK_PH_NOTIFY_AFTER, 0, &id) == -1);
    }
    named_ext = m;
    CHECK(x->ev_declare(m, "hellox.tick", OMK_PH_NOTIFY_BEFORE | OMK_PH_REPLACE | OMK_PH_NOTIFY_AFTER, 8, ext_install,
                        &named_id) == 0 && named_id >= OMK_EV_COUNT);
    {
        u32 id;

        CHECK(x->ev_declare(m, "hellox.tick", OMK_PH_REPLACE, 8, 0, &id) == -2);
        CHECK(x->ev_declare(m, "other.tick", OMK_PH_REPLACE, 8, 0, &id) == -1);
        CHECK(x->ev_declare(m, "hellox.big", OMK_PH_REPLACE, 65, 0, &id) == -1);
    }
    {                                       /* core keeps a copy of the name, not the extension's buffer */
        char nm[16] = "hellox.copy";
        u32 id;

        CHECK(x->ev_declare(m, nm, OMK_PH_NOTIFY_AFTER, 0, 0, &id) == 0);
        memcpy(nm, "hellox.gone", 12);
        CHECK(x->ev_declare(m, "hellox.copy", OMK_PH_NOTIFY_AFTER, 0, 0, &id) == -2);
        CHECK(api->on_named(m, "hellox.copy", OMK_PH_NOTIFY_AFTER, 0, h_named_before, 0) == 0);  /* its own, in its init */
    }
    if (off_in_init)
        power_hook(POWER_HOOK_OFF, 1);      /* the lever, while the extension was starting */
    return ext_fail;
}

static void load_ext(const char *path)
{
    FILE *f = fopen(path, "rb");
    char p[512];

    CHECK(f != 0);
    if (!f)
        exit(1);
    fseek(f, 0, SEEK_END);
    ext_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    ext_orig = malloc(ext_len);
    CHECK(fread(ext_orig, 1, ext_len, f) == (size_t)ext_len);
    fclose(f);
    CHECK(get32(ext_orig) == OMX_MAGIC && !memcmp(ext_orig + 64, "om5m2 fw1100", 13));
    snprintf(p, sizeof(p), "%s/EXT", host_dir);
    mkdir(p, 0777);
    ext_call = fake_ext_init;
}

static void test_ext(const char *path)
{
    char *t;

    load_ext(path);
    ext_variant("HELLOX", "host", HOST_EXT_LEVEL | OMX_THIRD_PARTY);   /* built outside OMKit for this level */
    ext_variant("OTHERP", "om5m2 fw1100", 1);                  /* the camera's tag: not this platform */
    ext_variant("NEWX", "host", HOST_EXT_LEVEL + 1);
    write_bin("EXT/HELLO.OMX", orig, orig_len);                 /* a module's file as an extension */
    ext_variant("OLDX", "host", OMK_EXT_MIN - 1);
    claim_kind = 9;                                             /* a kind this core does not know: refused */
    ext_variant("KINDX", "host", HOST_EXT_LEVEL);
    claim_kind = 0;
    claim_n = 0x40000000u;                                      /* a count past the resource (n * size would wrap) */
    ext_variant("MANYX", "host", HOST_EXT_LEVEL);
    claim_n = 0;
    claim_kind = OMX_CLAIM_MEMORY;                              /* a memory limit smaller than its image */
    claim_mem = 64;
    ext_variant("SMALLX", "host", HOST_EXT_LEVEL);
    claim_kind = 0;
    claim_mem = 0;
    ext_mode = 1;
    if (getenv("EXT_OFF") && *getenv("EXT_OFF")) {   /* OMKit's own switch turns the extensions off too */
        write_ini("[extensions]\nHELLOX = on\n[modules]\nenabled = off\n");
        CHECK(cfg_load() == 1);
        CHECK(modules_load() == 1);
        CHECK(ext_inits == 0 && extensions_count() == 0);
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "extensions: none loaded ([modules] enabled = off)"));
        free(t);
        return;
    }
    if (getenv("EXT_ALWAYS") && *getenv("EXT_ALWAYS")) {   /* ... but one set to always; the modules stay out */
        write_ini("[extensions]\nHELLOX = Always\nOTHERP = on\n[modules]\nenabled = off\nHELLO = on\n");
        CHECK(cfg_load() == 1);
        CHECK(cfg_ext_on("HELLOX") == 1 && !cfg_ext_on("OTHERP") && cfg_ext_on("HELLO") == -1);
        CHECK(modules_load() == 1);
        CHECK(ext_inits == 1 && calls == 0 && extensions_count() == 1 && !mod_runs("HELLOX") && !mod_runs("HELLO"));
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "extensions: only those set to always loaded ([modules] enabled = off)"));
        CHECK(t && strstr(t, "modules: disabled in OMKIT.INI") && !strstr(t, "OTHERP"));
        free(t);
        return;
    }
    if (getenv("EXT_POWER") && *getenv("EXT_POWER")) {   /* a power-off while HELLOX starts: the next extension and the
                                               modules are not read until the camera runs again, HELLOX is not started twice */
        u32 now = 1000;

        write_ini("[extensions]\nHELLOX = on\nOTHERP = on\n[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
        CHECK(cfg_load() == 1);
        CHECK(power_service(now) == 1);
        off_in_init = 1;
        CHECK(modules_load() == 0);
        off_in_init = 0;
        CHECK(ext_inits == 1 && calls == 0 && extensions_count() == 1 && modules_load() == 0);
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "extensions: a power-off or a sleep began, the rest loads when the camera runs again"));
        CHECK(t && !strstr(t, "extension OTHERP") && !strstr(t, "extensions: 1 running") && !strstr(t, "module HELLO"));
        free(t);
        CHECK(power_service(now) == 0);
        now += POWER_CANCEL_MS + 1;
        power_service(now);                 /* the power-off does not happen */
        CHECK(power_service(now) == 1);
        CHECK(modules_load() == 1 && ext_inits == 1 && calls == 1 && extensions_count() == 1);
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && count(t, "extension OTHERP: built for another platform or firmware, not loaded") == 1);
        CHECK(t && count(t, "extension HELLOX 1.0:") == 1 && strstr(t, "extensions: 1 running, 0 failed"));
        CHECK(t && strstr(t, "modules: 1 running, 0 failed"));
        free(t);
        return;
    }
    ext_fail = getenv("EXT_FAIL") && *getenv("EXT_FAIL") ? 7 : 0;
    if (ext_fail)
        ext_mode = 2;
    write_ini("[extensions]\nOTHERP = on\nNEWX = on\nOLDX = on\nKINDX = on\nMANYX = on\nSMALLX = on\nHELLOX = on\n"
              "HELLO = on\nOFFX = off\n"
              "[modules]\nHELLO = on\nHELLOX = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    CHECK(modules_load() == 1);
    CHECK(ext_inits == 1 && ext_seen_mod == 1 && calls == 1);   /* the extension's init before the module's */
    CHECK(extensions_count() == 1);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "extension OTHERP: built for another platform or firmware, not loaded"));
    CHECK(t && strstr(t, "extension NEWX: needs a newer extension API level of this platform, not loaded"));
    CHECK(t && strstr(t, "extension OLDX: has no extension API level, not loaded"));
    CHECK(t && strstr(t, "extension KINDX: its claims resource has a kind this core does not know, not loaded"));
    CHECK(t && strstr(t, "extension MANYX: its claims resource is damaged, not loaded"));
    CHECK(t && strstr(t, "extension SMALLX: its image alone is larger than the memory it declares, not loaded"));
    CHECK(t && strstr(t, "extension HELLOX: third-party (built outside OMKit), extension API level 2 of host"));
    CHECK(t && strstr(t, "services: core.draw 1 (core, 8 bytes)"));
    CHECK(t && strstr(t, "extension HELLO: not an OMKit extension or unknown format, not loaded"));
    CHECK(t && strstr(t, "module HELLOX: the name is an extension's already, not loaded"));
    CHECK(t && !strstr(t, "OFFX"));
    if (!ext_fail) {
        CHECK(module_at(0)->ext && module_at(0)->state == MOD_RUNNING);
        CHECK(t && strstr(t, "extensions: 1 running, 0 failed") && strstr(t, "hooks: HELLOX: 1 sites"));
        CHECK(t && strstr(t, "modules: 1 running, 0 failed"));
        CHECK(t && strstr(t, "services: hellox.greet 1 (HELLOX, 4 bytes)"));
        CHECK(host_fw[0x40] == 0x34);
        CHECK(named_installs == 1);
        {
            u32 d[2] = {3, 0};
            omk_ev_pictmode_check pm = {1, 1};

            CHECK(ev_raise(named_ext, named_id, d, named_orig_fn, 0) == 1 && named_orig == 1 && d[1] == 77);
            CHECK(named_seen == 3 && d[0] == 3);      /* the notification got a copy */
            d[0] = 5;
            d[1] = 0;
            CHECK(ev_raise(named_ext, named_id, d, named_orig_fn, 0) == 0 && named_orig == 1 && d[1] == 0);
            CHECK(ev_raise(module_at(1), named_id, d, named_orig_fn, 0) == 1 && named_orig == 2);   /* not its own */
            CHECK(ev_raise(named_ext, named_id, d, 0, 0) == -1);               /* no original to call */
            host_cpu = 1;                                   /* CPU 1: the original alone, no handler */
            d[0] = 3;
            d[1] = 0;
            named_seen = 0;
            CHECK(ev_raise(named_ext, named_id, d, named_orig_fn, 0) == 1 && named_orig == 3 && d[1] == 77 && !named_seen);
            host_cpu = 0;
            (void)pm;
        }
        CHECK(t && strstr(t, "event hellox.tick: hook installed, 2 handlers"));
    } else {                                /* failed after its commit: the claim stays in (a CPU may be inside it), with its
                                               memory; its service is gone before the module */
        CHECK(module_at(0)->state == MOD_FAILED);
        CHECK(t && strstr(t, "extension HELLOX: ext_init returned 7, unloaded"));
        CHECK(t && strstr(t, "extension HELLOX: 1 committed claim stay in until power-off, with its memory"));
        CHECK(t && strstr(t, "extensions: 0 running, 1 failed") && strstr(t, "hooks: HELLOX: 1 sites"));
        CHECK(t && strstr(t, "services: hellox.greet withdrawn (HELLOX)"));
        {
            const void *tb;

            CHECK(host_fw[0x40] == 0x34 && svc_find(module_at(1), "hellox.greet", 0, &tb, 0) == -1);
            /* the kept copy: its function refuses, version and size stay */
            CHECK(fn_held && ((const uptr *)fn_held)[0] == 1 && ((const uptr *)fn_held)[2] != (uptr)(module_at(0)->exec + 4));
            CHECK(fn_held && ((int (*)(void))((const uptr *)fn_held)[2])() == -3);
            CHECK(t && strstr(t, "services: hellox.fn withdrawn (HELLOX): 1 functions refuse from now on"));
        }
    }
    free(t);
}

/* The start record (module.c, safe mode), in core's store CORE key 8: one power-on a mode, in one folder.
 * rec1 - the last start stopped in HELLO: tried again, the strike forgotten once the camera runs; rec2 - the second, with
 * a stop in another file between the two: HELLO off, not loaded; rec3 - off at every start, said; rec4 - a new HELLO
 * (another CRC): loaded again; rec5 - stopped twice in core's event hooks: those off, the modules load; rec6 - a
 * power-off cut the start short: not a stop; rec7 - a record of another core: started again; rec8 - the safe key: nothing
 * loads, every "off" forgotten; rec9 - a power-off whose gate gives up while HELLO starts: the run's end is on the card,
 * and the load that goes on later asks for the key and judges the record no second time.
 * recx1 - an extension stopped twice: off, HELLO loads; recx2 - an extension's install is its own step */
typedef struct {
    char name[8];
    u32 crc;
} rec_file_t;
typedef struct {
    u32 core, state;
    rec_file_t now, strike[4], off[4];
} rec_t;

static u32 rec_core(void)
{
    static const char id[] = CORE_VERSION " " CORE_KIND " " CORE_BUILD;

    return crc32_update(0, id, sizeof(id) - 1);
}

static void rec_put(const char *now, const char *strike, u32 crc)
{
    rec_t r;

    memset(&r, 0, sizeof(r));
    r.core = rec_core();
    r.state = 1;                            /* starting */
    memcpy(r.now.name, now, strlen(now));
    r.now.crc = crc;
    if (strike) {                           /* another file's stop first: each has a strike of its own */
        memcpy(r.strike[0].name, "OTHER", 5);
        r.strike[0].crc = 7;
        memcpy(r.strike[1].name, strike, strlen(strike));
        r.strike[1].crc = crc;
    }
    CHECK(store_set(core_store_handle(), 8, &r, sizeof(r), OMK_STORE_PERSIST) == 0);
}

static int rec_named(const rec_file_t *f, const char *name)
{
    return !strncmp(f->name, name, 8);
}

static rec_t rec_now(void)
{
    rec_t r;

    memset(&r, 0, sizeof(r));
    CHECK(store_get(core_store_handle(), 8, &r, sizeof(r)) == (int)sizeof(r));
    return r;
}

static u32 rec_seq(void)
{
    u32 keys, used, seq;

    store_info(core_store_handle(), &keys, &used, &seq);
    return seq;
}

static u32 cut_seq;

/* The lever while a module starts, and the camera at its card-off gate before module_init is back */
static void rec_cut(void)
{
    rec_t r = rec_now();

    CHECK(r.state == 1 && rec_named(&r.now, "HELLO"));
    cut_seq = rec_seq();
    power_hook(POWER_HOOK_OFF, 1);
    power_hook(POWER_HOOK_CARD_OFF, 0);
    CHECK(host_ended == 1 && rec_seq() == cut_seq + 1);     /* the mark, and on the card */
}

static void rec_hung(void)                 /* the init waits for ever, the user turns the lever after 20 s */
{
    cut_seq = rec_seq();
    host_ticks += 20000000;
    power_hook(POWER_HOOK_OFF, 1);
    power_hook(POWER_HOOK_CARD_OFF, 0);
    CHECK(host_ended == 0 && rec_seq() == cut_seq);
}

static void test_rec(const char *mode)
{
    u32 crc = get32(orig + 48);
    rec_t r;
    char *t;

    host_core_store = 1;                    /* core's store open, as main.c has it */
    host_prev_ended = 0;                    /* the last run did not end with a power-off */
    write_ini("[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    if (!strcmp(mode, "rec1"))
        rec_put("HELLO", 0, crc);
    else if (!strcmp(mode, "rec2"))
        rec_put("HELLO", "HELLO", crc);
    else if (!strcmp(mode, "rec4")) {
        unsigned char *b = malloc(orig_len);  /* the same module, one byte of its header changed: a new version */

        memcpy(b, orig, orig_len);
        b[16] ^= 1;                         /* its minor version */
        memset(b + 48, 0, 4);
        crc = crc32_update(0, b, orig_len);
        memcpy(b + 48, &crc, 4);
        write_bin("MODULES/HELLO.OMM", b, orig_len);
        free(b);
    } else if (!strcmp(mode, "rec5"))
        rec_put("*", "*", 0);
    else if (!strcmp(mode, "rec6")) {
        rec_put("HELLO", "HELLO", crc);
        host_prev_ended = 1;
    } else if (!strcmp(mode, "rec7")) {
        rec_put("HELLO", "HELLO", crc);
        r = rec_now();
        r.core = 1;                         /* written by another core */
        CHECK(store_set(core_store_handle(), 8, &r, sizeof(r), OMK_STORE_PERSIST) == 0);
    } else if (!strcmp(mode, "rec8")) {
        rec_put("HELLO", "HELLO", crc);
        r = rec_now();
        memcpy(r.off[0].name, "HELLO", 6);
        r.off[0].crc = crc;
        CHECK(store_set(core_store_handle(), 8, &r, sizeof(r), OMK_STORE_PERSIST) == 0);
        host_safe = 1;
    } else if (!strncmp(mode, "rec9", 4)) {
        u32 now = 1000;

        CHECK(power_service(now) == 1);
        in_init = mode[4] ? rec_hung : rec_cut;
        CHECK(modules_load() == 0 && calls == 1);   /* the rest waits for a camera that runs again */
        in_init = 0;
        CHECK(modules_load() == 0 && calls == 1);
        CHECK(rec_seq() == cut_seq + !mode[4]);    /* no write of core's own once the power-off began */
        CHECK(host_safe_asked == 1);
        return;
    }
    CHECK(modules_load() == 1 && host_safe_asked == 1);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    r = rec_now();
    if (strcmp(mode, "rec2") && strcmp(mode, "rec3") && strcmp(mode, "rec5") && strcmp(mode, "rec8")) {
        CHECK(r.state == 1 && rec_named(&r.now, "*") && host_installs[OMK_EV_PICTMODE_CHECK] == 1);
        mod_start_done();                   /* main.c, past "ready" */
        r = rec_now();
        CHECK(r.state == 2 && !r.now.name[0] && !r.strike[0].name[0]);
    }
    if (!strcmp(mode, "rec1")) {
        CHECK(t && strstr(t, "start record: the last start stopped in HELLO: tried again"));
        CHECK(calls == 1 && module_at(0)->state == MOD_RUNNING);
        CHECK(!r.off[0].name[0]);
    } else if (!strcmp(mode, "rec2")) {
        CHECK(t && strstr(t, "start record: a second start stopped in HELLO: off from now on"));
        CHECK(t && strstr(t, "module HELLO: off (the start record), not loaded"));
        CHECK(calls == 0 && modules_count() == 0);
        CHECK(rec_named(&r.off[0], "HELLO") && r.off[0].crc == crc);
        CHECK(rec_named(&r.strike[0], "OTHER") && !r.strike[1].name[0]);   /* the other file's strike stays */
    } else if (!strcmp(mode, "rec3")) {
        CHECK(t && strstr(t, "start record: HELLO is off: two starts stopped in it"));
        CHECK(calls == 0 && rec_named(&r.off[0], "HELLO"));
    } else if (!strcmp(mode, "rec4")) {
        CHECK(calls == 1 && module_at(0)->state == MOD_RUNNING);   /* a new file: tried again */
        CHECK(rec_named(&r.off[0], "HELLO"));   /* the old file's entry stays */
    } else if (!strcmp(mode, "rec5")) {
        CHECK(t && strstr(t, "start record: a second start stopped in core's event hooks: off from now on"));
        CHECK(calls == 1 && module_at(0)->state == MOD_RUNNING);   /* the modules load, without core's hooks */
        CHECK(rec_named(&r.off[0], "*"));
        CHECK(host_installs[OMK_EV_PICTMODE_CHECK] == 0 && host_installs[OMK_EV_S1_API] == 0);
        CHECK(t && strstr(t, "event pictmode_check: hook not installed (off by the start record)"));
    } else if (!strcmp(mode, "rec6")) {
        CHECK(t && strstr(t, "the last start was cut short by a power-off, not a stop"));
        CHECK(calls == 1 && !r.off[0].name[0]);
    } else if (!strcmp(mode, "rec7")) {
        CHECK(t && strstr(t, "start record: written by another core, started again"));
        CHECK(calls == 1 && r.core == rec_core() && !r.off[0].name[0]);
    } else if (!strcmp(mode, "rec8")) {
        CHECK(t && strstr(t, "safe mode (the platform's safe key held at start): no extension or module loads"));
        CHECK(t && strstr(t, "start record: HELLO is on again (the safe key)"));
        CHECK(t && strstr(t, "modules: none loaded this start (safe mode)"));
        CHECK(calls == 0 && !r.off[0].name[0] && r.state == 0 && host_offers == 0);
    }
    free(t);
}

static int install_step(u32 id)
{
    rec_t r = rec_now();

    CHECK(r.state == 1 && rec_named(&r.now, "HELLOX"));
    return named_install(id);
}

static void test_rec_ext(const char *mode, const char *path)
{
    char *t;
    rec_t r;
    int off = !strcmp(mode, "recx1");

    load_ext(path);
    ext_variant("HELLOX", "host", HOST_EXT_LEVEL);
    host_core_store = 1;
    host_prev_ended = 0;
    ext_mode = off ? 2 : 1;
    ext_install = install_step;
    write_ini("[extensions]\nHELLOX = on\n[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    if (off)
        rec_put("HELLOX", "HELLOX", ext_crc);
    CHECK(modules_load() == 1 && calls == 1);
    CHECK(ext_inits == !off && named_installs == !off);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    r = rec_now();
    if (off) {
        CHECK(t && strstr(t, "extension HELLOX: off (the start record), not loaded"));
        CHECK(rec_named(&r.off[0], "HELLOX") && r.off[0].crc == ext_crc);
    } else {
        CHECK(t && strstr(t, "event hellox.tick: hook installed, 2 handlers"));
        CHECK(!r.off[0].name[0] && r.state == 1);
    }
    free(t);
}

/* The names core keeps for itself (module.c core_names): refused before the file is read, the others load */
static void test_names(void)
{
    char *t;

    write_bin("MODULES/GRAIN.OMM", orig, orig_len);         /* on the card: the name alone refuses it */
    write_bin("MODULES/HOST.OMM", orig, orig_len);          /* the platform driver's name ("host"): refused too */
    write_ini("[modules]\nGRAIN = on\nHELLO = on\nDsp = on\nLOG = on\nCORE = on\nExt = on\nHost = on\n"
              "[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    CHECK(modules_load() == 1);
    CHECK(calls == 1 && modules_count() == 1 && module_at(0)->state == MOD_RUNNING);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "module GRAIN: the name is core's (its folder, INI section or store) or its platform driver's, not loaded"));
    CHECK(t && strstr(t, "module DSP: the name is core's"));
    CHECK(t && strstr(t, "module HOST: the name is core's"));
    CHECK(t && strstr(t, "module LOG: the name is core's"));
    CHECK(t && strstr(t, "module CORE: the name is core's"));
    CHECK(t && strstr(t, "module EXT: the name is core's"));
    CHECK(t && !strstr(t, "module GRAIN 1.0") && !strstr(t, "MODULES\\GRAIN.OMM"));
    CHECK(t && strstr(t, "modules: 1 running, 0 failed"));
    free(t);
    /* core's own names: "core." or the platform's ("host"), nothing else */
    CHECK(svc_core_name_ok("core.draw") && svc_core_name_ok("host.ui_write"));
    CHECK(!svc_core_name_ok("core.") && !svc_core_name_ok("om5m2.x") && !svc_core_name_ok("hello.x") &&
          !svc_core_name_ok("core.Bad") && !svc_core_name_ok(0));
}

/* A power-off begins while the first module starts: the rest is not read until the camera runs again */
static void test_power(void)
{
    char *t;
    u32 now = 1000;

    write_ini("[modules]\nHELLO = on\nCRC = on\n[HELLO]\ngreeting = test\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    CHECK(power_service(now) == 1);
    off_in_init = 1;
    CHECK(modules_load() == 0);
    off_in_init = 0;
    CHECK(calls == 1 && modules_count() == 1 && module_at(0)->state == MOD_RUNNING);
    CHECK(host_installs[OMK_EV_PICTMODE_CHECK] == 0);       /* the event hooks wait for the rest */
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "modules: a power-off or a sleep began, the rest loads when the camera runs again"));
    CHECK(t && !strstr(t, "module CRC") && !strstr(t, "modules: 1 running"));
    free(t);
    CHECK(power_service(now) == 0);         /* the core loop acknowledges the power-off ... */
    CHECK(power_seen[OMK_POWER_OFF] == 1);  /* ... and the module that did start hears of it */
    now += POWER_CANCEL_MS + 1;
    power_service(now);                     /* ... which does not happen */
    CHECK(power_service(now) == 1 && power_seen[OMK_POWER_RESUME] == 1);
    CHECK(modules_load() == 1);
    CHECK(calls == 1 && modules_count() == 1);              /* HELLO is not started twice */
    CHECK(host_installs[OMK_EV_PICTMODE_CHECK] == 1);
    log_flush();
    t = read_text("LOG/CORE.LOG");
    CHECK(t && strstr(t, "module CRC: checksum mismatch") && strstr(t, "modules: 1 running, 0 failed"));
    CHECK(t && count(t, "module HELLO 1.0:") == 1);
    {                                       /* the real file's res/settings.txt: no line in this OMKIT.INI */
        const void *table;
        omk_modsw_setting s;

        CHECK(!svc_find(module_at(0), OMK_MODSW_SVC, OMK_MODSW_VERSION, &table, 0));
        CHECK(((const omk_modsw *)table)->settings(1) == 1 && !((const omk_modsw *)table)->setting(1, 0, &s));
        CHECK(!strcmp(s.key, "greet") && !strcmp(s.label, "Greet in log") && s.on && s.fixed == OMK_MODSW_NO_LINE);
        CHECK(t && strstr(t, "write \"greet = on\" in [HELLO] of OMKIT.INI"));
    }
    free(t);

    /* card_busy (API 19) answers 1 in a half-press too, as core's own writes wait: by what the core loop saw at its
     * last pass (power_writes_wait), not by a read of its own */
    CHECK(omk_api_get()->card_busy() == 0);
    host_ui_state = DRV_UI_HALF;
    CHECK(omk_api_get()->card_busy() == 0);                 /* not seen by a pass yet */
    CHECK(power_writes_wait(now += 250) == 1 && omk_api_get()->card_busy() == 1);
    host_ui_state = 0;                                      /* released: the 0.5 s after it held as well */
    CHECK(power_writes_wait(now += 250) == 1 && omk_api_get()->card_busy() == 1);
    CHECK(power_writes_wait(now += 600) == 0 && omk_api_get()->card_busy() == 0);
}

/* The last run's profile from core's start (prof_boot, prof_loaded), one power-on each: prof1 - remembered from the owner's
 * prof_set, with its name; prof2 - its owner off in OMKIT.INI, then every module off: not set, kept; prof3 - the lever off
 * again already: not set, kept; prof4 - the owner on: set before any module; its file is gone: back to the camera's own
 * at the end of the loading, forgotten, the hooks kept; prof5 - nothing left to set */
static void test_prof(const char *mode)
{
    static const char on[] = "[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n";
    omk_store *st;
    char *t, p[512];
    u32 n;

    omk_dir(STORE_DIR);
    st = store_open("CORE", 256);
    CHECK(st != 0);
    host_prof_base = 1;
    write_ini(strcmp(mode, "prof2") ? on : "[modules]\nHELLO = off\n");
    CHECK(cfg_load() == 1);
    host_power_pending = !strcmp(mode, "prof3");
    prof_boot(st);
    if (!strcmp(mode, "prof1")) {
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE && !prof_keeps());   /* nothing remembered yet */
        CHECK(modules_load() == 1 && calls == 1 && prof_get() == OMK_PROF_MONO(2));
        prof_service(5000);
    } else if (!strcmp(mode, "prof2")) {
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE && !prof_keeps());
        write_ini("[modules]\nenabled = off\nHELLO = on\n");
        CHECK(cfg_load() == 1);
        prof_boot(st);
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE);
        write_ini("[modules]\nenabled = off\n[extensions]\nHELLO = on\n");
        CHECK(cfg_load() == 1);
        prof_boot(st);
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE);
        prof_service(5000);
        CHECK(host_prof_services == 0);
        write_ini("[modules]\nenabled = off\n[extensions]\nHELLO = always\n");    /* an owner that loads all the same */
        CHECK(cfg_load() == 1);
        prof_boot(st);
        CHECK(host_prof_installs == 1 && prof_get() == OMK_PROF_MONO(2));
    } else if (!strcmp(mode, "prof3") || !strcmp(mode, "prof5")) {
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE);
    } else {
        CHECK(host_prof_installs == 1 && prof_get() == OMK_PROF_MONO(2));   /* before any module */
        snprintf(p, sizeof(p), "%s/MODULES/HELLO.OMM", host_dir);
        CHECK(remove(p) == 0);
        CHECK(modules_load() == 1 && calls == 0);
        CHECK(prof_get() == OMK_PROF_NONE && !prof_owned() && prof_keeps());
        n = host_prof_services;
        prof_service(5000);
        prof_service(5100);
        prof_service(6100);
        CHECK(host_prof_services == n + 2);     /* once a second, without an owner */
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "profiles: HELLO is off in OMKIT.INI, the last run's monochrome profile 2 not set at the start"));
        CHECK(t && strstr(t, "profiles: a power-off under way, the last run's profile not set at the start"));
        CHECK(t && strstr(t, "monochrome profile 2 in force from the start, until its owner HELLO takes the service"));
        CHECK(t && strstr(t, "profiles: no module took the profiles service: the last run's monochrome profile 2 forgotten"));
        free(t);
    }
    log_flush();
    store_save_now(st);
}

/* The safe key, the start record and the last run's profile, one power-on each: psafe1 - the owner's profile remembered;
 * psafe2 - the key reported only after prof_boot: the profile taken back before anything loads, still in the store; psafe3 -
 * the key there when main.c asks: no hook, no profile; psafe4 - without the key: in force from the start again, the UI told
 * of it only once its sign is set; psafe5 - the last start stopped in it: tried again; psafe6 - the second: not set, its
 * owner sets it; psafe7 - still off; the key brings it back; psafe8 - the owner's init fails: forgotten */
extern int host_prof_hidden, host_pic_fresh;
static int psafe_init_rc;

static int psafe_init(void *entry, const omk_api *api, omk_mod *m)
{
    int rc = fake_init(entry, api, m);
    u32 w, h;
    static u8 pixels[4096];

    host_pic_fresh = 1;                     /* first sets, as at a start */
    CHECK(host_prof_hidden == 1);
    CHECK(prof_picture_size(OMK_PIC_SHOOT(OMK_PROF_MONO(2), 0), &w, &h) == 0);
    CHECK(prof_picture(m, OMK_PIC_SHOOT(OMK_PROF_MONO(1), 0), w, h, pixels) == 0 && host_prof_hidden == 1);
    CHECK(prof_picture(m, OMK_PIC_SHOOT(OMK_PROF_MONO(2), 0), w, h, pixels) == 0 && host_prof_hidden == 0);
    return psafe_init_rc ? psafe_init_rc : rc;
}

static void test_prof_safe(const char *mode)
{
    static const rec_t none;
    omk_store *st;
    char *t;
    rec_t r;

    host_core_store = 1;
    st = core_store_handle();
    CHECK(st != 0);
    host_prof_base = 1;
    host_prev_ended = 1;
    write_ini("[modules]\nHELLO = on\n[HELLO]\nnumber = 42\nmemory = 64K\n");
    CHECK(cfg_load() == 1);
    if (!strcmp(mode, "psafe5"))
        rec_put("*PROF", 0, 0);
    else if (!strcmp(mode, "psafe6"))
        rec_put("*PROF", "*PROF", 0);
    if (!strcmp(mode, "psafe5") || !strcmp(mode, "psafe6"))
        host_prev_ended = 0;
    host_safe = !strcmp(mode, "psafe3");
    if (!mod_start_safe())                  /* as main.c */
        prof_boot(st);
    r = none;
    store_get(st, 8, &r, sizeof(r));
    if (!strcmp(mode, "psafe1")) {
        CHECK(modules_load() == 1 && calls == 1 && prof_get() == OMK_PROF_MONO(2));
        prof_service(5000);
    } else if (!strcmp(mode, "psafe2")) {
        CHECK(host_prof_installs == 1 && prof_get() == OMK_PROF_MONO(2) && r.state == 1 && rec_named(&r.now, "*PROF"));
        host_safe = 1;
        CHECK(modules_load() == 1 && calls == 0);
        CHECK(prof_get() == OMK_PROF_NONE && !prof_owned() && !host_prof_hidden);
        r = rec_now();
        CHECK(r.state == 0 && !r.now.name[0]);      /* the step it was in is no stop at the next start */
        prof_service(5000);
        CHECK(prof_get() == OMK_PROF_NONE);
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "profiles: safe mode: the last run's monochrome profile 2 taken back, kept for the next start"));
        CHECK(t && !strstr(t, "forgotten"));
        free(t);
    } else if (!strcmp(mode, "psafe3")) {
        CHECK(modules_load() == 1 && calls == 0 && host_safe_asked == 1);
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE && !prof_keeps());
        prof_service(5000);
        CHECK(host_prof_services == 0);
    } else if (!strcmp(mode, "psafe4") || !strcmp(mode, "psafe5")) {
        CHECK(host_prof_installs == 1 && prof_get() == OMK_PROF_MONO(2) && host_prof_hidden == 1);
        CHECK(rec_named(&r.now, "*PROF") && rec_named(&r.strike[0], mode[5] == '5' ? "*PROF" : ""));
        module_call = psafe_init;
        CHECK(modules_load() == 1 && calls == 1 && prof_get() == OMK_PROF_MONO(2) && !host_prof_hidden);
    } else if (!strcmp(mode, "psafe6")) {
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE && rec_named(&r.off[0], "*PROF"));
        CHECK(modules_load() == 1 && calls == 1 && prof_get() == OMK_PROF_MONO(2));    /* its owner sets it as ever */
        log_flush();
        t = read_text("LOG/CORE.LOG");
        CHECK(t && strstr(t, "a second start stopped in the last run's profile at the start: off from now on"));
        CHECK(t && strstr(t, "profiles: the last run's monochrome profile 2 not set at the start (the start record)"));
        free(t);
    } else if (!strcmp(mode, "psafe7")) {
        CHECK(host_prof_installs == 0 && prof_get() == OMK_PROF_NONE);
        host_safe = 1;
        CHECK(modules_load() == 1 && calls == 0);
        r = rec_now();
        CHECK(!r.off[0].name[0]);
    } else {
        CHECK(host_prof_installs == 1 && prof_get() == OMK_PROF_MONO(2));
        module_call = psafe_init;
        psafe_init_rc = 5;
        CHECK(modules_load() == 1 && prof_get() == OMK_PROF_NONE && !prof_owned() && !host_prof_hidden);
        CHECK(store_get(st, 7, &r, sizeof(r)) <= 0);
    }
    log_flush();
    store_save_now(st);
}

int main(int argc, char **argv)
{
    FILE *f;

    if (argc < 4)
        return 2;
    host_dir = argv[1];
    f = fopen(argv[2], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    orig_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    orig = malloc(orig_len);
    fread(orig, 1, orig_len, f);
    fclose(f);
    prepare();
    mem_init();
    log_setup(1, OMK_LOG_DEBUG);
    module_call = fake_init;
    if (!strcmp(argv[3], "load"))
        test_load();
    else if (!strcmp(argv[3], "power"))
        test_power();
    else if (!strncmp(argv[3], "recx", 4) && argc > 4)
        test_rec_ext(argv[3], argv[4]);
    else if (!strncmp(argv[3], "rec", 3))
        test_rec(argv[3]);
    else if (!strcmp(argv[3], "names"))
        test_names();
    else if (!strncmp(argv[3], "psafe", 5))
        test_prof_safe(argv[3]);
    else if (!strncmp(argv[3], "prof", 4))
        test_prof(argv[3]);
    else if (!strcmp(argv[3], "ext") && argc > 4)
        test_ext(argv[4]);
    else
        test_fail();
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
