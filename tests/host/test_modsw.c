/* The service "core.modules" (modsw.c) over ini.c and cfg.c on the fake card: its rows, when a choice is saved, what the
 * page is told when it cannot be, and the last save of a power-off with the power cut at every write of it. */
#include "fakecard.h"
#include "omk_mod.h"
#include "omk_modsw.h"
#include "omk_power.h"
#include "omk_svc.h"

static const omk_modsw *svc;
static int locked, mounted = 1, card_ok = 1;
#ifdef OMK_DEBUG
static int writes = 1;                       /* [debug] card_writes */
int core_card_ok(void) { return writes; }
#endif
static u32 clock_ms = 5000;

int svc_offer_core(const char *name, u32 version, const void *table, u32 size)
{
    CHECK(!strcmp(name, OMK_MODSW_SVC) && version == 2 && size == sizeof(omk_modsw));
    svc = table;
    return 0;
}
u32 drv_lock(void) { if (locked++) abort(); return 0; }
void drv_unlock(u32 st) { (void)st; if (--locked) abort(); }
int drv_card_mounted(void) { return mounted; }
int power_card_ok(void) { return card_ok; }
u32 omk_ms(void) { return clock_ms; }
u32 drv_ticks(void) { return 0; }
static int fail_at_many;
int mod_runs(const char *name) { return !strcmp(name, "CREATPRF"); }

static const char ini[] = "; mine\r\n[core]\r\nlog = on\r\n[modules]\r\nenabled = on\r\nhello = off\r\nCREATPRF = on\r\n"
                          "HELLO = no \r\nLIVEND = off\r\n[HELLO]\r\nx = 1\r\n";
enum { ALL, HELLO, CREATPRF, LIVEND };

static void put_ini(const char *text)
{
    memset(sh->files, 0, sizeof(sh->files));
    put("OMKIT.INI", text, (u32)strlen(text));
}

static void open_svc(void)
{
    CHECK(cfg_load() == 1);
    modsw_offer();
}

/* A module that runs, with this settings resource */
static void runs(const char *name, const void *res, u32 size, u32 flags)
{
    static omk_mod m[MOD_MAX];
    static omm_res dir[MOD_MAX];
    static u32 n;

    strcpy(m[n].name, name);
    dir[n].type = OMK_RES_SETTINGS, dir[n].size = size, dir[n].flags = (u16)flags;
    m[n].dir = &dir[n], m[n].res_count = 1;
    m[n].res = (u8 *)res;
    modsw_module(&m[n++]);
}

typedef struct {
    u16 version, count;
    omm_setting s[OMM_SETS];
} set_res;
#define SET(k, l, d) {OMM_SET_SWITCH, d, 0, 0, k, l}
#define RES_SIZE(n) (4 + (n) * (u32)sizeof(omm_setting))

static int set_on(u32 i, u32 j)
{
    omk_modsw_setting s;

    return svc->setting(i, j, &s) ? -1 : s.on;
}

static int on(u32 i)
{
    omk_modsw_row r;

    return svc->row(i, &r) ? -1 : r.on;
}

static u32 state(void)
{
    u32 v = 0xffffffff;

    CHECK(!svc->state(&v));
    return v;
}

static u32 block(void) { return OMK_MODSW_BLOCK(state()); }
static u32 news(void) { return OMK_MODSW_NEWS(state()); }
static int pending(void) { return !!(state() & OMK_MODSW_PENDING); }
static int is_failed(void) { return !!(state() & OMK_MODSW_FAILED); }
static int has(const char *line) { struct file *f = find("OMKIT.INI"); return f && strstr((char *)f->data, line); }

/* The service loop for this long, a pass each 250 ms. The passes until the card changed, or 0 */
static u32 run(u32 ms)
{
    u32 i, was = (u32)sh->writes, at = 0;

    for (i = 1; i <= ms / 250; i++) {
        clock_ms += 250;
        modsw_service(clock_ms);
        if (!at && (u32)sh->writes != was)
            at = i;
    }
    return at;
}

static void rows(void)
{
    omk_modsw_row r;
    const char *why = ini;

    put_ini(ini);
    open_svc();
    CHECK(svc->count() == 4 && svc->why(&why) == -1 && why == ini && !state());
    CHECK(!svc->row(ALL, &r) && !strcmp(r.name, "ENABLED") && r.on && r.start && !r.fixed && !r.runs);
    CHECK(!svc->row(HELLO, &r) && !strcmp(r.name, "HELLO") && !r.on && !r.start && !r.runs);
    CHECK(!svc->row(CREATPRF, &r) && !strcmp(r.name, "CREATPRF") && r.on && r.runs);
    CHECK(svc->row(4, &r) == -1 && svc->set(4, 1) == -1);
    CHECK(!svc->set(HELLO, 7) && on(HELLO) == 1 && !svc->row(HELLO, &r) && !r.start);
    CHECK(pending() && !is_failed());
}

static void no_rows(void)
{
    static const char *const texts[] = {
        "[modules]\nHELLO = on\nwhat\n", "[modules]\nHELLO = maybe\n", "[modules]\nSTORE = on\n", "[modules]\na-b = on\n",
        "[modules]\nA=1\nB=1\nC=1\nD=1\nE=1\nF=1\nG=1\nH=1\nI=1\nJ=1\nK=1\nL=1\nM=1\nN=1\nO=1\nP=1\nQ=1\n",
    };
    static int i;

    for (i = 0; i < 5; i++) {
        const char *why = 0;
        pid_t p;
        int st;

        fflush(stdout);
        if (!(p = fork())) {
            put_ini(texts[i]);
            open_svc();
            CHECK(!svc->count() && !svc->why(&why) && why && *why && svc->set(0, 0) == -1);
            CHECK(!run(20000));
            modsw_save_now();
            CHECK(!sh->writes);
            exit(failed != 0);
        }
        waitpid(p, &st, 0);
        CHECK(!st);
    }
}

static const char sets_ini[] = "[modules]\r\nenabled = on\r\nHELLO = on\r\nCREATPRF = on\r\nLIVEND = off\r\n[hello]\r\nGreet = on\r\n"
                               "odd = maybe\r\n[CREATPRF]\r\ngreet = off\r\n[HELLO]\r\ngreet = off \r\nb = yes\r\n";
enum { S_HELLO = 1, S_CREATPRF, S_LIVEND };
static const set_res two = {1, 5, {SET("greet", "Greet in log", 1), SET("b", "B", 0), {7, 1, 9, 0, "later", "A later kind"},
                                   SET("odd", "Odd", 1), SET("none", "No line", 1)}};
static const set_res one_set = {1, 1, {SET("greet", "Greet", 1)}};

static void settings(void)
{
    omk_modsw_setting s;

    put_ini(sets_ini);
    open_svc();
    CHECK(!svc->settings(S_HELLO) && !svc->settings(0) && svc->settings(4) == -1 && svc->setting(S_HELLO, 0, &s) == -1);
    runs("HELLO", &two, RES_SIZE(5), 0);
    runs("CREATPRF", &one_set, RES_SIZE(1), 0);
    CHECK(svc->settings(S_HELLO) == 4 && svc->settings(S_CREATPRF) == 1 && !svc->settings(S_LIVEND) && !svc->settings(0) && news() == 5);
    CHECK(!svc->setting(S_HELLO, 0, &s) && !strcmp(s.key, "greet") && !strcmp(s.label, "Greet in log") && !s.on && !s.start && !s.fixed);
    CHECK(!svc->setting(S_HELLO, 1, &s) && !strcmp(s.key, "b") && s.on && !s.fixed);    /* the unknown kind is left out */
    CHECK(!svc->setting(S_HELLO, 2, &s) && s.on && s.fixed == OMK_MODSW_ODD && svc->setting_set(S_HELLO, 2, 0) == -1);
    CHECK(!svc->setting(S_HELLO, 3, &s) && s.on && s.fixed == OMK_MODSW_NO_LINE && svc->setting_set(S_HELLO, 3, 0) == -1);
    CHECK(svc->setting(S_HELLO, 4, &s) == -1 && svc->setting_set(S_HELLO, 4, 1) == -1 && svc->setting_set(S_LIVEND, 0, 1) == -1);
    CHECK(!pending() && !run(20000));
    CHECK(!svc->setting_set(S_HELLO, 0, 1) && !svc->set(S_LIVEND, 1) && !svc->setting_set(S_CREATPRF, 0, 1) && pending());
    CHECK(run(3000) && !pending() && sh->writes == 19);     /* one save, and the last line of a key is the one that counts */
    CHECK(has("Greet = on\r\nodd = maybe\r\n[CREATPRF]\r\ngreet = 1  \r\n[HELLO]\r\ngreet = 1   \r\nb = yes") && has("LIVEND = 1  "));
    svc->setting_set(S_HELLO, 1, 0);
    modsw_save_now();
    CHECK(!pending() && has("b = 0  ") && set_on(S_HELLO, 1) == 0);
}

/* A later kind with its own bytes after the rows: the rows this core knows are shown */
static void settings_later(void)
{
    static const set_res r = {1, 2, {SET("greet", "Greet in log", 1), {2, 0, 3, 0, "mode", "Mode"}, {'l', 'o', 'w', 0, "mid", "high"}}};

    put_ini(sets_ini);
    open_svc();
    runs("HELLO", &r, RES_SIZE(2) + 12, 0);
    CHECK(svc->settings(S_HELLO) == 1 && !svc->setting_set(S_HELLO, 0, 1) && run(3000) && !pending());
}

static void settings_bad(void)
{
    static set_res r;
    static const struct { u32 at; u8 v; } wrong[] = {
        {0, 2}, {2, 0}, {2, 6}, {2, 9}, {3, 1}, {8, 0}, {9, 7}, {24, 0}, {25, 200}, {48, 'G'},
    };
    u32 i;

    put_ini(sets_ini);
    open_svc();
    for (i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        set_res *bad = malloc(sizeof(*bad));

        *bad = two;
        ((u8 *)bad)[wrong[i].at] = wrong[i].v;
        if (wrong[i].at == 48)
            strcpy(bad->s[1].key, "GREET");             /* two of one key */
        runs("HELLO", bad, RES_SIZE(5), 0);
        CHECK(!svc->settings(S_HELLO));
    }
    r = two;
    memset(r.s[0].label, 'x', 20);                      /* without its end */
    runs("HELLO", &r, RES_SIZE(5), 0);
    runs("HELLO", &two, RES_SIZE(5) - 1, 0);
    runs("HELLO", &two, 3, 0);
    runs("HELLO", &two, RES_SIZE(5), OMM_RES_ONDEMAND);
    CHECK(!svc->settings(S_HELLO) && !news() && !run(20000));
}

/* Everything full: 16 modules, 32 settings, all changed: more than one save takes. how: 0 - the service loop, 1 - the
 * power-off, 2 - the loop with one card call failing */
static int many_how;
static void many(void)
{
    static char text[4000];
    static set_res r = {1, 8, {{0}}};
    u32 i, j, n = (u32)sprintf(text, "[modules]\nenabled = on\n");

    for (i = 0; i < 16; i++)
        n += (u32)sprintf(text + n, "M%02u = off\n", i);
    for (i = 0; i < 5; i++) {
        n += (u32)sprintf(text + n, "[M%02u]\n", i);
        for (j = 0; j < 8; j++)
            n += (u32)sprintf(text + n, "k%u = off\n", j);
    }
    for (j = 0; j < 8; j++)
        r.s[j].kind = OMM_SET_SWITCH, sprintf(r.s[j].key, "k%u", j), strcpy(r.s[j].label, "L");
    put_ini(text);
    put("STORE\\OMKIT.SAV", "", 0)->len = 512 + 8192;
    open_svc();
    for (i = 0; i < 5; i++) {
        char name[9];

        sprintf(name, "M%02u", i);
        runs(name, &r, RES_SIZE(8), 0);
    }
    CHECK(svc->settings(4) == 8 && !svc->settings(5) && svc->count() == 17);    /* 32, the rest not shown */
    svc->set(0, 0);
    for (i = 1; i < 17; i++) {
        CHECK(!svc->set(i, 1));
        for (j = 0; i < 5 && j < 8; j++)
            CHECK(!svc->setting_set(i, j, 1));
    }
    sh->calls = 0, sh->fault_at = many_how == 2 ? fail_at_many : 0, sh->fault = F_FAIL;
    if (many_how == 1)
        modsw_save_now();
    else
        run(2000), sh->v[0] += sh->calls < fail_at_many, sh->fault_at = 0, run(60000);
    CHECK(!pending() && !is_failed() && !block() && has("enabled = 0 "));
    for (i = 0; i < 16; i++) {
        sprintf(text, "M%02u = 1  ", i);
        CHECK(has(text));
    }
    for (j = 0, i = 0; j < n; j++)
        i += !strncmp((char *)find("OMKIT.INI")->data + j, " = 1  \n", 7);
    CHECK(i == 16 + 32);
    CHECK(many_how == 2 || sh->writes == 3 * (18 + ((int)n + 511) / 512));
}

/* No line `enabled`: on, and not to be set */
static void fixed(void)
{
    omk_modsw_row r;

    put_ini("[modules]\nHELLO = off\n");
    open_svc();
    CHECK(svc->count() == 2 && !svc->row(ALL, &r) && r.on && r.fixed && svc->set(ALL, 0) == -1);
    CHECK(!svc->set(HELLO, 1) && run(3000) && has("HELLO = 1  "));
}

static void timing(void)
{
    u32 i, n;

    put_ini(ini);
    open_svc();
    CHECK(!run(20000));
    svc->set(HELLO, 1);
    n = run(5000);
    CHECK(n == 7 && has("HELLO = 1  \r\nLIVEND") && has("hello = off") && !pending() && !news());   /* seen at the first pass, 1.5 s on */
    CHECK(sh->writes == 19 && !run(20000));
    svc->set(HELLO, 0);                     /* and back before it is due: nothing written */
    run(500);
    svc->set(HELLO, 1);
    CHECK(!run(20000) && !pending());
    svc->set(LIVEND, 1);                    /* a press a second: at the latest 12 s after the first */
    for (i = 0; i < 12; i++) {
        svc->set(CREATPRF, (int)(i & 1));
        CHECK(!run(1000));
    }
    svc->set(CREATPRF, 0);
    CHECK(run(1000) && !pending() && has("CREATPRF = 0 ") && has("LIVEND = 1  "));
    card_ok = 0;                            /* the lever off: not now */
    svc->set(LIVEND, 0);
    CHECK(!run(20000) && pending());
    card_ok = 1;
    CHECK(run(3000) && has("LIVEND = 0  "));
}

static void press_now(void)
{
    if (sh->writes == 17) {                 /* the journal is written */
        on_call = 0;
        CHECK(!svc->set(LIVEND, 1));
    }
}

/* A change made while the card is written is the next save's */
static void meanwhile(void)
{
    put_ini(ini);
    open_svc();
    svc->set(HELLO, 1);
    on_call = press_now;
    CHECK(run(2000) && has("HELLO = 1  ") && has("LIVEND = off"));
    CHECK(on(LIVEND) == 1 && pending());
    CHECK(run(3000) && has("LIVEND = 1  ") && !pending());
}

static void failing(void)
{
    u32 k;

    put_ini(ini);
    open_svc();
    sh->no_write = 1;                       /* a card that takes nothing */
    k = (u32)sh->calls;
    svc->set(HELLO, 1);
    run(2000);
    CHECK((u32)sh->calls > k && !is_failed() && pending());    /* one try: not said yet */
    run(20000);
    CHECK(is_failed() && !block() && news() == 1 && on(HELLO) == 1);
    k = (u32)sh->calls;
    run(60000);
    CHECK((u32)sh->calls == k);             /* three tries, no more */
    svc->set(LIVEND, 1);
    run(3000);
    CHECK((u32)sh->calls > k && is_failed());   /* a later change: one */
    k = (u32)sh->calls;
    run(60000);
    CHECK((u32)sh->calls == k);
    sh->no_write = 0;
    svc->set(CREATPRF, 0);
    CHECK(run(3000) && !is_failed() && !pending() && news() == 2);
    CHECK(has("HELLO = 1  ") && has("LIVEND = 1  ") && has("CREATPRF = 0 "));
}

static void card_away(void)
{
    u32 k;

    put_ini(ini);
    open_svc();
    mounted = 0;
    svc->set(HELLO, 1);
    k = (u32)sh->calls;
    run(60000);
    CHECK((u32)sh->calls == k && is_failed() && news() == 1);
    modsw_save_now();
    CHECK((u32)sh->calls == k);
    mounted = 1;
    CHECK(run(1000) && !is_failed() && !pending() && news() == 2 && has("HELLO = 1  "));
}

#ifdef OMK_DEBUG
/* [debug] card_writes = off: no card call, in the loop and at the power-off; the page hears that nothing is saved */
static void no_writes(void)
{
    u32 k;

    put_ini(ini);
    put("STORE\\OMKIT.SAV", "", 0)->len = 512 + 8192;
    open_svc();
    writes = 0;
    k = (u32)sh->calls;
    svc->set(HELLO, 1);
    run(60000);
    CHECK((u32)sh->calls == k && is_failed() && pending());
    modsw_save_now();
    CHECK((u32)sh->calls == k && !sh->writes && !has("HELLO = 1  "));
}
#endif

/* The start or a save finds the card not in order: the choices are what the card has, and none can be made */
static void blocked(void)
{
    static char text[8300];

    memset(text, '.', sizeof(text) - 1);
    memcpy(text, ini, sizeof(ini) - 1);
    memcpy(text + sizeof(ini) - 1, ";", 1);
    put_ini(text);
    open_svc();
    CHECK(svc->count() == 4 && block() == OMK_MODSW_LONG && svc->set(HELLO, 1) == -1 && !on(HELLO) && !run(20000));
}

static void blocked_later(void)
{
    put_ini(ini);
    open_svc();
    svc->set(HELLO, 1);
    find("OMKIT.INI")->data[2] = 'M';       /* another program changed the file */
    CHECK(!run(20000) && block() == OMK_MODSW_CHANGED && news() == 1 && !on(HELLO) && !pending() && !is_failed());
    CHECK(svc->set(HELLO, 1) == -1);
}

/* One card call of a save fails: the page gets one answer - saved, by this try or the next, or no save in this run */
static int fail_at, fail_how;
static void one_fails(void)
{
    put_ini(ini);
    open_svc();
    svc->set(HELLO, 1);
    sh->calls = 0, sh->fault_at = fail_at, sh->fault = fail_how;
    run(2000);
    sh->v[0] += sh->calls < fail_at;
    sh->fault_at = 0;
    run(20000);
    CHECK(!pending() && !is_failed());
    if (block())
        CHECK(block() == OMK_MODSW_CHANGED && fail_how == F_FLIP && !on(HELLO) && svc->set(HELLO, 1) == -1 && ++sh->v[1]);
    else
        CHECK(on(HELLO) == 1 && has("HELLO = 1  "));
}

/* One card call of a save fails and the choice is taken back before the next try: whatever that save left, a pending
 * journal too, the next start has the choice as it was. first: the first save on this card, which makes the journal;
 * gate: the power-off comes before the next try */
static int back_first, back_gate;
static void taken_back(void)
{
    int none;

    put_ini(ini);
    open_svc();
    svc->set(LIVEND, 1);
    CHECK(back_first || run(3000));
    svc->set(HELLO, 1);
    sh->calls = 0, sh->fault_at = fail_at, sh->fault = fail_how;
    run(2000);
    sh->v[0] += sh->calls < fail_at;
    sh->fault_at = 0;
    CHECK(svc->set(HELLO, 0) == (block() ? -1 : 0));
    if (back_gate)
        modsw_save_now();
    else
        run(20000);
    none = !find("STORE\\OMKIT.SAV") || find("STORE\\OMKIT.SAV")->len != 512 + 8192;
    if (back_first && back_gate && none && !block())  /* a power-off makes no journal: LIVEND is not saved either */
        CHECK(pending() && ++sh->v[3]);
    else
        CHECK(!pending() && !is_failed());
    sh->v[3] += !!block();
}
static void taken_back_next(void)
{
    open_svc();
    CHECK(svc->count() == 4 && !block() && !on(HELLO));
    CHECK(on(LIVEND) == 1 || (back_first && sh->v[3]));
}

/* The same with a second card call failing after the choice was taken back: the next start has it as it was, or the page
 * and the log were told that it is not saved */
static int fail2_at;
static void two_fail(void)
{
    put_ini(ini);
    put("STORE\\OMKIT.SAV", "", 0)->len = 512 + 8192;
    open_svc();
    svc->set(HELLO, 1);
    sh->calls = 0, sh->fault_at = fail_at, sh->fault = fail_how;
    run(2000);
    sh->v[0] += sh->calls < fail_at;
    svc->set(HELLO, 0);
    sh->calls = 0, sh->fault_at = 0, sh->fault2_at = fail2_at;
    if (back_gate)
        modsw_save_now();
    else
        run(20000);
    sh->v[1] += sh->calls < fail2_at;
    sh->fault2_at = 0;
    sh->v[3] = block() || pending();
}
static void two_fail_next(void)
{
    open_svc();
    CHECK(svc->count() == 4 && (!on(HELLO) || sh->v[3]));
}

/* A power-off: the choice made just before is saved; with the power cut at every write, the next start has it or not, whole */
static void last(void)
{
    put_ini(ini);
    open_svc();
    modsw_save_now();
    CHECK(!sh->writes);
    svc->set(LIVEND, 1);
    svc->set(ALL, 0);
    modsw_save_now();                       /* no journal on the card: a power-off makes none, and says so in the log */
    CHECK(!sh->writes && !sh->folder && pending());
    CHECK(run(3000) && !pending());         /* the power-off did not happen: the loop saves, and makes it */
    sh->writes = 0;
    svc->set(LIVEND, 0);
    modsw_save_now();
    CHECK(sh->writes == 19 && sh->folder == 1 && has("LIVEND = 0  ") && has("enabled = 0 ") && !pending());
}

static int cut_at, cut_torn;
static void cut(void)
{
    put_ini(ini);
    put("STORE\\OMKIT.SAV", "", 0)->len = 512 + 8192;
    open_svc();
    svc->set(LIVEND, 1);
    svc->set(ALL, 0);
    sh->writes = 0, sh->cut_at = cut_at, sh->torn = cut_torn;
    modsw_save_now();
}
static void after(void)
{
    open_svc();
    CHECK(!block() && svc->count() == 4 && on(ALL) == !on(LIVEND));
    if (cut_at < 17)                        /* not whole for sure: a short file is all in the second sector */
        CHECK(on(ALL) || cut_at > 1);
    if (cut_at > 17)
        CHECK(!on(ALL));
    CHECK(!svc->set(HELLO, 1) && run(3000) && has("HELLO = 1  "));   /* and saves go on */
}

static int one(void (*fn)(void), const char *name)
{
    int st;
    pid_t p;

    sh->writes = sh->calls = sh->cut_at = sh->fault_at = sh->fault2_at = sh->folder = sh->no_write = 0;
    fflush(stdout);
    if (!(p = fork())) {
        failed = 0;
        fn();
        if (failed)
            printf("  in %s\n", name);
        fflush(stdout);
        _exit(failed ? BAD : 0);
    }
    if (p < 0 || waitpid(p, &st, 0) != p)
        abort();
    st = WIFEXITED(st) ? WEXITSTATUS(st) : BAD;
    failed += st == BAD;
    return st;
}
#define ONE(fn) one(fn, #fn)

int main(void)
{
    sh = mmap(0, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (sh == MAP_FAILED)
        return 2;
    ONE(rows), ONE(no_rows), ONE(fixed), ONE(timing), ONE(meanwhile), ONE(failing), ONE(card_away), ONE(blocked);
    ONE(blocked_later), ONE(last), ONE(settings), ONE(settings_later), ONE(settings_bad);
    for (many_how = 0; many_how < 2; many_how++)
        ONE(many);
    for (fail_at_many = 1, sh->v[0] = 0; !sh->v[0] && fail_at_many < 400; fail_at_many++)
        ONE(many);
#ifdef OMK_DEBUG
    ONE(no_writes);
#endif
    for (fail_how = F_FAIL; fail_how < FAULTS; fail_how++)
        for (fail_at = 1, sh->v[0] = 0; !sh->v[0] && fail_at < 400; fail_at++)
            ONE(one_fails);
    for (back_first = 0; back_first < 2; back_first++)
        for (back_gate = 0; back_gate < 2; back_gate++)
            for (fail_how = F_FAIL; fail_how < FAULTS; fail_how++)
                for (fail_at = 1, sh->v[0] = 0; !sh->v[0] && fail_at < 400; fail_at++) {
                    sh->v[3] = 0;
                    ONE(taken_back);
                    ONE(taken_back_next);
                }
    for (back_gate = 0; back_gate < 2; back_gate++)
        for (fail_how = F_FAIL; fail_how < FAULTS; fail_how++)
            for (fail_at = 1, sh->v[0] = 0; !sh->v[0] && fail_at < 400; fail_at++)
                for (fail2_at = 1, sh->v[1] = 0; !sh->v[1] && fail2_at < 400; fail2_at++) {
                    ONE(two_fail);
                    ONE(two_fail_next);
                }
    for (cut_torn = T_BEFORE; cut_torn < TORN; cut_torn++)
        for (cut_at = 1; cut_at <= 19; cut_at++) {
            CHECK(ONE(cut) == CUT);
            ONE(after);
        }
    printf("test_modsw: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
