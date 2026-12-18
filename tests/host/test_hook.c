/* The hook broker (core/hook.c) against the stub driver's firmware (tests/host/host_drv.c, host_fw): claims of jumps and
 * words, all or nothing, a site held by core or another owner, no release after a commit, words switched, regions,
 * declared sites, other loaders' claims, the census.
 * Run: test_hook <empty directory>; tests/host/run.sh runs it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_hook.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "host_drv.h"

static int failed;

void modules_power(u32 event)
{
    (void)event;
}

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

static char *read_log(void)
{
    char p[512];
    FILE *f;
    long n;
    char *t;

    log_flush();
    snprintf(p, sizeof(p), "%s/LOG/CORE.LOG", host_dir);
    f = fopen(p, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    t = calloc(1, n + 1);
    if (fread(t, 1, n, f) != (size_t)n)
        n = 0;
    fclose(f);
    return t;
}

#define AT(off) (HOST_FW_BASE + (off))

static u32 word_at(u32 off)
{
    u32 w;

    memcpy(&w, host_fw + off, 4);
    return w;
}

int main(int argc, char **argv)
{
    static const u8 code1[6] = {0xcf, 0xf0, 0xf8, 0xfe, 0xc8, 0x11};
    static const u8 code2[5] = {0xfc, 0xcc, 0x01, 0x00, 0x08};
    u8 saved[HOST_FW_SIZE];
    int a, b, c;
    char *t;

    if (argc < 2)
        return 2;
    host_dir = argv[1];
    mem_init();
    log_setup(1, OMK_LOG_DEBUG);
    memcpy(host_fw + 0x100, code1, 6);
    memcpy(host_fw + 0x200, code2, 5);
    memcpy(host_fw + 0x300, code2, 5);
    host_fw[0x400] = 0x10;                  /* a word 0x10 */
    memcpy(saved, host_fw, sizeof(saved));

    /* one claim, a jump with context and a word: checked, then all written; the word's cache evicted once */
    a = hook_begin("EXTA");
    CHECK(a >= 0);
    CHECK(hook_jump(a, AT(0x100), code1, 6, (void *)(uptr)AT(0x800)) == 0);
    CHECK(hook_word(a, AT(0x400), 0x10, 0x60100900) == 0);
    CHECK(hook_word(a, AT(0x402), 0, 1) == -1);              /* unaligned */
    CHECK(hook_jump(a, AT(0x100), code1, 4, (void *)(uptr)AT(0x800)) == -1);   /* shorter than a jump */
    CHECK(hook_commit(a) == 0);
    CHECK(host_fw[0x100] == 0xdc && host_fw[0x105] == 0x11 && word_at(0x400) == 0x60100900);
    CHECK(hook_commit(a) == -1);                             /* once */
    CHECK(hook_jump(a, AT(0x300), code2, 5, (void *)1) == -1);   /* a committed claim takes no more sites */

    /* another owner on any byte of a held jump: refused, nothing of its claim written */
    b = hook_begin("EXTB");
    CHECK(b >= 0 && b != a);
    CHECK(hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_jump(b, AT(0x103), host_fw + 0x103, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_commit(b) == -3);
    CHECK(!memcmp(host_fw + 0x300, code2, 5));
    CHECK(hook_release(b) == 0);

    /* core's own site (noted by drv_code_jump): nobody else may claim it */
    hook_note("core", AT(0x200), 5);
    hook_note("core", AT(0x200), 5);                         /* noted once */
    b = hook_begin("EXTB");
    CHECK(hook_jump(b, AT(0x200), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_commit(b) == -3 && !memcmp(host_fw + 0x200, code2, 5));
    CHECK(hook_release(b) == 0);

    /* stock bytes differ: refused before anything is written; the driver refusing a write: the claim taken out */
    b = hook_begin("EXTB");
    CHECK(hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_word(b, AT(0x500), 0x1234, 7) == 0);
    CHECK(hook_commit(b) == -2 && !memcmp(host_fw + 0x300, code2, 5) && word_at(0x500) == 0);
    CHECK(hook_release(b) == 0);
    b = hook_begin("EXTB");
    CHECK(hook_word(b, AT(0x500), 0, 7) == 0);
    CHECK(hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    host_hook_refuse = 2;
    CHECK(hook_commit(b) == -4 && word_at(0x500) == 0 && !memcmp(host_fw + 0x300, code2, 5));
    host_hook_refuse = 0;
    CHECK(hook_release(b) == 0);
    CHECK(hook_commit(b) == -1);                             /* released: no such claim */

    /* outside the firmware the driver knows: refused at the check */
    c = hook_begin("EXTC");
    CHECK(hook_word(c, 0x10, 0, 1) == 0 && hook_commit(c) == -4);
    CHECK(hook_release(c) == 0);

    /* the census: core and EXTA. A committed claim stays in: no release (a CPU may be inside it) */
    CHECK(hook_census() == 2);
    CHECK(hook_release(a) == -3 && word_at(0x400) == 0x60100900 && host_fw[0x100] == 0xdc);
    CHECK(hook_init_done("EXTA") == 1);

    /* words switched by their owner after the commit: a reserved word (value = stock) and a region */
    b = hook_begin("EXTB");
    CHECK(hook_word(b, AT(0x600), 0, 0) == 0 && hook_region(b, AT(0x700), 16) == 0);
    CHECK(hook_region(b, AT(0x702), 4) == -1);                /* unaligned */
    CHECK(hook_word_set(b, AT(0x600), 0, 9) == -1);           /* not committed yet */
    CHECK(hook_commit(b) == 0 && word_at(0x600) == 0);        /* reserved: nothing written */
    CHECK(hook_word_set(b, AT(0x600), 0, 9) == 0 && word_at(0x600) == 9);
    CHECK(hook_word_set(b, AT(0x600), 0, 8) == -2 && word_at(0x600) == 9);
    CHECK(hook_word_set(b, AT(0x70c), 0, 3) == 0 && word_at(0x70c) == 3);
    CHECK(hook_word_set(b, AT(0x710), 0, 3) == -1);           /* past the region */
    CHECK(hook_word_set(a, AT(0x70c), 3, 4) == -1);           /* another owner's */
    c = hook_begin("EXTC");                                    /* nobody else on a region's byte */
    CHECK(hook_word(c, AT(0x704), 0, 1) == 0 && hook_commit(c) == -3 && word_at(0x704) == 0);
    CHECK(hook_release(c) == 0);

    /* declared sites: checked at once, and the owner may claim only them */
    CHECK(hook_declare("EXTD", HOOK_DECL_JUMP, AT(0x300), 5, code2) == 0);
    CHECK(hook_declare("EXTD", HOOK_DECL_WORD, AT(0x800), 4, (const u8 *)"\0\0\0\0") == 0);
    CHECK(hook_declare("EXTD", HOOK_DECL_REGION, AT(0x900), 32, 0) == 0);
    CHECK(hook_declare("EXTD", HOOK_DECL_JUMP, AT(0x100), 6, code1) == -3);   /* EXTA holds it */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, AT(0x904), 4, (const u8 *)"\0\0\0\0") == -3);   /* EXTD declared it */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, AT(0xa00), 4, (const u8 *)"\1\0\0\0") == -2);   /* not its stock */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, 0x10, 4, (const u8 *)"\0\0\0\0") == -4);         /* not firmware */
    /* OM Kit rule 4.1: never cells the camera saves to flash itself, a word or a region over them */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, HOST_SAVED_LO + 8, 4, (const u8 *)"\0\0\0\0") == -5);
    CHECK(hook_declare("EXTE", HOOK_DECL_REGION, HOST_SAVED_LO - 16, 32, 0) == -5);
    CHECK(hook_declare("EXTE", HOOK_DECL_REGION, HOST_SAVED_LO + HOST_SAVED_LEN, 16, 0) == 0);   /* just past them */
    c = hook_begin("EXTD");
    CHECK(hook_word(c, AT(0x804), 0, 1) == -1);               /* not declared */
    CHECK(hook_region(c, AT(0x900), 64) == -1);               /* larger than declared */
    CHECK(hook_jump(c, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0 && hook_word(c, AT(0x800), 0, 2) == 0 &&
          hook_region(c, AT(0x910), 16) == 0 && hook_commit(c) == 0);
    hook_undeclare("EXTE");

    /* another loader's claim: refused by its name */
    hook_foreign("otherldr", AT(0xb00), 8);
    c = hook_begin("EXTF");
    CHECK(hook_word(c, AT(0xb04), 0, 1) == 0 && hook_commit(c) == -3 && word_at(0xb04) == 0);
    CHECK(hook_init_done("EXTF") == 0 && hook_word_set(c, AT(0xb04), 0, 1) == -1);   /* dropped: no such claim */
    CHECK(hook_declare("EXTF", HOOK_DECL_WORD, AT(0xb00), 4, (const u8 *)"\0\0\0\0") == -3);

    t = read_log();
    CHECK(t && strstr(t, "hooks: EXTA: 2 sites in"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100103 is held by EXTA, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100200 is held by core, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100500 differs from its stock bytes at +0 (00, 34 expected), nothing written"));
    CHECK(t && strstr(t, "hooks: EXTB: the driver refused 60100300 (code 2), the claim taken out"));
    CHECK(t && strstr(t, "hooks: core: 1 sites") && strstr(t, "hooks: EXTA: 2 sites\r\n"));
    CHECK(t && strstr(t, "hooks: EXTA: a committed claim stays in until power-off"));
    CHECK(t && strstr(t, "hooks: EXTC: 60100704 is held by EXTB, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTD: declared 60100100 is held by EXTA"));
    CHECK(t && strstr(t, "hooks: EXTE: declared 60100904 is declared by EXTD"));
    CHECK(t && strstr(t, "hooks: EXTD: 60100804 is not among its declared sites"));
    CHECK(t && strstr(t, "hooks: EXTF: 60100b04 is held by otherldr, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTF: declared 60100b00 is held by otherldr"));
    free(t);
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
