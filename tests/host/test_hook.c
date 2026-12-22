/* The hook broker (core/hook.c) against the stub driver's firmware (tests/host/host_drv.c, host_fw): claims of jumps and
 * words, all or nothing, a site held by core or another owner, no release after a commit, words switched, regions,
 * declared sites, core's site list (a region over core's data), other loaders' claims, the census.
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

static const u8 zero4[4] = {0, 0, 0, 0};

int main(int argc, char **argv)
{
    static const u8 code1[6] = {0xcf, 0xf0, 0xf8, 0xfe, 0xc8, 0x11};
    static const u8 code2[5] = {0xfc, 0xcc, 0x01, 0x00, 0x08};
    u32 i;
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
    memcpy(host_fw + 0x30d, code2, 5);      /* across a 16-byte line */
    host_fw[0x400] = 0x10;                  /* a word 0x10 */

    /* a claim of an owner that declared nothing: refused (only core claims without a declaration) */
    c = hook_begin("EXTZ");
    CHECK(c >= 0 && hook_word(c, AT(0x600), 0, 1) == -1);
    CHECK(hook_release(c) == 0);

    /* the declarations: checked at once by the driver's rules, the stock bytes and the other owners */
    CHECK(hook_declare("EXTA", HOOK_DECL_JUMP, AT(0x100), 6, code1) == 0);
    CHECK(hook_declare("EXTA", HOOK_DECL_WORD, AT(0x400), 4, (const u8 *)"\x10\0\0\0") == 0);
    CHECK(hook_declare("EXTA", HOOK_DECL_JUMP, AT(0x30d), 5, code2) == -4);    /* across a line */
    CHECK(hook_declare("EXTA", HOOK_DECL_WORD, AT(0x402), 4, zero4) == -1);     /* unaligned */
    CHECK(hook_declare("EXTB", HOOK_DECL_JUMP, AT(0x103), 5, host_fw + 0x103) == -3);   /* EXTA declared it */
    CHECK(hook_declare("EXTB", HOOK_DECL_JUMP, AT(0x300), 5, code2) == 0);
    CHECK(hook_declare("EXTB", HOOK_DECL_JUMP, AT(0x200), 5, code2) == 0);
    CHECK(hook_declare("EXTB", HOOK_DECL_WORD, AT(0x500), 4, zero4) == 0);
    CHECK(hook_declare("EXTB", HOOK_DECL_WORD, AT(0x600), 4, zero4) == 0);
    CHECK(hook_declare("EXTB", HOOK_DECL_REGION, AT(0x700), 16, 0) == 0);
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, AT(0xa00), 4, (const u8 *)"\1\0\0\0") == -2);   /* not its stock */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, 0x10, 4, zero4) == -4);                         /* not firmware */
    /* CONTRIBUTING 4.1: never cells the camera saves to flash itself, a word or a region over them */
    CHECK(hook_declare("EXTE", HOOK_DECL_WORD, HOST_SAVED_LO + 8, 4, zero4) == -5);
    CHECK(hook_declare("EXTE", HOOK_DECL_REGION, HOST_SAVED_LO - 16, 32, 0) == -5);
    CHECK(hook_declare("EXTE", HOOK_DECL_REGION, HOST_SAVED_LO + HOST_SAVED_LEN, 16, 0) == 0);   /* just past them */
    hook_undeclare("EXTE");

    /* one claim, a jump with context and a word: checked, then written in one driver call, the word before the jump */
    a = hook_begin("EXTA");
    CHECK(a >= 0);
    CHECK(hook_jump(a, AT(0x100), code1, 6, (void *)(uptr)AT(0x800)) == 0);
    CHECK(hook_word(a, AT(0x400), 0x10, 0x60100900) == 0);
    CHECK(hook_word(a, AT(0x404), 0, 1) == -1);              /* not declared */
    CHECK(hook_jump(a, AT(0x100), code1, 4, (void *)(uptr)AT(0x800)) == -1);   /* shorter than a jump */
    host_commits = 0;
    CHECK(hook_commit(a) == 0 && host_commits == 1);
    CHECK(host_commit_order[0] == DRV_OP_WORD && host_commit_order[1] == DRV_OP_JUMP);
    CHECK(host_fw[0x100] == 0xdc && host_fw[0x105] == 0x11 && word_at(0x400) == 0x60100900);
    CHECK(hook_commit(a) == -1);                             /* once */
    CHECK(hook_jump(a, AT(0x100), code1, 6, (void *)1) == -1);   /* a committed claim takes no more sites */

    /* core's site noted after the declaration: held at the commit, nothing of the claim written */
    hook_note("core", AT(0x200), 5);
    hook_note("core", AT(0x200), 5);                         /* noted once */
    b = hook_begin("EXTB");
    CHECK(hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_jump(b, AT(0x200), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_commit(b) == -3 && !memcmp(host_fw + 0x200, code2, 5) && !memcmp(host_fw + 0x300, code2, 5));
    CHECK(hook_release(b) == 0);

    /* stock bytes differ: refused before anything is written */
    host_fw[0x500] = 0x34;
    host_fw[0x501] = 0x12;
    b = hook_begin("EXTB");
    CHECK(hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    CHECK(hook_word(b, AT(0x500), 0, 7) == 0);
    CHECK(hook_commit(b) == -2 && !memcmp(host_fw + 0x300, code2, 5) && word_at(0x500) == 0x1234);
    CHECK(hook_release(b) == 0);
    host_fw[0x500] = host_fw[0x501] = 0;

    /* core's own claims need no declaration but keep the driver's rules: a jump across a line refused at the check,
     * the claim's other site not written; outside the firmware the driver knows: refused at the check */
    c = hook_begin("core");
    CHECK(hook_jump(c, AT(0x30d), code2, 5, (void *)(uptr)AT(0x900)) == 0 && hook_word(c, AT(0x900), 0, 5) == 0);
    CHECK(hook_commit(c) == -4 && word_at(0x900) == 0 && !memcmp(host_fw + 0x30d, code2, 5));
    CHECK(hook_release(c) == 0);
    c = hook_begin("core");
    CHECK(hook_word(c, 0x10, 0, 1) == 0 && hook_commit(c) == -4);
    CHECK(hook_word(c, HOST_SAVED_LO, 0, 1) == -1);          /* settings the camera saves: refused for core too */
    CHECK(hook_release(c) == 0);

    /* a word not read back after the writes: the claim stays in, whole, never taken out */
    b = hook_begin("EXTB");
    CHECK(hook_word(b, AT(0x500), 0, 7) == 0 && hook_jump(b, AT(0x300), code2, 5, (void *)(uptr)AT(0x900)) == 0);
    host_commit_fail = 1;
    CHECK(hook_commit(b) == -4 && word_at(0x500) == 7 && host_fw[0x300] == 0xdc);
    host_commit_fail = 0;
    CHECK(hook_release(b) == -3 && word_at(0x500) == 7);
    c = hook_begin("core");
    CHECK(hook_word(c, AT(0x500), 7, 8) == 0 && hook_commit(c) == -3);   /* held by EXTB */
    CHECK(hook_release(c) == 0);

    /* the census: core, EXTA, EXTB. A committed claim stays in: no release (a CPU may be inside it) */
    CHECK(hook_census() == 3);
    CHECK(hook_release(a) == -3 && word_at(0x400) == 0x60100900 && host_fw[0x100] == 0xdc);
    CHECK(hook_init_done("EXTA") == 1);

    /* words switched by their owner after the commit: a reserved word (value = stock) and a region */
    b = hook_begin("EXTB");
    CHECK(hook_word(b, AT(0x600), 0, 0) == 0 && hook_region(b, AT(0x700), 16) == 0);
    CHECK(hook_region(b, AT(0x702), 4) == -1);                /* unaligned */
    CHECK(hook_region(b, AT(0x700), 32) == -1);               /* larger than declared */
    CHECK(hook_word_set(b, AT(0x600), 0, 9) == -1);           /* not committed yet */
    CHECK(hook_commit(b) == 0 && word_at(0x600) == 0);        /* reserved: nothing written */
    CHECK(hook_word_set(b, AT(0x600), 0, 9) == 0 && word_at(0x600) == 9);
    CHECK(hook_word_set(b, AT(0x600), 0, 8) == -2 && word_at(0x600) == 9);
    CHECK(hook_word_set(b, AT(0x70c), 0, 3) == 0 && word_at(0x70c) == 3);
    CHECK(hook_word_set(b, AT(0x710), 0, 3) == -1);           /* past the region */
    CHECK(hook_word_set(a, AT(0x70c), 3, 4) == -1);           /* another owner's */
    c = hook_begin("core");                                   /* nobody else on a region's byte */
    CHECK(hook_word(c, AT(0x704), 0, 1) == 0 && hook_commit(c) == -3 && word_at(0x704) == 0);
    CHECK(hook_release(c) == 0);

    /* a released claim's entries are free again, the others' never move: the next claim takes the free ones */
    c = hook_begin("core");
    for (i = 0; i < 8; i++)
        CHECK(hook_word(c, AT(0xd00 + 4 * i), 0, 0) == 0);
    CHECK(hook_release(c) == 0);
    CHECK(hook_word_set(b, AT(0x600), 9, 10) == 0 && word_at(0x600) == 10);    /* EXTB's still found */
    c = hook_begin("core");
    for (i = 0; i < HOOK_SITES; i++)                         /* EXTA 2, EXTB 2 + 2 in: the rest, the freed ones too */
        if (hook_word(c, AT(0xd00 + 4 * (i % 64)), 0, 0))
            break;
    CHECK(i == HOOK_SITES - 6);
    CHECK(hook_release(c) == 0);

    /* the firmware puts a claim's sites back to stock (sections unpacked again): written again by the core loop */
    memcpy(host_fw + 0x100, code1, 6);
    memcpy(host_fw + 0x400, "\x10\0\0\0", 4);
    CHECK(hook_service(500) == 0);                            /* not yet a second */
    CHECK(hook_service(1500) == 1 && host_fw[0x100] == 0xdc && word_at(0x400) == 0x60100900);
    CHECK(hook_service(2600) == 0);                           /* in place: nothing to do */
    memcpy(host_fw + 0x400, "\x55\0\0\0", 4);                 /* someone else's value: left alone, said once */
    CHECK(hook_service(3700) == 0 && word_at(0x400) == 0x55 && hook_service(4800) == 0);
    memcpy(host_fw + 0x400, "\0\x09\x10\x60", 4);

    /* a rewrite that keeps failing: tried 3 times, logged at the first and the last, then let be for the run */
    host_commit_fail = 1;
    for (i = 0; i < 4; i++) {
        u32 before = host_commits;

        memcpy(host_fw + 0x100, code1, 6);
        CHECK(hook_service(5900 + 1100 * i) == (i < 3) && host_commits - before == (i < 3));
    }
    host_commit_fail = 0;
    /* core's whole site list from the driver, noted before any extension: a jump of it is refused; a region may span
     * its data, but a word of that data is refused, at the declaration and at hook_word_set */
    host_core_n = 3;
    host_core_addr[0] = AT(0x800), host_core_len[0] = 5, host_core_kind[0] = DRV_OP_JUMP;
    host_core_len[1] = 0;                                     /* none at 1 now: skipped */
    host_core_addr[2] = AT(0x880), host_core_len[2] = 32, host_core_kind[2] = DRV_OP_REGION;
    hook_core_sites();
    CHECK(hook_declare("EXTH", HOOK_DECL_JUMP, AT(0x800), 5, host_fw + 0x800) == -3);
    CHECK(hook_declare("EXTH", HOOK_DECL_WORD, AT(0x884), 4, zero4) == -3);
    CHECK(hook_declare("EXTH", HOOK_DECL_REGION, AT(0x870), 64, 0) == 0);
    c = hook_begin("EXTH");
    CHECK(hook_region(c, AT(0x870), 64) == 0 && hook_commit(c) == 0);
    CHECK(hook_word_set(c, AT(0x874), 0, 5) == 0 && word_at(0x874) == 5);
    CHECK(hook_word_set(c, AT(0x884), 0, 5) == -3 && word_at(0x884) == 0);
    /* a word core finds at run time (a table that moves): noted unless a claim holds that very word */
    CHECK(hook_core_word(0, AT(0x8a8)) == 0 && hook_word_set(c, AT(0x8a8), 0, 5) == -3);
    CHECK(hook_core_word(0, AT(0x600)) == -3);                /* EXTB's word */
    /* the table moves many times (language changes): the word's one note moves with it, the list does not fill */
    for (i = 0; i < 2 * HOOK_NOTES; i++)
        CHECK(hook_core_word(0, AT(0xc80) + 4 * (i & 7)) == 0);
    CHECK(hook_core_word(1, AT(0x8ac)) == 0 && hook_word_set(c, AT(0x8ac), 0, 5) == -3);   /* another word of core's */
    CHECK(hook_word_set(c, AT(0x8a8), 0, 5) == 0);            /* the first one's old place is no longer core's */

    /* a core site is every byte its trampoline stands in for (0x920, 12 bytes): a jump into the tail is refused, and a
     * declaration whose jump ends before the site but whose displaced bytes reach it */
    host_core_n = 1;
    host_core_addr[0] = AT(0x920), host_core_len[0] = 12, host_core_kind[0] = DRV_OP_JUMP;
    hook_core_sites();
    CHECK(hook_declare("EXTI", HOOK_DECL_JUMP, AT(0x927), 5, host_fw + 0x927) == -3);
    CHECK(hook_declare("EXTI", HOOK_DECL_JUMP, AT(0x91a), 8, host_fw + 0x91a) == -3);
    CHECK(hook_declare("EXTI", HOOK_DECL_JUMP, AT(0x91a), 5, host_fw + 0x91a) == 0);
    /* the driver's own note of the jump's 5 bytes, before the list's or after it: one note, the longer length */
    hook_note("core", AT(0x920), 5);
    CHECK(hook_declare("EXTI", HOOK_DECL_JUMP, AT(0x927), 5, host_fw + 0x927) == -3);
    hook_note("core", AT(0x940), 5);
    host_core_addr[0] = AT(0x940);
    hook_core_sites();
    CHECK(hook_declare("EXTI", HOOK_DECL_JUMP, AT(0x947), 5, host_fw + 0x947) == -3);
    /* an extension's claim holds the bytes its jump displaces too, not the jump's 5 alone */
    c = hook_begin("core");
    CHECK(hook_jump(c, AT(0x105), host_fw + 0x105, 5, (void *)(uptr)AT(0x900)) == 0 && hook_commit(c) == -3);
    CHECK(hook_release(c) == 0);

    /* another loader's claim: refused by its name */
    hook_foreign("otherldr", AT(0xb00), 8);
    CHECK(hook_declare("EXTF", HOOK_DECL_WORD, AT(0xb00), 4, zero4) == -3);
    c = hook_begin("core");
    CHECK(hook_word(c, AT(0xb04), 0, 1) == 0 && hook_commit(c) == -3 && word_at(0xb04) == 0);
    CHECK(hook_release(c) == 0);

    /* core's site list full: from then on every claim and declaration is refused */
    for (i = 0; i <= HOOK_NOTES; i++)
        hook_note("core", AT(0xf00) + i, 1);
    c = hook_begin("core");
    CHECK(hook_word(c, AT(0xe80), 0, 1) == 0 && hook_commit(c) == -4 && word_at(0xc80) == 0);
    CHECK(hook_declare("EXTG", HOOK_DECL_WORD, AT(0xe84), 4, zero4) == -4);

    t = read_log();
    CHECK(t && strstr(t, "hooks: EXTZ: 60100600 is not among its declared sites"));
    CHECK(t && strstr(t, "hooks: EXTA: declared 6010030d crosses an instruction cache line or is not aligned"));
    CHECK(t && strstr(t, "hooks: EXTB: declared 60100103 is declared by EXTA"));
    CHECK(t && strstr(t, "hooks: EXTE: declared 60100a00 differs from its stock bytes at +0"));
    CHECK(t && strstr(t, "hooks: EXTA: 2 sites in"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100200 is held by core, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100500 differs from its stock bytes at +0 (34, 00 expected), nothing written"));
    CHECK(t && strstr(t, "hooks: core: 6010030d crosses an instruction cache line or is not aligned, nothing written"));
    CHECK(t && strstr(t, "hooks: core: 10 is not firmware memory the broker may change, nothing written"));
    CHECK(t && strstr(t, "hooks: core: 60100c00 holds settings the camera saves to flash itself"));
    CHECK(t && strstr(t, "hooks: EXTB: 60100500 did not read back after the writes; the claim stays in, held"));
    CHECK(t && strstr(t, "hooks: core: 60100500 is held by EXTB, nothing written"));
    CHECK(t && strstr(t, "hooks: core: 1 sites") && strstr(t, "hooks: EXTA: 2 sites\r\n"));
    CHECK(t && strstr(t, "hooks: EXTA: a committed claim stays in until power-off"));
    CHECK(t && strstr(t, "hooks: core: 60100704 is held by EXTB, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTA: 2 of 2 sites were stock again (the firmware reloaded them): written again"));
    CHECK(t && strstr(t, "hooks: EXTA: 60100400 is neither its value nor its stock bytes now"));
    CHECK(t && strstr(t, "hooks: EXTH: declared 60100800 is held by core"));
    CHECK(t && strstr(t, "hooks: EXTH: declared 60100884 is held by core"));
    CHECK(t && strstr(t, "hooks: EXTI: declared 60100927 is held by core"));
    CHECK(t && strstr(t, "hooks: EXTI: declared 6010091a is held by core"));
    CHECK(t && strstr(t, "hooks: core: 60100105 is held by EXTA, nothing written"));
    CHECK(t && strstr(t, "hooks: EXTH: 60100884 in its region is core's, not written"));
    CHECK(t && strstr(t, "hooks: EXTA: 1 of 2 sites stock again, 60100100 not written again (code 2)\r\n"));
    CHECK(t && strstr(t, "60100100 not written again (code 2); no more tries this run"));
    CHECK(t && strstr(t, "hooks: EXTF: declared 60100b00 is held by otherldr"));
    CHECK(t && strstr(t, "hooks: core: 60100b04 is held by otherldr, nothing written"));
    CHECK(t && strstr(t, "hooks: core's site list is full (128)"));
    CHECK(t && strstr(t, "hooks: core: core's site list is full (128), no claim taken"));
    free(t);
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
