/* Tests of core parts that do not depend on the camera: cfg, log, store, clock. Run by tests/host/run.sh (make test).
 * The argument is an empty directory for files. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omk_core.h"
#include "omk_log.h"
#include "omk_store.h"
#include "omk_mem.h"
#include "omk_power.h"
#include "host_drv.h"
#include "omk_isp.h"
#include "omk_ispb.h"
#include "omk_mod.h"
#include "omk_dsp.h"
#include "omk_memprobe.h"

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

static long file_size(const char *name)
{
    char p[512];
    FILE *f;
    long n;

    snprintf(p, sizeof(p), "%s/%s", host_dir, name);
    f = fopen(p, "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fclose(f);
    return n;
}

static char *read_file(const char *name, long *len)
{
    char p[512];
    FILE *f;
    char *b;

    snprintf(p, sizeof(p), "%s/%s", host_dir, name);
    f = fopen(p, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = calloc(1, *len + 1);
    fread(b, 1, *len, f);
    fclose(f);
    return b;
}

static void write_file(const char *name, const char *text)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/%s", host_dir, name);
    f = fopen(p, "wb");
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}

static void test_cfg_template(void)
{
    long n;
    char *t;

    CHECK(cfg_load() == 0);
    t = read_file("OMKIT.INI", &n);
    CHECK(t && strstr(t, "[core]") && strstr(t, "log_level = info"));
    CHECK(t && !strstr(t, "run_logs"));     /* the per-power-on log is gone (core 1.42): not in the sample */
    free(t);
    CHECK(cfg_bool("core", "log", 0) == 1);
    CHECK(!strcmp(cfg_str("CORE", "LOG_LEVEL", "?"), "info"));
}

/* The same cfg module cannot be loaded twice, so parsing is checked in a second process: mode "cfg" */
static void test_cfg_parse(void)
{
    write_file("OMKIT.INI",
               "\xef\xbb\xbf; comment\r\n"
               "# another\n"
               "  [ Core ]  \r\n"
               "  log =  off  \r\n"
               "log_level=debug\r\n"
               "broken line\r\n"
               "[profiles]\n"
               "count = 0x10\n"
               "neg = -7\n"
               "count = 12\n"
               "empty =\n"
               "bad_int = 12a\n"
               "size1 = 256K\n"
               "size2 = 3m\n"
               "size3 = 12\n"
               "size4 = 1x\n"
               "[unterminated\n");
    CHECK(cfg_load() == 1);
    CHECK(cfg_bool("core", "log", 1) == 0);
    CHECK(!strcmp(cfg_str("core", "log_level", "?"), "debug"));
    CHECK(cfg_int("profiles", "count", 0) == 12);      /* the last value */
    CHECK(cfg_int("profiles", "neg", 0) == -7);
    CHECK(cfg_int("profiles", "bad_int", 5) == 5);
    CHECK(!strcmp(cfg_str("profiles", "empty", "?"), ""));
    CHECK(cfg_int("profiles", "missing", 3) == 3);
    {
        u32 v = 0;

        CHECK(cfg_size("profiles", "size1", &v) == 1 && v == 256 * 1024);
        CHECK(cfg_size("profiles", "size2", &v) == 1 && v == 3 << 20);
        CHECK(cfg_size("profiles", "size3", &v) == 1 && v == 12);
        CHECK(cfg_size("profiles", "size4", &v) == -1);
        CHECK(cfg_size("profiles", "nothing", &v) == 0);
    }
    {
        u32 first, bad = cfg_bad_lines(&first);

        CHECK(bad == 2);
        CHECK(first == 6);
    }
}

extern u32 host_written, host_fopens;

static void test_log(void)
{
    long n, m;
    char *t;
    u32 before, removes = host_removes;
    int i;

    /* the log of the runs before is there: this run is appended to it, the file is never removed */
    omk_dir(LOG_DIR);
    write_file("LOG/CORE.LOG", "the run before\r\n");
    log_setup(1, OMK_LOG_INFO);
    log_banner("======== OMKit core %s, run %s ========", "1.0", "12345678");
    log_printf(OMK_LOG_INFO, "hex %08x %X dec %d %u str %s chr %c", 0xab, 0xbeef, -42, 7u, "abc", 'z');
    log_printf(OMK_LOG_DEBUG, "hidden");
    log_printf(OMK_LOG_WARN, "warned");
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && !strncmp(t, "the run before\r\n\r\n", 18) && strstr(t, " I ======== OMKit core 1.0, run 12345678 ========\r\n"));
    CHECK(t && strstr(t, " I hex 000000ab BEEF dec -42 7 str abc chr z\r\n") && !strstr(t, "hidden") &&
          strstr(t, " W warned\r\n"));
    CHECK(host_removes == removes);
    free(t);
    /* a flush appends only what is new: one line */
    before = host_written;
    log_printf(OMK_LOG_INFO, "second");
    log_flush();
    CHECK(host_written - before == 8 + 3 + 6 + 2);
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && m == n + 19 && strstr(t, " I second\r\n") && strstr(t, "hex 000000ab"));
    free(t);
    /* nothing new: no file is even opened */
    before = host_fopens;
    log_flush();
    CHECK(host_fopens == before);
    /* the file stays open between portions (an fopen walks its FAT chain on the camera): one open for many; closed after
     * 30 s without a portion, and opened again by the next one */
    before = host_fopens;
    for (i = 0; i < 5; i++) {
        log_printf(OMK_LOG_INFO, "portion %d", i);
        drv_sleep(1000);
        log_service(omk_ms());
    }
    CHECK(host_fopens == before);
    drv_sleep(31000);
    log_service(omk_ms());                  /* nothing to write for 30 s: closed */
    log_printf(OMK_LOG_INFO, "after the pause");
    drv_sleep(600);
    log_service(omk_ms());
    CHECK(host_fopens == before + 1);
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && strstr(t, " I portion 4\r\n") && strstr(t, " I after the pause\r\n"));
    free(t);
    /* the camera's PC mode: the open file no longer takes anything (0x9414) - it is closed and the portion goes to a file
     * opened anew, nothing lost and nothing stopped */
    host_files_stale();
    before = host_fopens;
    log_printf(OMK_LOG_INFO, "after the pc mode");
    log_flush();
    CHECK(host_fopens == before + 1);
    log_printf(OMK_LOG_INFO, "and on");
    log_flush();
    CHECK(host_fopens == before + 1);       /* the new file stays open */
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && strstr(t, " I after the pc mode\r\n") && strstr(t, " I and on\r\n") && strstr(t, "was closed by the firmware (the card was mounted again), opened again"));
    free(t);
    /* the volume not mounted (USB Storage): nothing is opened or written until it is again */
    host_unmounted = 1;
    before = host_fopens;
    log_close();
    log_printf(OMK_LOG_INFO, "while unmounted");
    log_flush();
    CHECK(host_fopens == before);
    host_unmounted = 0;
    log_retry_now();
    log_flush();
    CHECK(host_fopens == before + 1);
    t = read_file("LOG/CORE.LOG", &n);      /* the length the later checks count from */
    CHECK(t && strstr(t, "while unmounted"));
    free(t);
    /* a long line is cut, '~' at the end */
    {
        char longs[400];

        for (i = 0; i < 399; i++)
            longs[i] = 'a' + i % 26;
        longs[399] = 0;
        log_printf(OMK_LOG_INFO, "%s", longs);
        log_flush();
        t = read_file("LOG/CORE.LOG", &m);
        CHECK(t && strstr(t, "~\r\n") && !strstr(t, longs));
        free(t);
    }
    /* the ring full while nothing is written: whole lines are dropped and counted, the rest arrives intact */
    for (i = 0; i < 700; i++)
        log_printf(OMK_LOG_INFO, "line %04d ..................................................", i);
    log_flush();
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && strstr(t, "line 0000 ") && !strstr(t, "line 0699 "));
    free(t);
    log_flush();                            /* the warning itself */
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && strstr(t, "lines lost, the buffer was full\r\n"));
    free(t);
    /* after a flush the ring has room again: 700 lines with flushes on the way, nothing lost */
    for (i = 0; i < 700; i++) {
        log_printf(OMK_LOG_INFO, "next %04d ..................................................", i);
        if (i % 100 == 99)
            log_flush();
    }
    log_flush();
    t = read_file("LOG/CORE.LOG", &m);
    CHECK(t && strstr(t, "next 0000 ") && strstr(t, "next 0699 ") && strstr(t, "next 0350 "));
    free(t);
    log_setup(0, OMK_LOG_DEBUG);
    log_printf(OMK_LOG_ERROR, "off");
    log_setup(1, OMK_LOG_INFO);
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && !strstr(t, "off"));
    free(t);
}

static void test_clock(void)
{
    u32 a, b;

    host_ticks = 0x3fffffff - 500000;          /* 0.5 s before the wrap */
    a = omk_ms();
    host_ticks = 1500000;                      /* across the wrap, 1.5 s more */
    b = omk_ms();
    CHECK(b - a == 2000);
}

static void test_store(void)
{
    omk_store *s;
    u32 v, keys, used, seq;
    char big[200], out[200];
    int i;
    u32 t0 = omk_ms(), opens;                  /* the core clock stands still until the test moves host_ticks */

    s = store_open("TEST", 256);
    CHECK(s != 0);
    CHECK(store_open("bad name", 16) == 0);
    v = 7;
    CHECK(store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
    CHECK(store_set(s, 2, "temp", 4, 0) == 0);
    v = 0;
    CHECK(store_get(s, 1, &v, 4) == 4 && v == 7);
    CHECK(store_get(s, 3, &v, 4) == -1);
    CHECK(store_get(s, 2, out, 2) == 4 && !memcmp(out, "te", 2));

    store_service(t0 + 1000);                       /* 1 s after the change: too early */
    CHECK(file_size("STORE/TEST.STA") == -1);
    store_service(t0 + 1600);
    CHECK(file_size("STORE/TEST.STA") == 512);  /* the fixed length: 20 + 256 rounded up to a sector */

    memset(big, 'x', sizeof(big));
    CHECK(store_set(s, 3, big, 200, OMK_STORE_PERSIST) == 0);
    CHECK(store_set(s, 4, big, 100, 0) == -1);  /* no space */
    CHECK(store_set(s, 3, big, 150, OMK_STORE_PERSIST) == 0);   /* another length: the record is moved */
    CHECK(store_get(s, 3, out, sizeof(out)) == 150);
    store_info(s, &keys, &used, &seq);
    CHECK(keys == 3 && seq == 1);
    store_service(t0 + 5000);
    CHECK(file_size("STORE/TEST.STB") == 512);
    CHECK(store_del(s, 2) == 0 && store_del(s, 2) == -1);

    /* the same history with a new run: version 2 is loaded from TEST.STB; each slot file is opened once */
    opens = host_fopens;
    s = store_open("TEST", 256);
    CHECK(host_fopens == opens + 2);
    CHECK(store_get(s, 1, &v, 4) == 4 && v == 7);
    CHECK(store_get(s, 2, out, 4) == -1);      /* the temporary key is not saved */
    CHECK(store_get(s, 3, out, sizeof(out)) == 150);
    store_info(s, &keys, &used, &seq);
    CHECK(seq == 2);

    /* corrupt the new copy: the old one is used */
    {
        char p[512];
        FILE *f;

        snprintf(p, sizeof(p), "%s/STORE/TEST.STB", host_dir);
        f = fopen(p, "r+b");
        fseek(f, 30, SEEK_SET);
        fputc('!', f);
        fclose(f);
    }
    s = store_open("TEST", 256);
    store_info(s, &keys, &used, &seq);
    CHECK(seq == 1 && keys == 1);
    CHECK(store_get(s, 3, out, 4) == -1);
    for (i = 0; i < 3; i++)                    /* after the rollback writes go to the other file, not to the corrupted one */
        store_set(s, 10 + i, &i, 4, OMK_STORE_PERSIST);
    store_service(t0 + 20000);
    store_info(s, &keys, &used, &seq);
    CHECK(seq == 2 && keys == 4);
    /* the slot held a longer version before (192 bytes): the file keeps its length, zeros after the records */
    CHECK(file_size("STORE/TEST.STB") == 512);

    /* the newer version in the first slot (TEST.STA, version 3), an intact older one in the second: the first slot's
     * records are the ones loaded although the second file is read after it, and neither file is opened twice */
    v = 99;
    CHECK(store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
    store_service(t0 + 30000);
    store_info(s, &keys, &used, &seq);
    CHECK(seq == 3 && file_size("STORE/TEST.STA") == 512);
    opens = host_fopens;
    s = store_open("TEST", 256);
    CHECK(host_fopens == opens + 2);
    store_info(s, &keys, &used, &seq);
    v = 0;
    CHECK(seq == 3 && keys == 4 && store_get(s, 1, &v, 4) == 4 && v == 99);
    i = -1;
    CHECK(store_get(s, 12, &i, 4) == 4 && i == 2);

    /* both slot files have the fixed length: saves rewrite them in place (r+), nothing is removed or made */
    {
        u32 removes = host_removes, inplace = host_inplace;

        for (i = 0; i < 4; i++) {
            v = 100 + i;
            store_set(s, 1, &v, 4, OMK_STORE_PERSIST);
            store_service(t0 + 40000 + 2000 * i);
        }
        CHECK(host_removes == removes && host_inplace == inplace + 4);
        CHECK(file_size("STORE/TEST.STA") == 512 && file_size("STORE/TEST.STB") == 512);
    }

    /* both slot files gone while the store runs (another card, files removed on a computer): a save in place cannot
     * open its file and fails once; the next try makes the file anew, in its fixed length - not refused until a restart */
    {
        char p[512];

        snprintf(p, sizeof(p), "%s/STORE/TEST.STA", host_dir);
        remove(p);
        snprintf(p, sizeof(p), "%s/STORE/TEST.STB", host_dir);
        remove(p);
        for (i = 0; i < 4; i++) {           /* each slot: the failed try in place, then the new file */
            v = 200 + i;
            store_set(s, 1, &v, 4, OMK_STORE_PERSIST);
            store_service(t0 + 50000 + 2000 * i);
            store_service(t0 + 51000 + 2000 * i);
        }
        CHECK(file_size("STORE/TEST.STA") == 512 && file_size("STORE/TEST.STB") == 512);
        store_info(s, &keys, &used, &seq);
        CHECK(seq == 3 + 4 + 4);            /* version 3, the 4 saves in place, these 4 (a failed try counts none) */
    }

    /* the files of an older core (the exact length of their records) are read as they are; each is made again once,
     * in its fixed length, at its first save, and rewritten in place after that */
    {
        static const unsigned char rec[8 + 4] = {1, 0, OMK_STORE_PERSIST, 0, 4, 0, 0, 0, 42, 0, 0, 0};
        unsigned char img[20 + sizeof(rec)];
        u32 h[5] = {0x534b4d4f, 1 | 1 << 16, 5, sizeof(rec), 0}, removes, inplace;
        char p[512];
        FILE *f;

        h[4] = crc32_update(0, rec, sizeof(rec));
        memcpy(img, h, 20);
        memcpy(img + 20, rec, sizeof(rec));
        snprintf(p, sizeof(p), "%s/STORE/OLD.STA", host_dir);
        f = fopen(p, "wb");
        fwrite(img, 1, sizeof(img), f);
        fclose(f);
        s = store_open("OLD", 64);
        store_info(s, &keys, &used, &seq);
        v = 0;
        CHECK(seq == 5 && keys == 1 && store_get(s, 1, &v, 4) == 4 && v == 42);
        removes = host_removes;
        inplace = host_inplace;
        for (i = 0; i < 3; i++) {           /* versions 6 (STB, not there), 7 (STA, the old length), 8 (STB) */
            v = 50 + i;
            store_set(s, 1, &v, 4, OMK_STORE_PERSIST);
            store_service(t0 + 60000 + 2000 * i);
        }
        CHECK(host_removes == removes + 2 && host_inplace == inplace + 1);
        CHECK(file_size("STORE/OLD.STA") == 512 && file_size("STORE/OLD.STB") == 512);
        s = store_open("OLD", 64);
        store_info(s, &keys, &used, &seq);
        v = 0;
        CHECK(seq == 8 && store_get(s, 1, &v, 4) == 4 && v == 52);

        /* the firmware refuses the close (its file module failing): the save counts as failed, the version is not
         * taken, and it is tried again */
        host_fclose_rc = 0x0a0f;
        v = 60;
        store_set(s, 1, &v, 4, OMK_STORE_PERSIST);
        store_service(t0 + 70000);
        store_info(s, &keys, &used, &seq);
        CHECK(seq == 8);
        host_fclose_rc = 0;
        store_service(t0 + 70000 + 3000);   /* the first pause of a failing save: 3 s */
        store_info(s, &keys, &used, &seq);
        CHECK(seq == 9);
    }
}

/* No card: the log and a store try again with a growing pause, not at every loop; the card back - all is written */
static void test_backoff(void)
{
    omk_store *s, *a, *b;
    u32 before, tries, i, v = 1, keys, used, seq;
    long n;
    char *t;

    log_flush();
    log_close();                            /* the card goes away with the camera's power (sleep): the file is closed */
    log_printf(OMK_LOG_INFO, "kept while the card is away");
    host_no_card = 1;
    before = host_fopens;
    for (i = 0; i < 4 * 600; i++) {         /* ten minutes of core loops, 250 ms apart */
        drv_sleep(250);
        log_service(omk_ms());
    }
    tries = host_fopens - before;           /* at 0.5 s, then 1, 2, 4 ... 32 s apart, then every 60 s: 15 */
    CHECK((tries >= 13 && tries <= 17) || (fprintf(stderr, "log tries %u\n", tries), 0));
    host_no_card = 0;
    before = host_fopens;
    drv_sleep(250);
    log_service(omk_ms());
    CHECK(host_fopens == before);           /* the card is back, but the pause is not over ... */
    log_retry_now();
    log_service(omk_ms());
    CHECK(host_fopens == before + 1);       /* ... unless core says the card may be back */
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, " I kept while the card is away\r\n") && strstr(t, "log: the card takes the log again, after "));
    free(t);
    log_printf(OMK_LOG_INFO, "after the card came back");
    before = host_fopens;
    drv_sleep(600);
    log_service(omk_ms());                  /* no pause left: written when the log goes quiet, as always, to the */
    CHECK(host_fopens == before);           /* file still open */
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, "after the card came back"));
    free(t);

    s = store_open("BACK", 64);
    CHECK(s && store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
    host_no_card = 1;
    before = host_fopens;
    for (i = 0; i < 4 * 600; i++) {
        drv_sleep(250);
        store_service(omk_ms());
    }
    tries = host_fopens - before;           /* at 1.5 s, then 3, 6 ... 48 s apart, then every 60 s: 14 */
    CHECK((tries >= 12 && tries <= 16) || (fprintf(stderr, "store tries %u\n", tries), 0));
    host_no_card = 0;
    drv_sleep(250);
    store_service(omk_ms());
    CHECK(file_size("STORE/BACK.STA") == -1);
    store_retry_now();
    store_service(omk_ms());
    CHECK(file_size("STORE/BACK.STA") == 512);
    v = 2;                                  /* a save that worked ended the pauses: the next change after 1.5 s */
    CHECK(store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
    drv_sleep(1600);
    store_service(omk_ms());
    CHECK(file_size("STORE/BACK.STB") == 512);

    /* a value that keeps changing, each time within the 1.5 s delay: saved all the same, 12 s after the first change
     * not saved yet, and then every 12 s - not at every change, and not never */
    before = host_fopens;
    for (i = 0; i < 4 * 30; i++) {          /* 30 s, a change every 250 ms */
        v = 100 + i;
        CHECK(store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
        drv_sleep(250);
        store_service(omk_ms());
        if (i == 4 * 11)
            CHECK(host_fopens == before);   /* 11 s: not yet */
    }
    CHECK(host_fopens - before == 2 || (fprintf(stderr, "store saves %u\n", host_fopens - before), 0));
    drv_sleep(1600);                        /* the changes end: the last value after the usual delay */
    store_service(omk_ms());
    CHECK(host_fopens - before == 3);
    v = 0;
    CHECK(store_get(s, 1, &v, 4) == 4 && v == 100 + 4 * 30 - 1);

    /* the slot of a closed store (a module that failed to start) is reused empty */
    a = store_open("OLDONE", 64);
    CHECK(a && store_set(a, 5, &v, 4, OMK_STORE_PERSIST) == 0);
    store_close(a);
    b = store_open("NEWONE", 64);
    CHECK(b == a);
    store_info(b, &keys, &used, &seq);
    CHECK(keys == 0 && used == 0 && seq == 0 && store_get(b, 5, &v, 4) == -1);
    store_service(omk_ms() + 100000);
    CHECK(file_size("STORE/NEWONE.STA") == -1);   /* nothing changed in it: nothing to save */
}

/* Word-wise copies against a byte reference: every alignment, both directions of overlap; CRC-32 check value */
static void test_copy(void)
{
    u8 a[96], b[96], ref[96];
    int d, sft, n, i, bad = 0;

    for (d = 0; d < 8; d++)
        for (sft = 0; sft < 8; sft++)
            for (n = 0; n < 40; n++) {
                for (i = 0; i < 96; i++)
                    a[i] = ref[i] = (u8)(i * 7 + 1);
                memmove(ref + 16 + d, ref + 16 + sft, n);
                mem_copy(a + 16 + d, a + 16 + sft, n);
                bad += memcmp(a, ref, 96) != 0;
                for (i = 0; i < 96; i++)
                    b[i] = ref[i] = 0x55;
                memset(ref + d, 0xa7, n);
                mem_set(b + d, 0xa7, n);
                bad += memcmp(b, ref, 96) != 0;
            }
    CHECK(bad == 0);
    CHECK(crc32_update(0, "123456789", 9) == 0xcbf43926);
    CHECK(crc32_update(crc32_update(0, "1234", 4), "56789", 5) == 0xcbf43926);
}

static char *log_text(void)
{
    long n;

    log_flush();
    return read_file("LOG/CORE.LOG", &n);
}

/* Memory manager: 64 KB arena, firmware heap classes 8 x 128, 4 x 2048, 4 x 16384 from host_drv.c */
static void test_mem(void)
{
    u32 total, used, largest, full, i;
    omk_mem_info mi;
    char *t;
    void *a, *b, *c, *d, *big, *filler, *y[4];
    int hello, mod;

    host_region_size = 64 * 1024;
    mem_init();
    log_setup(1, OMK_LOG_DEBUG);
    mem_arena(&total, &used, &full);
    CHECK(total == 65504 && used == 0 && full == 65488);

    a = mem_alloc_for(MEM_OWNER_CORE, 100, 0);
    CHECK(a && ((uptr)a & 15) == 0);
    hello = mem_owner("HELLO", 4096);
    CHECK(hello == 1 && !strcmp(mem_owner_name(hello), "HELLO"));
    b = mem_alloc_for(hello, 1000, 0);
    c = mem_alloc_for(hello, 1000, 0);
    d = mem_alloc_for(hello, 3000, 0);         /* above the 4096 limit */
    CHECK(b && c && !d);
    mem_info(hello, &mi);
    CHECK(mi.used == 2 * 1024 && mi.allocs == 2 && mi.fails == 1 && mi.limit == 4096);
    memset(b, 0xab, 1000);
    memset(c, 0xcd, 1000);

    /* merging: the middle one, then the right and left neighbours */
    mem_free(b);
    mem_free(c);
    mem_free(a);
    mem_arena(&total, &used, &largest);
    CHECK(used == 0 && largest == full);
    mem_info(hello, &mi);
    CHECK(mi.used == 0 && mi.peak == 2048);

    /* MEM_LINES: the data starts and ends on a 64-byte boundary wherever the free block begins (after blocks of 16,
     * 32, 48 and 64 bytes of data), the piece left in front is a free block again, and everything merges back */
    for (i = 1; i <= 4; i++) {
        void *pre = mem_alloc_for(MEM_OWNER_CORE, 16 * i, 0), *after;
        u8 *img = mem_alloc_for(hello, 1000, MEM_IMAGE | MEM_LINES);
        u32 before_used;

        u8 *natural = (u8 *)pre + 16 * i + 16;              /* where the data would be without the flag */

        CHECK(pre && img && ((uptr)img & 63) == 0);
        CHECK(img == natural || (img - natural >= 64 && img - natural < 128));
        mem_info(hello, &mi);
        CHECK(mi.used == 1024 + 16);        /* 1000 up to 16 lines, and the header */
        if (img != natural) {               /* the piece in front is a free block: first fit takes it */
            after = mem_alloc_for(MEM_OWNER_CORE, 16, 0);
            CHECK((u8 *)after == natural);
            mem_free(after);
        }
        after = mem_alloc_for(MEM_OWNER_CORE, 200, 0);      /* too large for the piece: right behind the image */
        CHECK((u8 *)after == img + 1024 + 16);
        memset(img, 0xee, 1024);            /* the whole of its lines is the block's own */
        mem_arena(&total, &before_used, &largest);
        mem_free(after);
        mem_free(img);
        mem_free(pre);
        mem_arena(&total, &used, &largest);
        CHECK(before_used > used && used == 0 && largest == full);
    }
    /* the last free block of the arena, 2048 bytes: with the piece in front (112 bytes at most) 1920 always fit */
    a = mem_alloc_for(MEM_OWNER_CORE, 65488 - 2048 - 16, 0);
    mem_arena(&total, &used, &largest);
    CHECK(a && largest == 2048);
    b = mem_alloc_for(hello, 2048 - 128, MEM_IMAGE | MEM_LINES);
    CHECK(b && ((uptr)b & 63) == 0);
    mem_free_owner(hello, 0);
    mem_free(a);
    mem_arena(&total, &used, &largest);
    CHECK(used == 0 && largest == full);
    mem_info(hello, &mi);
    CHECK(mi.used == 0);

    /* double and foreign frees do not break the arena */
    a = mem_alloc_for(hello, 64, 0);
    mem_free(a);
    mem_free(a);
    b = mem_alloc_for(hello, 64, 0);
    memset(b, 0, 64);
    mem_free((char *)b + 32);
    mem_free(b);
    mem_arena(&total, &used, &largest);
    CHECK(used == 0 && largest == full);

    /* another CPU: refused, the block is left untouched */
    a = mem_alloc_for(hello, 64, 0);
    host_cpu = 1;
    CHECK(mem_alloc_for(hello, 64, 0) == 0);
    mem_free(a);
    host_cpu = 0;
    mem_arena(&total, &used, &largest);
    CHECK(used == 80);
    mem_free(a);

    /* firmware heap: disabled - refused, enabled - data only, with a limit and a reserve for the firmware */
    mod = mem_owner("PROFILES", 0);
    big = mem_alloc_for(mod, 60000, MEM_IMAGE);
    filler = mem_alloc_for(mod, 65504 - 60016 - 16, MEM_IMAGE);     /* the arena is fully used */
    CHECK(big && filler);
    mem_arena(&total, &used, &largest);
    CHECK(used == total && largest == 0);
    CHECK(mem_alloc_for(mod, 8000, 0) == 0);
    mem_setup(1, 8192);
    CHECK(mem_alloc_for(mod, 8000, MEM_IMAGE) == 0);    /* code and resources: arena only */
    for (i = 0; i < 4; i++)
        y[i] = mem_alloc_for(mod, 1000, 0);    /* class 2048: a quarter is left to the firmware */
    CHECK(y[0] && y[1] && y[2] && !y[3] && host_fw_out[1] == 3);
    mem_info(mod, &mi);
    CHECK(mi.fw_used == 3 * 1024);
    mem_setup(1, 3 * 1024 + 32);               /* 40 bytes with the header take 64, they do not fit */
    CHECK(mem_alloc_for(mod, 40, 0) == 0);      /* heap limit */
    mem_setup(1, 8192);
    CHECK(mem_alloc_for(mod, 20000, 0) == 0);   /* larger than a heap block */
    for (i = 0; i < 3; i++)
        mem_free(y[i]);
    CHECK(host_fw_out[1] == 0);
    mem_info(mod, &mi);
    CHECK(mi.fw_used == 0 && mi.used == 65504 && mi.peak == 65504 + 3 * 1024);

    /* service loop: repeated failures, arena fill level, the firmware heap taken by someone else */
    host_fw_out[2] = 3;
    mem_service(100000);
    mem_service(111000);
    host_fw_out[2] = 0;
    t = log_text();
    CHECK(t && strstr(t, " W memory: HELLO wants 3000 bytes, over its limit;"));
    CHECK(t && strstr(t, " W memory: HELLO 1 more failures, last 64 bytes"));   /* the first HELLO failure already happened */
    CHECK(t && strstr(t, " E memory: free ") && strstr(t, "from another cpu, block kept"));
    CHECK(t && strstr(t, "block header damaged or not in use"));
    CHECK(t && strstr(t, " W memory: PROFILES wants 8000 bytes; arena free"));
    CHECK(t && strstr(t, " W memory: PROFILES 4 more failures, last 20000 bytes"));
    CHECK(t && strstr(t, " W memory: arena 100% used, 0 bytes free, largest 0"));
    CHECK(t && strstr(t, " I firmware heap 16384: 1 of 4 blocks free, 0 of them ours in use"));
    CHECK_DEBUG(t && strstr(t, " D memory: PROFILES used 65504 peak 68576 allocs 5 fails 5 firmware heap 0"));
    CHECK(t && (LOG_MAX == OMK_LOG_DEBUG || !strstr(t, " D ")));   /* a release build writes no line of the debug level */
    free(t);
    mem_free(big);
    mem_free(filler);
    mem_arena(&total, &used, &largest);
    CHECK(used == 0 && largest == full);
}

/* Spare memory (both kinds): the driver's spare region apart from the arena, MEM_SPARE blocks there first, its marks and
 * headers watched, given up for the run when one is not as written (the driver told); a new start finds the run before's
 * marks; a range kept out (a memory probe's) leaves the region alone */
static void test_spare(void)
{
    u32 total, used, largest, w_total, w_used, w_largest, *mark;
    void *a, *w, *w2, *e, *f;
    char *t;

    host_region_size = 64 * 1024;
    host_w1_size = 256 * 1024;
    memset(host_w1, 0, sizeof(host_w1));
    host_mem_use[0] = host_mem_use[1] = -1;
    mem_init();
    log_setup(1, OMK_LOG_DEBUG);
    CHECK(host_mem_use[0] == 1 && host_mem_use[1] == -1);                    /* the arena at once, spare memory not yet */
    mem_arena(&total, &used, &largest);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_NONE && w_total == 0);
    w = mem_alloc_for(MEM_OWNER_CORE, 100, MEM_SPARE);                       /* none yet: the arena */
    CHECK(w && (u8 *)w >= host_heap && (u8 *)w < host_heap + sizeof(host_heap) && mem_spare_block(w) == 0);
    mem_free(w);
    CHECK(mem_spare_add() == 1 && host_mem_use[1] == 1);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_ON);
    CHECK(w_total == 256 * 1024 - 2 * 64 - 16 && w_used == 0 && w_largest == w_total - 16);
    mem_arena(&w_total, &w_used, &w_largest);
    CHECK(w_total == total && w_used == used && w_largest == largest);         /* the arena's figures: spare apart */
    a = mem_alloc_for(MEM_OWNER_CORE, 1000, MEM_LINES);
    e = mem_alloc_for(MEM_OWNER_CORE, 1000, MEM_LINES | MEM_ENGINE);           /* the engine's, not spare: the arena */
    w = mem_alloc_for(MEM_OWNER_CORE, 1000, MEM_LINES | MEM_ENGINE | MEM_SPARE);
    w2 = mem_alloc_for(MEM_OWNER_CORE, 200000, MEM_SPARE);                     /* larger than the arena */
    CHECK(a && (u8 *)a >= host_heap && (u8 *)a < host_heap + sizeof(host_heap) && mem_spare_block(a) == 0);
    CHECK(e && (u8 *)e >= host_heap && (u8 *)e < host_heap + sizeof(host_heap));
    CHECK(w && (u8 *)w >= host_w1 + 64 && (u8 *)w < host_w1 + 256 * 1024 - 64 && !((uptr)w & 63));
    CHECK(w2 && (u8 *)w2 > (u8 *)w && (u8 *)w2 + 200000 <= host_w1 + 256 * 1024 - 64);
    CHECK(mem_spare_block(w) == 1 && !strcmp(mem_where(w), "W1") && !strcmp(mem_where(a), "arena"));
    f = mem_alloc_for(MEM_OWNER_CORE, 100, MEM_SPARE | MEM_IMAGE);             /* no image in spare memory: the arena */
    CHECK(f && mem_spare_block(f) == 0);
    mem_free(f);
    f = mem_alloc_for(MEM_OWNER_CORE, 100000, MEM_SPARE);                      /* spare memory full: the arena is smaller */
    CHECK(!f);
    mem_spare(&w_total, &w_used, &w_largest);
    CHECK(w_used == 1024 + 16 + 200000 + 16);
    mem_arena(&total, &used, &largest);
    CHECK(used == 2 * (1024 + 16));
    mark = (u32 *)host_w1;
    CHECK(mark[0] == (0x4b4d3157u ^ (u32)(uptr)mark) && mem_spare_check() == 0);
    mem_free(w);
    mem_spare(&w_total, &w_used, &w_largest);
    CHECK(w_used == 200000 + 16 && mem_spare_check() == 0);
    /* a header written over: given up, the driver told, nothing more made there; the arena goes on */
    ((u32 *)w2)[-1] ^= 1;                                                      /* its magic */
    CHECK(mem_spare_check() == -1 && host_mem_use[1] == 0 && mem_spare_block(w2) == -1);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_LOST && w_largest == 0);
    w = mem_alloc_for(MEM_OWNER_CORE, 100, MEM_SPARE);
    CHECK(w && mem_spare_block(w) == 0);                                       /* the arena now */
    ((u32 *)w2)[-1] ^= 1;
    t = log_text();
    CHECK(t && strstr(t, " E memory: W1: the block header at ") && strstr(t, "is not as made: W1 given up for this run"));
    CHECK(t && strstr(t, " I memory: W1, spare memory for the image engine too: 262000 bytes"));
    free(t);
    /* a new start (a restart: RAM kept): the run before's marks found; a mark written over is found by mem_service's
     * check every 10 s */
    mem_init();
    CHECK(mem_spare_add() == 1);
    t = log_text();
    CHECK(t && strstr(t, "its marks of the run before found whole"));
    free(t);
    mem_service(omk_ms() + 5000);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_ON);
    mark[16 * 1024 * 4 - 1] = 0;                                               /* the last word of the end's mark */
    mem_service(omk_ms() + 9000);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_ON);           /* not yet: 10 s */
    mem_service(omk_ms() + 11000);
    CHECK(mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_LOST);
    t = log_text();
    CHECK(t && strstr(t, " E memory: W1: its mark at ") && strstr(t, " is 00000000, not "));
    free(t);
    mem_init();
    CHECK(mem_spare_add() == 1);
    t = log_text();
    CHECK(t && strstr(t, "its marks of the run before not there"));            /* a mark not whole: not "kept" */
    free(t);
    /* a range kept out (a memory probe's): the region left alone */
    mem_init();
    mem_keep_out((u32)(uptr)host_w1 + 0x1000, (u32)(uptr)host_w1 + 0x2000);
    CHECK(mem_spare_add() == 0 && mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_NONE);
    t = log_text();
    CHECK(t && strstr(t, " W memory: W1 (262144 bytes) left alone for this run: a range kept out (a probe's)"));
    free(t);
#ifdef OMK_DEBUG
    /* all of the memory kept out ([debug] spare = off, main.c): the line names the key, not a probe */
    mem_init();
    mem_keep_out(0, 0xffffffffu);
    CHECK(mem_spare_add() == 0);
    t = log_text();
    CHECK(t && strstr(t, " W memory: W1 (262144 bytes) left alone for this run: [debug] spare = off"));
    free(t);
#endif
    host_w1_size = 0;                                                         /* a platform without spare memory */
    mem_init();
    CHECK(mem_spare_add() == 0 && mem_spare(&w_total, &w_used, &w_largest) == MEM_SPARE_NONE);
    host_w1_size = 1 << 20;
}

#ifdef OMK_DEBUG
/* The memory probe (memprobe.c): read - hashes, then the pages that change; sample - written, the pages not as written,
 * the next run's count of pages that kept it; the range and W1's refusals; its crumbs */
static void probe_ini(const char *mode, u32 lo, u32 hi)
{
    char b[256];

    snprintf(b, sizeof(b), "[debug]\nmem_probe = %s\nmem_probe_lo = 0x%08x\nmem_probe_hi = 0x%08x\nmem_probe_pages = 3\n",
             mode, lo, hi);
    write_file("OMKIT.INI", b);
    CHECK(cfg_load() == 1);
}

static u32 probe_now;

static void probe_sweeps(u32 n)                /* n chunks: a chunk every 250 ms at most */
{
    u32 i;

    for (i = 0; i < n; i++) {
        probe_now += 250;
        mem_probe_service(probe_now);
        mem_probe_service(probe_now + 100);     /* too soon: nothing */
    }
}

static void test_memprobe(void)
{
    u32 lo = (u32)(uptr)host_w1 + 0x1000, i;
    u32 *w = (u32 *)(host_w1 + 0x1000);
    char *t;

    host_region_size = 64 * 1024;
    host_w1_size = 256 * 1024;
    mem_init();
    log_setup(1, OMK_LOG_DEBUG);
    memset(host_w1, 0x5a, sizeof(host_w1));
    memset(host_probe_crumb, 0, sizeof(host_probe_crumb));
    /* read: 8 pages, 3 a pass - sweep 0 in 3 passes */
    probe_ini("read", lo, lo + 0x8000);
    mem_probe_setup();
    probe_sweeps(3);
    CHECK(host_probe_crumb[0] == 0x4250524du && host_probe_crumb[1] == (1u << 28 | 1));
    for (i = 0; i < 0x8000 / 4; i++)
        CHECK(w[i] == 0x5a5a5a5au);                                           /* nothing written */
    w[0x1000 / 4 + 5] = 1;                                                    /* pages 1 and 2, and 7 */
    w[0x2000 / 4] = 2;
    w[0x7000 / 4 + 1023] = 3;
    probe_sweeps(3);
    w[0x1000 / 4 + 5] = 4;                                                    /* page 1 again: a change, not a new page */
    probe_sweeps(3);
    t = log_text();
    CHECK(t && strstr(t, " W mem probe: read ") && strstr(t, "(8 pages, 32768 bytes), 3 pages every 250 ms: nothing "
                                                           "written"));
    CHECK(t && strstr(t, "mem probe: sweep 0 at ") && strstr(t, "8 page hashes taken, digest "));
    {
        char want[96];

        snprintf(want, sizeof(want), "changed for the first time %08x..%08x %08x..%08x", lo + 0x1000, lo + 0x2fff,
                 lo + 0x7000, lo + 0x7fff);
        CHECK(t && strstr(t, want));
    }
    CHECK(t && strstr(t, ": 3 pages new, 3 of 8 pages changed so far (3 changes)"));
    CHECK(t && strstr(t, ": 0 pages new, 3 of 8 pages changed so far (4 changes)") == 0);   /* quiet: no line yet */
    free(t);
    /* sample: written at sweep 0 (none of it there before), then a word written over */
    mem_init();
    probe_ini("sample", lo, lo + 0x8000);
    mem_probe_setup();
    t = log_text();
    CHECK(t && strstr(t, "mem probe: crumbs of the run before: read, sweep 3, digest "));
    free(t);
    probe_sweeps(3);
    for (i = 0; i < 0x8000 / 4; i++)
        if (w[i] != mp_word(lo + 4 * i))
            break;
    CHECK(i == 0x8000 / 4 && w[0] && host_probe_crumb[1] == (2u << 28 | 1));
    w[0x3000 / 4 + 7] ^= 0x100;
    probe_sweeps(3);
    t = log_text();
    CHECK(t && strstr(t, "mem probe: sweep 0 at ") && strstr(t, "the sample written, 0 of 8 pages held it from the run "
                                                                "before"));
    {
        char want[128];

        snprintf(want, sizeof(want), "mem probe: page %08x: 1 words not as written, the first at %08x: %08x, not %08x",
                 lo + 0x3000, lo + 0x301c, mp_word(lo + 0x301c) ^ 0x100, mp_word(lo + 0x301c));
        CHECK(t && strstr(t, want));
    }
    CHECK(t && strstr(t, ": 1 pages new, 1 of 8 pages not as written so far"));
    free(t);
    CHECK(host_probe_crumb[2] == 1);
    /* the next run: 7 of 8 pages kept the sample */
    mem_init();
    mem_probe_setup();
    probe_sweeps(3);
    t = log_text();
    CHECK(t && strstr(t, "the sample written, 7 of 8 pages held it from the run before"));
    free(t);
    /* refused: a range out of the window, not whole pages; a probe keeps its range out of core's spare memory */
    mem_init();
    probe_ini("sample", lo - 0x2000, lo);
    mem_probe_setup();
    probe_ini("read", lo + 4, lo + 0x1000);
    mem_probe_setup();
    t = log_text();
    CHECK(t && strstr(t, "is not whole pages inside a window the driver allows (at most 1024 pages): no probe"));
    free(t);
    mem_init();
    probe_ini("read", lo, lo + 0x1000);
    mem_probe_setup();
    CHECK(mem_spare_add() == 0);
    t = log_text();
    CHECK(t && strstr(t, "memory: W1 (262144 bytes) left alone for this run: a range kept out (a probe's)"));
    free(t);
    host_w1_size = 1 << 20;
}
#endif

static u32 now_after(u32 ms)
{
    drv_sleep(ms);
    return omk_ms();
}

/* core/module.c is not linked here: record what power.c tells the modules */
static char power_trace[64];
static u32 npower;

void modules_power(u32 event)
{
    if (npower < sizeof(power_trace) - 1)
        power_trace[npower++] = "?ORSW"[event < 5 ? event : 0];
}

/* Power states (core/power.c): the hooks run "in a firmware task" (here: the same thread), the core task is power_service */
static void test_power(void)
{
    u32 now, t0;
    char *t;
    long len;

    log_setup(1, OMK_LOG_DEBUG);
    power_install();
    now = now_after(0);
    CHECK(power_service(now) == 1 && power_running());

    /* power-off */
    power_hook(POWER_HOOK_OFF, 1);
    CHECK(!power_running());
    CHECK(power_service(now = now_after(250)) == 0);       /* handled: last save, acknowledged, still not running */
    t0 = host_ticks;
    power_hook(POWER_HOOK_CARD_OFF, 0);                     /* gate: acknowledged already, no wait */
    CHECK(((host_ticks - t0) & 0x3fffffff) < 20000);

    /* nothing happened for 5 s: power-off cancelled, running again */
    CHECK(power_service(now = now_after(POWER_CANCEL_MS)) == 0);
    CHECK(power_service(now = now_after(250)) == 1);

    /* card unmount without the power-off hook: it is the signal; the core task does not answer, the gate gives up */
    t0 = host_ticks;
    power_hook(POWER_HOOK_CARD_OFF, 0);
    CHECK(((host_ticks - t0) & 0x3fffffff) >= POWER_GATE_MS * 1000 && ((host_ticks - t0) & 0x3fffffff) < (POWER_GATE_MS + 50) * 1000);
    CHECK(power_service(now = now_after(10)) == 0);
    CHECK(power_service(now = now_after(POWER_CANCEL_MS)) == 0);
    CHECK(power_service(now = now_after(250)) == 1);

    /* sleep and wake; the gate does not wait once the core task has acknowledged */
    power_hook(POWER_HOOK_SLEEP, 0);
    CHECK(!power_running());
    CHECK(power_service(now = now_after(250)) == 0);
    t0 = host_ticks;
    power_hook(POWER_HOOK_SLEEP_GATE, 300000);
    CHECK(((host_ticks - t0) & 0x3fffffff) < 20000);
    host_ticks = (host_ticks + 60000000) & 0x3fffffff;     /* a minute asleep */
    power_hook(POWER_HOOK_WAKE, 0);
    CHECK(power_service(now = now_after(250)) == 1);

    /* a long sleep: the tick counter wrapped 3 times unseen (it shows 60 s), the subprocessor clock 3281 s; the hooks wake
     * the core task */
    {
        extern int host_wakes;
        extern u32 host_rtc_sec;
        int wakes = host_wakes;
        u32 m0;

        host_rtc_sec = 1000;
        power_hook(POWER_HOOK_SLEEP, 0);
        CHECK(host_wakes == wakes + 1);
        CHECK(power_service(now = now_after(250)) == 0);
        host_ticks = (host_ticks + 60000000) & 0x3fffffff;
        host_rtc_sec += 3281;
        power_hook(POWER_HOOK_WAKE, 0);
        CHECK(host_wakes == wakes + 2);
        m0 = omk_ms();
        CHECK(power_service(now = now_after(250)) == 1);
        /* the correction by the subprocessor clock is a debug build's; a release build does not read that clock */
        CHECK_DEBUG(omk_ms() - m0 >= 3 * 1073742 && omk_ms() - m0 < 3 * 1073742 + 1000);
#ifndef OMK_DEBUG
        CHECK(omk_ms() - m0 < 1000 && host_rtc_reads == 0);
#endif
        /* a short sleep with the clock set forward by the user meanwhile: no whole turns, nothing added */
        power_hook(POWER_HOOK_SLEEP, 0);
        CHECK(power_service(now = now_after(250)) == 0);
        host_ticks = (host_ticks + 10000000) & 0x3fffffff;
        host_rtc_sec += 10 + 3600;
        power_hook(POWER_HOOK_WAKE, 0);
        m0 = omk_ms();
        CHECK(power_service(now = now_after(250)) == 1);
        CHECK(omk_ms() - m0 < 1000);
    }

    /* sleep prepared but never entered: running again after POWER_SLEEP_ABORT_MS */
    power_hook(POWER_HOOK_SLEEP, 0);
    CHECK(power_service(now = now_after(250)) == 0);
    CHECK(power_service(now = now_after(POWER_SLEEP_ABORT_MS - 500)) == 0);
    CHECK(power_service(now = now_after(500)) == 0);
    CHECK(power_service(now = now_after(250)) == 1);

    /* the lever flag: found at start (after the hooks), polled as a fallback, ignored while it stays set after a cancel */
    host_power_pending = 1;
    power_install();
    CHECK(!power_running());
    CHECK(power_service(now = now_after(250)) == 0);
    CHECK(power_service(now = now_after(POWER_CANCEL_MS)) == 0);   /* alive after 5 s: cancelled, flag still set */
    CHECK(power_service(now = now_after(250)) == 1);
    CHECK(power_service(now = now_after(250)) == 1);               /* ignored, no new power-off */
    host_power_pending = 0;
    CHECK(power_service(now = now_after(250)) == 1);
    host_power_pending = 1;                                         /* set again: the hook missed it - polled */
    CHECK(power_service(now = now_after(250)) == 0);
    host_power_pending = 0;
    CHECK(power_service(now = now_after(POWER_CANCEL_MS)) == 0);
    CHECK(power_service(now = now_after(250)) == 1);

    /* modules were told: off, resume (cancel), off, resume (card off without the hook), sleep, wake, sleep, wake (sleep
     * did not happen), off, resume (flag at start), off, resume (polled) */
    CHECK(!strcmp(power_trace, "ORORSWSWSWSWOROR") || (fprintf(stderr, "power trace %s\n", power_trace), 0));

    log_flush();
    t = read_file("LOG/CORE.LOG", &len);
    CHECK_DEBUG(t && strstr(t, "power: 1 of 1 hooks installed"));
    CHECK(t && strstr(t, "power: power-off already under way at start, modules wait"));
    CHECK(t && strstr(t, "power-off: power lever before core started, "));
    CHECK(t && strstr(t, "power: lever flag still set, ignored until it clears"));
    CHECK(t && strstr(t, "power-off: power lever flag (polled), "));
    CHECK_DEBUG(t && strstr(t, "power probe: lever 1, "));
#ifndef OMK_DEBUG
    CHECK(t && !strstr(t, "power probe") && host_probes == 0);   /* a release build never reads the probe words */
#endif
    CHECK(t && strstr(t, "power-off: power lever, "));
    CHECK(t && strstr(t, "power: card off, core ready, waited 0 ms"));
    CHECK(t && strstr(t, "power-off did not happen, running again"));
    CHECK(t && strstr(t, "power: card off, core not ready after 1000 ms, going on"));
    CHECK(t && strstr(t, "power-off: reason 0, "));
    CHECK(t && strstr(t, "sleep: card writes stopped"));
    CHECK(t && strstr(t, "power: sleep, core ready, waited 0 ms"));
    CHECK(t && strstr(t, "wake: result 0, 60"));
    CHECK(t && strstr(t, "sleep did not happen, running again"));
    free(t);
}

/* The optics probe's cached read (core/optics.c, [optics] probe = 2), one power-on a phase in the same folder:
 *   1 - run 7 starts; no arming before a job's report; then the arming: the line and the reports before it in the log
 *       file and "armed" in the store, both on the card, when the driver gets it; a read reported - armed again after the
 *       next report; power-off with the arming not taken;
 *   2 - the run before ended without a power-off while armed: counted as a reset, no arming any more in run 7;
 *   3 - [optics] run = 8: starts again, arms. The log file grows over the phases (one log for all power-ons) */
static int opt_arm_ok;
static int opt_store_armed(void);

/* drv_optics_arm: the log on the card has the reports before the arming and its own line, the store says "armed" */
static void opt_on_arm(void)
{
    long n;
    char *t = read_file("LOG/CORE.LOG", &n);

    opt_arm_ok = t && strstr(t, "optics: job report before the arming") &&
                 strstr(t, "optics: arming the cached read for the next job") && opt_store_armed() == 1;
    free(t);
}

/* "armed" of the store OPTICS on the card, -1 none; *reads its read count. Of the two copies the one saved last (the
 * record's own save count; one record, key 1: its value is right after the file header, 20 bytes, and the record
 * header, 8) */
static int opt_store_rec(u32 *reads)
{
    static const char *const name[2] = {"STORE/OPTICS.STA", "STORE/OPTICS.STB"};
    u32 w[6], best = 0;
    int k, armed = -1;
    long n;
    char *t;

    for (k = 0; k < 2; k++) {
        t = read_file(name[k], &n);
        if (t && n >= 28 + 24) {
            memcpy(w, t + 28, sizeof(w));
            if (w[5] > best) {
                best = w[5];
                armed = (int)w[1];
                if (reads)
                    *reads = w[2];
            }
        }
        free(t);
    }
    return armed;
}

static int opt_store_armed(void)
{
    return opt_store_rec(0);
}

static void test_optics(int phase)
{
    long n;
    char *t;
    u32 reads = 0;

    omk_dir(LOG_DIR);
    omk_dir(STORE_DIR);
    write_file("OMKIT.INI", phase < 3 ? "[optics]\nprobe = 2\nrun = 7\n" : "[optics]\nprobe = 2\nrun = 8\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = phase != 2;
    memset(&host_opt, 0, sizeof(host_opt));
    host_opt_on_arm = opt_on_arm;
    optics_setup();
    CHECK(host_opt_level == 2);
    optics_service(1000);
    CHECK(host_opt_arms == 0);              /* no report yet: nothing to have on the card first */
    log_printf(OMK_LOG_INFO, "optics: job report before the arming");
    host_opt.jobs = 1;
    optics_service(1250);
    if (phase == 2) {
        CHECK(host_opt_arms == 0);
        log_flush();
        t = read_file("LOG/CORE.LOG", &n);
        CHECK(t && strstr(t, "counted as a reset by the cached read") && strstr(t, "1 resets - off"));
        free(t);
        CHECK(opt_store_armed() == 0);
        return;
    }
    CHECK(host_opt_arms == 1 && opt_arm_ok);
    CHECK(opt_store_armed() == 1);          /* on the card before the driver got it */
    optics_service(1500);
    CHECK(host_opt_arms == 1);              /* armed, not taken: no second arming */
    /* the arming taken by a job: the read counted and "armed" cleared on the card at once */
    host_opt.armed = 0;
    host_opt.cached = host_opt.cached_same = 1;
    optics_service(1750);
    CHECK(host_opt_arms == 1 && opt_store_rec(&reads) == 0 && reads == 1);
    /* its report: the next arming - not while the log cannot be written, then 2 s later */
    host_opt.jobs = 2;
    opt_arm_ok = 0;
    host_no_card = 1;
    optics_service(2000);
    CHECK(host_opt_arms == 1 && opt_store_armed() == 0);
    host_no_card = 0;
    optics_service(2250);
    CHECK(host_opt_arms == 1);
    optics_service(4100);
    CHECK(host_opt_arms == 2 && opt_arm_ok);
    CHECK(opt_store_rec(&reads) == 1 && reads == 1);
    if (phase == 3) {
        log_flush();
        t = read_file("LOG/CORE.LOG", &n);
        CHECK(t && strstr(t, "cached read test run 8 starts"));
        free(t);
    }
}

/* The optics probe's bisection ([optics] bisect, core 1.34), one power-on a phase in the same folder:
 *   1 - run 1 starts at N (no step until armed); every substage is armed only with its line in the log and "armed" in the
 *       store on the card; a job ended with it - passed, the next one armed: N, A0, then A armed and the run "resets";
 *   2 - the run before ended without a power-off with A armed: "A RESET THE CAMERA", the stills stay at A0, no arming;
 *       the crumbs of the run before are logged (the memory kept them);
 *   3 - [optics] bisect = 2: starts again at N;
 *   4..6 - a run from C3: C3 (a test) resets, the bisection goes on; the worker made before W1 is armed, never at start;
 *       W1 resets - the end, the stills at C2; 7 - from W1 with no worker: stopped before it */
static void test_bisect(int phase)
{
    long n;
    char *t;
    u32 k;

    omk_dir(LOG_DIR);
    omk_dir(STORE_DIR);
    if (phase >= 4) {                       /* bisect_from; a test (C3) that resets: the bisection goes on; the worker */
        write_file("OMKIT.INI", phase < 7 ? "[optics]\nprobe = 1\nbisect = 3\nbisect_from = C3\n" :
                                            "[optics]\nprobe = 1\nbisect = 4\nbisect_from = W0\n");
        CHECK(cfg_load() == 1);
        log_setup(1, OMK_LOG_INFO);
        host_prev_ended = phase == 4 || phase == 7;
        host_opt_worker_rc = phase == 7 ? 4 : 0;
        host_opt_workers = 0;
        memset(&host_opt, 0, sizeof(host_opt));
        optics_setup();
        CHECK(host_opt_sub == DRV_OPTICS_C2);   /* until the arming: the one before C3 (or before W1, C3 being a test) */
        CHECK(host_opt_workers == 0);       /* not at start */
        optics_service(1000);
        if (phase == 4) {
            CHECK(host_opt_sub == DRV_OPTICS_C3 && host_opt_workers == 0);
            return;                         /* the "reset" with C3 armed */
        }
        log_flush();
        t = read_file("LOG/CORE.LOG", &n);
        if (phase == 5) {                   /* C3 marked; the worker made, then W0 armed; then the "reset" with W0 armed */
            CHECK(host_opt_sub == DRV_OPTICS_W0 && host_opt_workers == 1);
            CHECK(t && strstr(t, "bisection run 3 starts at C3") && strstr(t, "substage C3 RESET THE CAMERA") &&
                  strstr(t, "the test C3 reset the camera") && strstr(t, "substage W0 armed for the next still (the worker "
                  "task made first)") && strstr(t, "the worker task runs: id 119"));
            CHECK(t && strstr(t, "substage W0 armed") < strstr(t, "the worker task runs"));   /* armed on the card first */
        } else if (phase == 6) {            /* W0 is no test: the bisection ends there, the stills at C2 */
            CHECK(host_opt_sub == DRV_OPTICS_C2 && host_opt_workers == 0);
            CHECK(t && strstr(t, "substage W0 RESET THE CAMERA") && strstr(t, "W0 reset the camera, the stills stay at C2"));
        } else {                            /* no worker: stopped before W0, "armed" taken back, asked once */
            optics_service(4000);
            CHECK(host_opt_sub == DRV_OPTICS_C2 && host_opt_workers == 1);
            free(t);
            log_flush();
            t = read_file("LOG/CORE.LOG", &n);
            CHECK(t && strstr(t, "the worker task made but not answering yet (code 4)") &&
                  strstr(t, "bisection stopped before W0"));
        }
        free(t);
        return;
    }
    write_file("OMKIT.INI", phase < 3 ? "[optics]\nprobe = 1\nbisect = 1\n" : "[optics]\nprobe = 1\nbisect = 2\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = phase != 2;
    memset(&host_opt, 0, sizeof(host_opt));
    if (phase == 2) {                       /* the step's crumbs left by the run before */
        host_opt_crumb[0] = 0x4f435242u;
        host_opt_crumb[3] = 3 << 16 | DRV_OPTICS_A << 8 | 7;
    }
    optics_setup();
    CHECK(host_opt_level == 1);
    if (phase == 2) {
        CHECK(host_opt_sub == DRV_OPTICS_A0);
        for (k = 0; k < 4; k++)
            optics_service(1000 + 250 * k);
        CHECK(host_opt_sub == DRV_OPTICS_A0);
        log_flush();
        t = read_file("LOG/CORE.LOG", &n);
        CHECK(t && strstr(t, "substage A RESET THE CAMERA") && strstr(t, "the stills stay at A0"));
        CHECK(t && strstr(t, "crumbs of the run before") && strstr(t, "job 3 at A: last phase '250 ms busy'"));
        free(t);
        return;
    }
    CHECK(host_opt_sub == DRV_OPTICS_N);
    for (k = DRV_OPTICS_N; k <= DRV_OPTICS_A; k++) {
        optics_service(1000 + 1000 * k);    /* armed: its line on the card, "armed" in the store, then the driver */
        CHECK(host_opt_sub == k);
        t = read_file("LOG/CORE.LOG", &n);
        CHECK(t && strstr(t, k == DRV_OPTICS_N ? "substage N armed" : k == DRV_OPTICS_A0 ? "substage A0 armed" :
                                                                                         "substage A armed"));
        free(t);
        if (k == DRV_OPTICS_A)
            break;                          /* the "reset" with A armed: the process ends here */
        optics_service(1250 + 1000 * k);
        CHECK(host_opt_sub == k);           /* no job of it ended yet: no move */
        host_opt.ended[k]++;
        host_ui_state = DRV_UI_HALF;        /* the job ended, the application still in its half-press state */
        optics_service(1400 + 1000 * k);
        optics_service(1450 + 1000 * k);
        CHECK(host_opt_sub == k);           /* not passed: else the second call would have armed the next one */
        host_ui_state = 0;
        optics_service(1500 + 1000 * k);    /* passed; the next one armed at the next loop */
    }
    if (phase == 3) {
        log_flush();
        t = read_file("LOG/CORE.LOG", &n);
        CHECK(t && strstr(t, "bisection run 2 starts") && strstr(t, "substage A0 passed"));
        free(t);
    }
}

/* The optics schedule ([optics] schedule, no bisection): nothing of ours until the worker runs and its test is done;
 * then one entry a press - the next one only when a job ended and the application is in a lasting state; the loop's
 * length or W1's sleep given with each; bad entries left out; the last entry kept */
static void test_schedule(void)
{
    long n;
    char *t;
    u32 k;
    static const u32 want_sub[] = {DRV_OPTICS_W0, DRV_OPTICS_W1, DRV_OPTICS_W0, DRV_OPTICS_W1, DRV_OPTICS_C3};
    static const u32 want_loop[] = {0, 0, 0, 100000, 20000};
    static const u32 want_sleep[] = {0, 20, 0, 0, 0};

    omk_dir(LOG_DIR);
    write_file("OMKIT.INI", "[optics]\nprobe = 1\nworker_test = 1\n"
                            "schedule = W0, W1/s20, w0 bogus W1/5 W2/s5, W1/100000,C3/20000\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = 1;
    host_opt_worker_rc = 0;
    host_opt_workers = 0;
    host_ui_state = 0;
    memset(&host_opt, 0, sizeof(host_opt));
    optics_setup();
    CHECK(host_opt_level == 1 && host_opt_sub == DRV_OPTICS_N && host_opt_workers == 0);
    optics_service(1000);                   /* the worker made; its test still to do: nothing given */
    CHECK(host_opt_workers == 1 && host_opt_sub == DRV_OPTICS_N);
    optics_service(1250);                   /* the test (no worker in the host driver: "no worker") */
    optics_service(1500);
    CHECK(host_opt_sub == want_sub[0] && host_opt_loop == 0 && host_opt_sleep == 0);
    for (k = 1; k < 5; k++) {
        optics_service(2000 * k);
        CHECK(host_opt_sub == want_sub[k - 1]);  /* no job ended: no move */
        host_opt.ended[want_sub[k - 1]]++;
        host_ui_state = DRV_UI_HALF;        /* ended, the application still in its half-press state: no move */
        optics_service(2000 * k + 100);
        CHECK(host_opt_sub == want_sub[k - 1]);
        host_ui_state = 0;
        optics_service(2000 * k + 200);
        CHECK(host_opt_sub == want_sub[k] && host_opt_loop == want_loop[k] && host_opt_sleep == want_sleep[k]);
    }
    host_opt.ended[DRV_OPTICS_C3]++;
    optics_service(11000);
    CHECK(host_opt_sub == DRV_OPTICS_C3 && host_opt_loop == 20000);   /* the last one kept */
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, "optics: schedule of 5 entries, one a press; the worker task first"));
    CHECK(t && strstr(t, "'bogus' is not a substage") && strstr(t, "'W1/5' is not") && strstr(t, "'W2/s5' is not"));
    CHECK(t && strstr(t, "schedule 2 of 5: W1 with a sleep of 20 ms instead of the loop, given to the next press"));
    CHECK(t && strstr(t, "schedule 4 of 5: W1 with a loop of 100000 iterations"));
    CHECK(t && strstr(t, "schedule 5 of 5: C3 with a loop of 20000 iterations"));
    free(t);
}

/* The optics layer's settings ([optics] bloom, halation, ...; core/optics.c): 1 - strengths without a probe or a
 * schedule: the jobs get L4, the settings as given and as defaults, the log line; 2 - a schedule of layer substages
 * without strengths: the layer on, route 403, the byte positions given, a sigma below the transport's warned of */
extern drv_optics_layer_cfg host_opt_layer;
extern u8 host_look_str[2];
extern int host_look_str_on, host_look_rows;
extern u32 host_opt_str, host_opt_strs;

static void test_layer(int phase)
{
    long n;
    char *t;

    omk_dir(LOG_DIR);
    write_file("OMKIT.INI", phase == 1 ? "[optics]\nbloom = 5\nhalation = 2\nbloom_sigma = 80\nbloom_sigma2 = 200\n"
                                         "bloom_mix = 25\nhalation_cb = -50\n" :
                                         "[optics]\nroute = 403\nlayer_bytes = 120\nlayer_width = 648\n"
                                         "halation = 1\nhalation_sigma = 10\nlayer_cached = 1\n"
                                         "schedule = L0, L1, l2, L4\nread_ms = 70\nhalation_toe = 5\n"
                                         "halation_max = 60\nbloom_max = 250\njobs = both\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = 1;
    host_opt_worker_rc = 0;
    host_opt_sub = 99;
    memset(&host_opt_layer, 0, sizeof(host_opt_layer));
    memset(&host_opt, 0, sizeof(host_opt));
    optics_setup();
    CHECK(host_opt_level == 0);
    if (phase == 1) {
        CHECK(host_opt_sub == DRV_OPTICS_L4);
        CHECK(host_opt_layer.route == DRV_OPTICS_PAIR && host_opt_layer.width == 324);
        /* the keys not given: the field set's values (optics.c's OPT_*) */
        CHECK(host_opt_layer.order == (0u | 1u << 8 | 2u << 16) && host_opt_layer.gamma == 220);
        CHECK(host_opt_layer.tb == 180 && host_opt_layer.th == 240);
        CHECK(host_opt_layer.sb == (80u | 200u << 16) && host_opt_layer.mixb == 64 && host_opt_layer.sh == 45);
        CHECK(host_opt_layer.gb == 110 * 256 / 100 && host_opt_layer.gh == 220 * 256 / 100);   /* the strongest step's */
        CHECK(host_opt_layer.sbv == 5 && host_opt_layer.shv == 2);     /* a test's strengths in place of the rows' */
        CHECK(host_opt_layer.steps[0][0] == 20 && host_opt_layer.steps[0][4] == 100 && host_opt_layer.steps[1][0] == 10 &&
              host_opt_layer.steps[1][3] == 80 && host_opt_layer.steps[1][4] == 140);
        CHECK(host_opt_layer.day[0] == 95 && host_opt_layer.day[1] == 125 && host_opt_layer.day[2] == 60 &&
              host_opt_layer.day[3] == 140 && host_opt_layer.day[4] == 100 && host_opt_layer.day[5] == 100);
        CHECK(host_opt_layer.bench == 0 && host_look_rows == 1);
        CHECK(host_opt_layer.hcb == -50 * 256 / 100 && host_opt_layer.hcr == 42 * 256 / 100);
        CHECK(host_opt_layer.hcb2 == -40 * 256 / 100 && host_opt_layer.hcr2 == 75 * 256 / 100 && host_opt_layer.hcode == 70);
        CHECK(host_opt_layer.hcore == 1 && host_opt_layer.bcol == 300 * 256 / 100 && host_opt_layer.dark == 256);
        CHECK(host_opt_layer.read == 1 && host_opt_layer.read_us == 0 && host_opt_layer.cached == 1);
        CHECK(!host_opt_layer.btoe && host_opt_layer.bmax == 38 * 4095 / 100 && host_opt_layer.htoe == 3 * 4095 / 100 &&
              host_opt_layer.hmax == 60 * 4095 / 100);
        CHECK(host_opt_layer.jobs == DRV_OPTICS_JOBS_FIRST);           /* the second job of RAW+JPEG without the layer */
        CHECK(host_opt_layer.lcached == 1);
        CHECK(host_opt_layer.em == 32 && host_opt_layer.bdark == 80 * 256 / 100 && host_opt_layer.hfirst == 1);
        CHECK(host_opt_layer.emb == 4);                                 /* each its own source */
        CHECK(host_opt_layer.tmix == 50 * 256 / 100 && host_opt_layer.st == 400);   /* half of Bloom in the tail */
        CHECK(host_opt_layer.haze == 0);                                /* no haze */
    } else {
        CHECK(host_opt_sub == DRV_OPTICS_N);    /* the schedule's first entry later */
        CHECK(host_opt_layer.route == DRV_OPTICS_403 && host_opt_layer.width == 400);   /* 648 clamped to 400 */
        CHECK(host_opt_layer.order == (1u | 2u << 8 | 0u << 16) && host_opt_layer.gb == 110 * 256 / 100);
        CHECK(host_opt_layer.sbv == DRV_OPTICS_ROWS && host_opt_layer.shv == 1);
        CHECK(host_opt_layer.lcached == 1);
        CHECK(host_opt_layer.htoe == 5 * 4095 / 100 && host_opt_layer.hmax == 60 * 4095 / 100);
        CHECK(host_opt_layer.bmax == 200 * 4095 / 100 && !host_opt_layer.btoe);   /* 250 clamped to 200 */
        CHECK(host_opt_layer.jobs == DRV_OPTICS_JOBS_BOTH);
    }
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, "optics: layer: route"));
    CHECK(t && strstr(t, "the layer read and written through the CACHED view"));   /* the default too */
    if (phase == 1)
        CHECK(t && strstr(t, "optics: probe level 0: a step in the look's stills on the mask route; the stills get L4") &&
              strstr(t, "optics: layer: the strength's curve after the blur (percent of white; 0 - none): Bloom toe 0, "
                        "at most 38; Halation toe 3, at most 60") &&
              strstr(t, "optics: layer: jobs = first - the second job of a RAW+JPEG press (the ORF's preview) without "
                        "the layer") && strstr(t, "picture read on, 2 rows a cell") &&
              !strstr(t, "read_ms is not taken"));
    else if (!(t && strstr(t, "optics: layer: read_ms is not taken") && strstr(t, "Halation toe 5, at most 60") &&
               strstr(t, "jobs = both - both jobs")))
        CHECK(0);
    else
        CHECK(t && strstr(t, "layer_width = 648 out of 42..400") && strstr(t, "Halation sigma 10 px is below the layer's "
                                                                           "smallest") && strstr(t, "schedule of 4 entries"));
    free(t);
}

static omk_mod mono_mod;
static u8 mono_block[OMK_ISPB_SIZE];

/* The field's INI: [optics] layer = on without strengths - the strengths are the look's rows' (given to the driver
 * when they change), the steps and the day's keys read, bad ones logged and the defaults taken */
static void test_layer_rows(void)
{
    long n;
    char *t;
    u32 i;

    omk_dir(LOG_DIR);
    write_file("OMKIT.INI", "[optics]\nlayer = on\nbloom_steps = 10, 20, 30, 40, 250\nhalation_steps = 1, 2\n"
                            "day_mean = 60, 120\nday_share = 9, 3\nday_halation = 35\nbench = 1\nbloom_tail = 95\n"
                            "bloom_haze = 30\nbloom_emission = 4\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = 1;
    host_opt_worker_rc = 0;
    host_opt_sub = 99;
    host_look_rows = 0;
    host_look_str_on = 0;
    host_opt_str = 0xffffffffu;
    host_opt_strs = 0;
    memset(&host_opt_layer, 0, sizeof(host_opt_layer));
    memset(&host_opt, 0, sizeof(host_opt));
    optics_setup();
    CHECK(host_opt_sub == DRV_OPTICS_L4 && host_look_rows == 1);
    CHECK(host_opt_layer.sbv == DRV_OPTICS_ROWS && host_opt_layer.shv == DRV_OPTICS_ROWS);
    CHECK(host_opt_layer.steps[0][0] == 10 && host_opt_layer.steps[0][3] == 40 && host_opt_layer.steps[0][4] == 200);
    CHECK(host_opt_layer.steps[1][0] == 10 && host_opt_layer.steps[1][4] == 140);    /* not five: the default */
    CHECK(host_opt_layer.day[0] == 60 && host_opt_layer.day[1] == 120 && host_opt_layer.day[2] == 60 &&
          host_opt_layer.day[3] == 140 && host_opt_layer.day[4] == 100 && host_opt_layer.day[5] == 35);
    CHECK(host_opt_layer.bench == 1 && host_opt_layer.tmix == 90 * 256 / 100);   /* the tail at most 90 % */
    CHECK(host_opt_layer.haze == 25 * 4096 / 100);                  /* the haze at most 25 % */
    CHECK(host_opt_layer.emb == 4 && host_opt_layer.em == 32);      /* Bloom's own source, the halation's own default */
    CHECK(!optics_route());
    optics_service(1000);                   /* the look gives nothing yet: 0, 0 */
    CHECK(host_opt_str == 0 && host_opt_strs == 1 && !optics_route());
    host_look_str_on = 1;
    host_look_str[0] = 3;
    host_look_str[1] = 1;
    optics_service(1250);
    optics_service(1500);                   /* given once */
    CHECK(host_opt_str == (3u | 1u << 8) && host_opt_strs == 2 && optics_route());
    /* a black-and-white preset's tables in force (isp_mono, the look's grain's rule): the same strengths again, now with
     * mono - the halation without colour; back to colour tables: without */
    host_isp_ok = 1;
    mono_mod.state = MOD_LOADING;
    memset(mono_block, 0, sizeof(mono_block));
    mono_block[OMK_ISPB_PRESENT] = OMK_ISPB_P_GAINS;    /* the Cb/Cr gains set, Cb's 0: black and white */
    mono_block[OMK_ISPB_CR] = 1;
    CHECK(isp_override(&mono_mod, mono_block, OMK_ISPB_SIZE) == 0 && isp_mono());
    optics_service(1600);
    CHECK(host_opt_str == (3u | 1u << 8 | 1u << 16) && host_opt_strs == 3 && optics_route());
    CHECK(isp_override(&mono_mod, 0, 0) == 0 && !isp_mono());
    optics_service(1700);
    CHECK(host_opt_str == (3u | 1u << 8) && host_opt_strs == 4);
    /* card170: a look's tables with the gamma and the tone (isp_white): their white goes with the strengths - gamma 3200
     * at its last node, a straight tone (node i 4 i): Y 3200, the tone at node 200, 800 of 1023 - code 199 */
    memset(mono_block, 0, sizeof(mono_block));
    mono_block[OMK_ISPB_PRESENT] = OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE;
    for (i = 0; i < 3; i++) {
        mono_block[OMK_ISPB_GAMMA + 512 * i + 510] = 3200 & 0xff;
        mono_block[OMK_ISPB_GAMMA + 512 * i + 511] = 3200 >> 8;
    }
    for (i = 0; i < 256; i++) {
        mono_block[OMK_ISPB_TONE + 2 * i] = (u8)(4 * i);
        mono_block[OMK_ISPB_TONE + 2 * i + 1] = (u8)(4 * i >> 8);
    }
    CHECK(omk_ispb_white(mono_block) == 199);
    CHECK(isp_override(&mono_mod, mono_block, OMK_ISPB_SIZE) == 0 && isp_white() == 199 && !isp_mono());
    optics_service(1720);
    CHECK(host_opt_str == (3u | 1u << 8 | 199u << 24) && host_opt_strs == 5);
    mono_block[OMK_ISPB_PRESENT] = OMK_ISPB_P_GAMMA;    /* no tone: the picture mode's own - not known */
    CHECK(omk_ispb_white(mono_block) == 0);
    CHECK(isp_override(&mono_mod, 0, 0) == 0 && !isp_white());
    optics_service(1740);
    CHECK(host_opt_str == (3u | 1u << 8) && host_opt_strs == 6);
    host_look_str[0] = 0;
    host_look_str[1] = 0;
    optics_service(1750);
    CHECK(host_opt_str == 0 && host_opt_strs == 7 && !optics_route());
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, "optics: layer: Bloom by the look's rows (threshold 180"));
    CHECK(t && strstr(t, "optics: layer: strengths 1..5 - Bloom 10 20 30 40 200%, Halation 10 19 34 80 140% of the gains; "
                         "the bench on"));
    CHECK(t && strstr(t, "optics: layer: a day scene (mean Y 60..120 or 6..14% at code 200): Bloom 100%, "
                         "Halation 35% of the gains"));
    CHECK(t && strstr(t, "tail 90% of sigma 400, haze 25%)"));
    CHECK(t && strstr(t, "optics: the look's white now: code 199 (its tables"));
    CHECK(t && strstr(t, "optics: layer: the look's white auto (its tables', else the shelf of the layer's Y)"));
    CHECK(t && strstr(t, "optics: layer: Bloom's own source - the emission of a blown pixel as 4 whites"));
    CHECK(t && strstr(t, "optics: the look's strengths now: Bloom 3, Halation 1, black and white (the halation without "
                         "colour)"));
    CHECK(t && strstr(t, "halation_steps: not five numbers") && strstr(t, "'9, 3': not two numbers"));
    CHECK(t && strstr(t, "optics: the look's strengths now: Bloom 3, Halation 1"));
    CHECK(t && strstr(t, "optics: the look's strengths now: Bloom 0, Halation 0 (no step in its stills)"));
    free(t);
}

/* The layer without an [optics] section (1; with the sample's, 2: the same) - on, the field set's values, the stills get
 * L4, the look's optics rows wanted, the worker made by the service; 3 - a release build with a debug build's keys:
 * none read, one warning; 4 - layer = off: nothing installed. For both build kinds but 3 */
extern u32 host_opt_installs;

static void test_layer_default(int phase)
{
    long n;
    char *t;

    omk_dir(LOG_DIR);
    if (phase == 1)
        write_file("OMKIT.INI", "[core]\nlog = on\n");
    else if (phase == 3)
        write_file("OMKIT.INI", "[optics]\nprobe = 2\nbisect = 3\nschedule = W0, L4:A\nbloom = 5\nhalation = 5\nbench = 1\n"
                                "route = 403\nlayer_width = 100\nlayer_bytes = 210\nread = 0\nread_cached = 0\n"
                                "layer_cached = 0\ngamma = 300\nworker_test = 3\nbloom_gain = 90\n"
                                "[optics.A]\nbloom_gain = 500\n");
    else if (phase == 4)
        write_file("OMKIT.INI", "[optics]\nlayer = off\n");
    CHECK(cfg_load() == (phase == 2 ? 0 : 1));              /* 2: no file - the sample written and taken */
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = 1;
    host_opt_worker_rc = 0;
    host_opt_sub = 99;
    host_look_rows = 0;
    host_opt_installs = 0;
    memset(&host_opt_layer, 0, sizeof(host_opt_layer));
    memset(&host_opt, 0, sizeof(host_opt));
    optics_setup();
    if (phase == 4) {
        CHECK(host_opt_installs == 0 && host_opt_sub == 99 && host_look_rows == 0 && !optics_route());
        optics_service(1000);
        CHECK(host_opt_installs == 0 && host_probes == 0);
        return;
    }
    CHECK(host_opt_installs == 1 && host_opt_level == 0 && host_opt_sub == DRV_OPTICS_L4 && host_look_rows == 1);
    CHECK(host_opt_layer.sbv == DRV_OPTICS_ROWS && host_opt_layer.shv == DRV_OPTICS_ROWS && host_opt_layer.bench == 0);
    /* the transport's switches: the field's */
    CHECK(host_opt_layer.route == DRV_OPTICS_PAIR && host_opt_layer.width == 324 && host_opt_layer.gamma == 220);
    CHECK(host_opt_layer.order == (0u | 1u << 8 | 2u << 16));
    CHECK(host_opt_layer.read == 1 && host_opt_layer.cached == 1 && host_opt_layer.lcached == 1);
    /* the field set (card173, variant A) */
    CHECK(host_opt_layer.tb == 180 && host_opt_layer.sb == 90 && host_opt_layer.mixb == 0);
    CHECK(host_opt_layer.gb == (phase == 3 ? 90 : 110) * 256 / 100 && host_opt_layer.bdark == 80 * 256 / 100);
    CHECK(host_opt_layer.tmix == 50 * 256 / 100 && host_opt_layer.st == 400 && host_opt_layer.haze == 0);
    CHECK(host_opt_layer.btoe == 0 && host_opt_layer.bmax == 38 * 4095 / 100 && host_opt_layer.bcol == 300 * 256 / 100);
    CHECK(host_opt_layer.th == 240 && host_opt_layer.sh == 45 && host_opt_layer.mixh == 0);
    CHECK(host_opt_layer.gh == 220 * 256 / 100 && host_opt_layer.dark == 256);
    CHECK(host_opt_layer.hcb == -24 * 256 / 100 && host_opt_layer.hcr == 42 * 256 / 100);
    CHECK(host_opt_layer.hcb2 == -40 * 256 / 100 && host_opt_layer.hcr2 == 75 * 256 / 100 && host_opt_layer.hcode == 70);
    CHECK(host_opt_layer.hcore == 1 && host_opt_layer.htoe == 3 * 4095 / 100 && host_opt_layer.hmax == 60 * 4095 / 100);
    /* the sample says emission = 16: the common key is then the default of both, and both are given there */
    CHECK(host_opt_layer.emb == 4 && host_opt_layer.em == 32 && host_opt_layer.hfirst == 1);
    CHECK(host_opt_layer.steps[0][0] == 20 && host_opt_layer.steps[0][1] == 32 && host_opt_layer.steps[0][2] == 50 &&
          host_opt_layer.steps[0][3] == 71 && host_opt_layer.steps[0][4] == 100);
    CHECK(host_opt_layer.steps[1][0] == 10 && host_opt_layer.steps[1][1] == 19 && host_opt_layer.steps[1][2] == 34 &&
          host_opt_layer.steps[1][3] == 80 && host_opt_layer.steps[1][4] == 140);
    CHECK(host_opt_layer.day[0] == 95 && host_opt_layer.day[1] == 125 && host_opt_layer.day[2] == 60 &&
          host_opt_layer.day[3] == 140 && host_opt_layer.day[4] == 100 && host_opt_layer.day[5] == 100);
    CHECK(host_opt_layer.white == DRV_OPTICS_WHITE_AUTO && host_opt_layer.jobs == DRV_OPTICS_JOBS_FIRST);
    optics_service(1000);                                   /* the worker task made: the card is not in use */
    CHECK(host_opt_workers == 1);
    optics_service(1250);
    CHECK(host_opt_workers == 1);
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
#ifdef OMK_DEBUG
    CHECK(t && strstr(t, "optics: layer: Bloom by the look's rows (threshold 180, sigma 90 + 0 at 0%, gain 110% at 5"));
    CHECK(t && strstr(t, "optics: probe level 0: a step in the look's stills on the mask route; the stills get L4"));
#else
    CHECK(t && strstr(t, phase == 3 ?
                      "optics: Bloom and Halation on: the strengths by the look's rows; Bloom threshold 180, sigma 90, "
                      "gain 90; Halation threshold 240, sigma 45, gain 220\r\n" :
                      "optics: Bloom and Halation on: the strengths by the look's rows; Bloom threshold 180, sigma 90, "
                      "gain 110; Halation threshold 240, sigma 45, gain 220\r\n"));
    CHECK(t && !strstr(t, "optics: layer: ") && !strstr(t, "optics: probe") && !strstr(t, "optics: schedule") &&
          !strstr(t, "optics: bisect"));
    CHECK(host_probes == 0);                                /* no word of the camera's state read */
    if (phase == 3)
        CHECK(t && strstr(t, " W config: [optics]: 14 keys are not a release build's and are not read (the first: probe)"));
    else
        CHECK(t && !strstr(t, "are not a release build's"));
#endif
    CHECK(t && strstr(t, "optics: the worker task runs: id "));
    free(t);
}

/* The layer's further sets: schedule entries L4:X take [optics.X] over [optics] (a key not given there is [optics]'s),
 * the press of each entry gets its set; bad set entries left out */
extern drv_optics_layer_cfg host_opt_sets[DRV_OPTICS_SETS + 1];
extern u32 host_opt_nsets, host_opt_set;

static void test_layer_sets(void)
{
    long n;
    char *t;
    u32 k;
    static const u32 want_sub[] = {DRV_OPTICS_N, DRV_OPTICS_L4, DRV_OPTICS_L4, DRV_OPTICS_L4, DRV_OPTICS_L2};
    static const u32 want_set[] = {0, 0, 1, 2, 1};

    omk_dir(LOG_DIR);
    write_file("OMKIT.INI", "[optics]\nbloom = 3\nhalation = 3\nemission = 0\nbloom_dark = 0\nhalation_first = 0\n"
                            "bloom_tail = 0\nschedule = N, L4, L4:A, L4:b, L4:Z, W1:A, L2:A\n"
                            "[optics.A]\nbloom = 5\nemission = 16\nbloom_tail = 30\nbloom_tail_sigma = 250\n"
                            "bloom_dark = 80\n[optics.B]\nhalation_gain = 3000\nhalation_first = 1\n");
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_prev_ended = 1;
    host_opt_worker_rc = 0;
    host_ui_state = 0;
    host_opt_nsets = 0;
    host_opt_set = 99;
    memset(host_opt_sets, 0, sizeof(host_opt_sets));
    memset(&host_opt_layer, 0, sizeof(host_opt_layer));
    memset(&host_opt, 0, sizeof(host_opt));
    optics_setup();
    CHECK(host_opt_nsets == 2);
    CHECK(host_opt_layer.em == 0 && host_opt_layer.bdark == 0 && host_opt_layer.hfirst == 0 && host_opt_layer.tmix == 0);
    CHECK(host_opt_layer.gb == 110 * 256 / 100 && host_opt_layer.sbv == 3 && host_opt_layer.shv == 3);
    CHECK(host_opt_sets[1].sbv == 5 && host_opt_sets[1].shv == 3 && host_opt_sets[1].gh == 220 * 256 / 100);
    CHECK(host_opt_sets[1].em == 16 && host_opt_sets[1].tmix == 30 * 256 / 100 && host_opt_sets[1].st == 250);
    CHECK(host_opt_sets[1].bdark == 80 * 256 / 100 && host_opt_sets[1].hfirst == 0 && host_opt_sets[1].th == 240);
    CHECK(host_opt_sets[2].gh == 3000 * 256 / 100 && host_opt_sets[2].hfirst == 1 && host_opt_sets[2].em == 0);
    CHECK(host_opt_sets[2].tmix == 0 && host_opt_sets[2].st == 0);
    optics_service(1000);                   /* the worker made, the first entry given */
    CHECK(host_opt_sub == want_sub[0] && host_opt_set == want_set[0]);
    for (k = 1; k < 5; k++) {
        host_opt.ended[want_sub[k - 1]]++;
        optics_service(2000 * k);
        CHECK(host_opt_sub == want_sub[k] && host_opt_set == want_set[k]);
    }
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, "optics: schedule of 5 entries"));
    CHECK(t && strstr(t, "'L4:Z' is not a substage") && strstr(t, "'W1:A' is not a substage"));
    CHECK(t && strstr(t, "optics: layer settings A: Bloom 5, a test (threshold 180, sigma 90 + 0 at 0%, gain 110% at 5, "
                         "80% less on white; tail 30% of sigma 250, haze 0%)"));
    CHECK(t && strstr(t, "optics: layer settings B: Halation 3, a test") && strstr(t, "before Bloom"));
    CHECK(t && strstr(t, "optics: layer settings A: the source - the emission of a blown pixel as 16 whites"));
    CHECK(t && strstr(t, "schedule 3 of 5: L4 with the settings A given to the next press"));
    CHECK(t && strstr(t, "schedule 4 of 5: L4 with the settings B given"));
    free(t);
}

#ifdef OMK_DEBUG
/* A .DSP image (core/dsp.c's format) of one row, parameters of par bytes at 0x1600, a result of res bytes at 0x1f00 */
static void write_dsp(const char *name, u32 par, u32 res)
{
    static unsigned char b[128];
    char p[512];
    u32 crc, i;
    FILE *f;

    memset(b, 0, sizeof(b));
    memcpy(b, "OMKD", 4);
    b[4] = 1;                               /* format */
    b[6] = 64;                              /* head */
    b[8] = 1;                               /* words */
    b[12] = 64;                             /* row */
    b[14] = 40;                             /* word */
    b[16] = (unsigned char)par;
    b[18] = 0x00, b[19] = 0x16;             /* param_local 0x1600 */
    b[24] = (unsigned char)res;
    b[26] = 0x00, b[27] = 0x1f;             /* result_local 0x1f00 */
    memcpy(b + 40, "K4F", 3);
    b[64] = 0x11;                           /* the word: any bytes, its row's tail zero */
    crc = crc32_update(0, b, sizeof(b));
    for (i = 0; i < 4; i++)
        b[36 + i] = (unsigned char)(crc >> 8 * i);
    omk_dir("DSP");
    snprintf(p, sizeof(p), "%s/DSP/%s", host_dir, name);
    f = fopen(p, "wb");
    fwrite(b, 1, sizeof(b), f);
    fclose(f);
}

/* [optics] dsp_probe, dsp_rows, dsp_y (a debug build's): the keys, the step installed with the layer off (substage A),
 * the image and its blocks given to the driver after the DSP service's start; each failure turns the probe off and the
 * step with it. Phases, each on its own empty "card": 1 - copy, dsp_rows above the copy's limit, a row given, the service
 * not started; 2 - frame, the defaults, the image on the card; 3 - copy, the image's parameters not the probe's;
 * 4 - an unknown kind; 5 - copy with the image: the copy's block */
static void test_dsp_probe(int phase)
{
    static const char *const ini[5] = {
        "[optics]\nlayer = off\ndsp_probe = copy\ndsp_rows = 100\ndsp_y = 50\n",
        "[optics]\nlayer = off\ndsp_probe = frame\n",
        "[optics]\nlayer = off\ndsp_probe = copy\n",
        "[optics]\nlayer = off\ndsp_probe = both\n",
        "[optics]\nlayer = off\ndsp_probe = copy\ndsp_rows = 8\n",
    };
    long n;
    char *t;

    omk_dir(LOG_DIR);
    write_file("OMKIT.INI", ini[phase - 1]);
    if (phase == 2 || phase == 5)
        write_dsp("K4F.DSP", 12, 16);
    if (phase == 3)
        write_dsp("K4F.DSP", 8, 16);
    CHECK(cfg_load() == 1);
    log_setup(1, OMK_LOG_INFO);
    host_opt_sub = 99;
    host_opt_installs = 0;
    host_optdsps = 0;
    optics_setup();
    if (phase == 4) {
        CHECK(host_opt_installs == 0 && host_opt_sub == 99);
    } else {
        CHECK(host_opt_installs == 1 && host_opt_level == 0 && host_opt_sub == DRV_OPTICS_A);
    }
    host_dsp_init = 0;
    if (phase != 1)
        dsp_start();
    optics_dsp_setup();
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t != 0);
    if (!t)
        return;
    switch (phase) {
    case 1:
        CHECK(strstr(t, "optics: dsp_rows = 100 out of 1..64, 64 taken"));
        CHECK(strstr(t, "optics: dsp probe copy: 64 rows from row 50 (-1: the middle)"));
        CHECK(strstr(t, "dsp: K4F.DSP: the service not started: no probe"));
        CHECK(strstr(t, "optics: dsp probe off (code -2): the stills get no step of ours"));
        CHECK(host_optdsps == 0 && host_opt_sub == DRV_OPTICS_N);
        break;
    case 2:
        CHECK(strstr(t, "optics: dsp probe frame: 16 rows from row -1 (-1: the middle)"));
        CHECK(strstr(t, "dsp: K4F.DSP kept for the optics probe: program "));
        CHECK(strstr(t, "optics: dsp probe on: job 13's setter NOT in place (-2)"));   /* the host's driver: -2 */
        CHECK(host_optdsps == 1 && host_optdsp.mode == DRV_OPTICS_DSP_FRAME && host_optdsp.rows == 16);
        CHECK(host_optdsp.y == DRV_OPTICS_DSP_MIDDLE && host_optdsp.wait_ms == 200 && !host_optdsp.copy);
        CHECK(host_optdsp.par && !(host_optdsp.par & 63) && host_optdsp.prog && !(host_optdsp.prog & 63));
        CHECK(host_optdsp.par_local == 0x1600 && host_optdsp.res_local == 0x1f00 && host_opt_sub == DRV_OPTICS_A);
        break;
    case 3:
        CHECK(strstr(t, "dsp: K4F.DSP: parameters 8 bytes and result 16, the probe wants 12 and 16: no probe"));
        CHECK(strstr(t, "optics: dsp probe off (code -8)") && host_optdsps == 0 && host_opt_sub == DRV_OPTICS_N);
        break;
    case 4:
        CHECK(strstr(t, "optics: dsp_probe = both unknown (0, copy, frame, raw): no probe"));
        CHECK(!strstr(t, "optics: dsp probe ") && host_optdsps == 0);
        break;
    case 5:
        CHECK(host_optdsps == 1 && host_optdsp.mode == DRV_OPTICS_DSP_COPY && host_optdsp.rows == 8);
        CHECK(host_optdsp.copy && !(host_optdsp.copy & 63) && host_optdsp.copy_bytes == 8 * 10368);
        break;
    }
    free(t);
}
#endif

/* The hold of core's card writes in a half-press or a transition (power_ui_hold), both builds (the owner's decision
 * 2026-11-27): held from the first pass in the state, UI_SETTLE_MS (0.5 s) after it, at most UI_HOLD_MAX_MS (6 s) of a
 * state that lasts (a stuck camera: its lines go to the card); the state read from RAM words only (drv_ui_state) - never
 * the debug build's probe with its register (host_probes stays 0) */
static void test_ui_hold(void)
{
    u32 now = 1000, reads = host_ui_reads;

    host_ui_state = 0;
    CHECK(!power_ui_hold(now));
    host_ui_state = DRV_UI_HALF;
    CHECK(power_ui_hold(now += 250));                       /* a half-press: held */
    CHECK(power_ui_hold(now += 2000));
    host_ui_state = 0;                                      /* released: 0.5 s more */
    CHECK(power_ui_hold(now += 250));
    CHECK(power_ui_hold(now += 249));
    CHECK(!power_ui_hold(now += 252));                      /* 501 ms after it */
    CHECK(!power_ui_hold(now += 250));
    host_ui_state = DRV_UI_TRANSIENT;                       /* a transition: held as well */
    CHECK(power_ui_hold(now += 250));
    host_ui_state = DRV_UI_HALF;                            /* one passing state after the other: one hold */
    CHECK(power_ui_hold(now += 5000));
    CHECK(!power_ui_hold(now += 1000));                     /* 6 s of passing states: a stuck camera, writes again */
    CHECK(!power_ui_hold(now += 4000));
    host_ui_state = 0;
    CHECK(power_ui_hold(now += 250));                       /* out of it: the 0.5 s after it still held */
    CHECK(!power_ui_hold(now += 600));
    host_ui_state = -1;                                     /* the state not readable (the MTP mode): no hold */
    CHECK(!power_ui_hold(now += 250));
    host_ui_state = 0;
    CHECK(host_ui_reads - reads == 14 && host_probes == 0);  /* RAM words only, once a call */

    /* The core loop's pass (power_writes_wait): the camera's state is read at every pass, while the camera writes a
     * picture too. A series: a half-press, the picture written for 7 s with the half-press left and taken again in it;
     * the card free then, the new half-press is held - it began < 6 s ago, not with the first one */
    CHECK(!power_writes_wait(now += 2000) && !power_ui_held());
    host_ui_state = DRV_UI_HALF;
    CHECK(power_writes_wait(now += 250) && power_ui_held());
    host_card_busy = 1;                                     /* the shot: the camera writes the picture */
    CHECK(power_writes_wait(now += 250));
    host_ui_state = 0;
    for (int i = 0; i < 8; i++)                             /* 2 s out of the half-press, the picture still written */
        CHECK(power_writes_wait(now += 250));
    CHECK(!power_ui_held());
    host_ui_state = DRV_UI_HALF;                            /* the next half-press, 2.5 s into the write */
    for (int i = 0; i < 18; i++)                            /* 4.5 s more: the write lasts ~7 s in all */
        CHECK(power_writes_wait(now += 250) && power_ui_held());
    host_card_busy = 0;                                     /* written; the half-press began 4.5 s ago: held */
    CHECK(power_writes_wait(now += 250) && power_ui_held());
    host_ui_state = 0;
    CHECK(power_writes_wait(now += 250));                   /* released: the 0.5 s after it */
    CHECK(!power_writes_wait(now += 600) && !power_ui_held());
    CHECK(host_ui_reads - reads == 14 + 32 && host_probes == 0);   /* once a pass, busy or not */
}

/* The lever off without a power-off (the camera stuck, the firmware never powers off): no card writes while it stays off,
 * whatever the log and store services are asked; writes again when it is on. A stuck application (a half-press state,
 * the shutter released): after 8 s the last save, the power-off job twice, then the watchdog; a held half-press is no
 * hang and gets no rescue. The rescue is a debug build's: a release build holds the writes and reads nothing but the
 * lever's flag - no probe of the application's state, no job, no reset */
static void test_lever(void)
{
    omk_store *s;
    u32 now, v = 7, i, posts;
    long len0, len1;
    char *t;

    log_setup(1, OMK_LOG_DEBUG);
    power_install();
    now = now_after(0);
    CHECK(power_service(now) == 1 && power_card_ok());
    s = store_open("TEST", 64);
    CHECK(s != 0);
    log_printf(OMK_LOG_INFO, "before the lever");
    log_flush();
    free(read_file("LOG/CORE.LOG", &len0));

    host_power_pending = 1;                                 /* the lever off: polled */
    CHECK(power_service(now = now_after(250)) == 0 && !power_card_ok());
    CHECK(power_service(now = now_after(POWER_CANCEL_MS)) == 0);
    CHECK(power_service(now = now_after(250)) == 1);        /* running again, the lever still off */
    CHECK(power_running() && !power_card_ok());
    log_printf(OMK_LOG_INFO, "while the lever is off");
    store_set(s, 1, &v, sizeof(v), OMK_STORE_PERSIST);
    for (i = 0; i < 20; i++) {                              /* 10 s of passes: the services write nothing */
        CHECK(power_service(now = now_after(500)) == 1);
        log_service(now);
        store_service(now);
    }
    free(read_file("LOG/CORE.LOG", &len1));
    CHECK(len1 == len0);
    CHECK(file_size("STORE/TEST.STA") == -1);
    CHECK(host_hfw_posts == 0);                             /* not stuck (no passing state): no rescue */

    host_power_pending = 0;                                 /* the lever on again: the lines and the store go to the card */
    CHECK(power_service(now = now_after(250)) == 1 && power_card_ok());
    for (i = 0; i < 20; i++) {
        log_service(now = now_after(500));
        store_service(now);
    }
    t = read_file("LOG/CORE.LOG", &len1);
    CHECK(t && strstr(t, "while the lever is off"));
    CHECK(t && strstr(t, "power: the lever is off but the camera did not go off: no card writes until the lever is on again"));
    CHECK(t && strstr(t, "power: the lever is on again, card writes again after "));
    free(t);
    CHECK(file_size("STORE/TEST.STA") == 512);

    /* the lever off with a half-press held: the firmware waits for its release by design - no rescue */
    host_ui_state = DRV_UI_HALF;
    host_app = 0x5101;
    host_keys = 0x15;                                       /* bit 1 clear: half-pressed */
    host_power_pending = 1;
    for (i = 0; i < 60; i++)
        power_service(now = now_after(250));
    CHECK(host_hfw_posts == 0 && host_resets == 0);
    host_power_pending = 0;
    power_service(now = now_after(250));

    /* stuck: the shutter released, the state stays: the rescue */
    host_keys = 0x17;
    host_power_pending = 1;
    for (i = 0; i < 31 && !host_hfw_posts; i++)              /* 7.75 s: not yet */
        power_service(now = now_after(250));
    CHECK(host_hfw_posts == 0);
    for (i = 0; i < 8 && !host_hfw_posts; i++)
        power_service(now = now_after(250));
#ifdef OMK_DEBUG
    CHECK(host_hfw_posts == 1 && host_resets == 0 && !power_card_ok());
    posts = host_hfw_posts;
    for (i = 0; i < 12; i++)                                /* no power-off hook: posted again after 1 s, then the reset */
        power_service(now = now_after(250));
    CHECK(host_hfw_posts == posts + 1 && host_resets == 1 && host_reset_cause == 0x4f4d4b50);
    log_flush();
    t = read_file("LOG/CORE.LOG", &len1);
    CHECK(t && strstr(t, "the application in state 5101 for "));
    CHECK(t && strstr(t, "power: rescue: the power-off job posted (0), try 1 of 2"));
    CHECK(t && strstr(t, "power: rescue: the power-off job posted (0), try 2 of 2"));
    CHECK(t && strstr(t, "power: rescue: the power-off job did not run: reset by the watchdog (cause 4f4d4b50)"));
    free(t);
#else
    (void)posts;
    for (i = 0; i < 80; i++)                                /* 20 s more: the hold stays, nothing else happens */
        power_service(now = now_after(250));
    CHECK(host_hfw_posts == 0 && host_resets == 0 && host_probes == 0);
    CHECK(power_running() && !power_card_ok());
    host_power_pending = 0;
    CHECK(power_service(now = now_after(250)) == 1 && power_card_ok());
    log_flush();
    t = read_file("LOG/CORE.LOG", &len1);
    CHECK(t && !strstr(t, "rescue") && !strstr(t, "stuck"));
    free(t);
#endif
    CHECK(file_size("STORE/TEST.STA") == 512);
}

/* The build's kind: the log's highest level, the lines of the debug level, the sample OMKIT.INI and the sections of the
 * debug build */
static void test_kind(void)
{
    long n;
    char *t;

    CHECK(cfg_load() == 0);                                 /* no file: the sample is written */
    t = read_file("OMKIT.INI", &n);
    CHECK(t && !strstr(t, "[debug]") && !strstr(t, "[shoot]") && !strstr(t, "taskdump") && !strstr(t, "power_rescue"));
    CHECK(t && !strstr(t, "mask_test") && !strstr(t, "core_events") && !strstr(t, "fw_cache_inv"));
    CHECK(t && strstr(t, "; error | warn | info - how much detail (debug - in a debug build of core only)"));
#ifdef OMK_DEBUG
    CHECK(!strcmp(OMK_BUILD, "debug") && LOG_MAX == OMK_LOG_DEBUG);
    CHECK(!cfg_debug_section("debug") && !cfg_debug_section("shoot") && !cfg_debug_section("core"));
#else
    CHECK(!strcmp(OMK_BUILD, "release") && LOG_MAX == OMK_LOG_INFO);
    CHECK(cfg_debug_section("debug") && cfg_debug_section("SHOOT") && !cfg_debug_section("core") &&
          !cfg_debug_section("modules") && !cfg_debug_section("grain"));
#endif
    free(t);
    log_setup(1, OMK_LOG_DEBUG);                            /* log_level = debug asked for */
    CHECK(log_level() == LOG_MAX);
    log_printf(OMK_LOG_DEBUG, "a line of the debug level %u", 1u);
    log_printf(OMK_LOG_INFO, "a line of the info level");
    log_printf(n ? OMK_LOG_DEBUG : OMK_LOG_INFO, "a level known at run time");
    log_flush();
    t = read_file("LOG/CORE.LOG", &n);
    CHECK(t && strstr(t, " I a line of the info level"));
    CHECK_DEBUG(t && strstr(t, " D a line of the debug level 1") && strstr(t, " D a level known at run time"));
#ifndef OMK_DEBUG
    CHECK(t && !strstr(t, "a line of the debug level") && !strstr(t, "a level known at run time"));
#endif
    free(t);
}

int main(int argc, char **argv)
{
    host_dir = argc > 1 ? argv[1] : ".";
    mem_init();
    if (argc > 2 && !strcmp(argv[2], "kind"))
        test_kind();
    else if (argc > 2 && !strcmp(argv[2], "cfg"))
        test_cfg_parse();
    else if (argc > 2 && !strcmp(argv[2], "mem"))
        test_mem();
    else if (argc > 2 && !strcmp(argv[2], "spare"))
        test_spare();
    else if (argc > 2 && !strcmp(argv[2], "power"))
        test_power();
    else if (argc > 3 && !strcmp(argv[2], "optics"))
        test_optics(atoi(argv[3]));
    else if (argc > 3 && !strcmp(argv[2], "bisect"))
        test_bisect(atoi(argv[3]));
    else if (argc > 2 && !strcmp(argv[2], "schedule"))
        test_schedule();
    else if (argc > 3 && !strcmp(argv[2], "layer"))
        test_layer(atoi(argv[3]));
    else if (argc > 2 && !strcmp(argv[2], "layer_sets"))
        test_layer_sets();
    else if (argc > 2 && !strcmp(argv[2], "layer_rows"))
        test_layer_rows();
    else if (argc > 3 && !strcmp(argv[2], "layer_default"))
        test_layer_default(atoi(argv[3]));
    else if (argc > 2 && !strcmp(argv[2], "lever"))
        test_lever();
    else if (argc > 2 && !strcmp(argv[2], "uihold"))
        test_ui_hold();
#ifdef OMK_DEBUG
    else if (argc > 3 && !strcmp(argv[2], "dsp_probe"))
        test_dsp_probe(atoi(argv[3]));
    else if (argc > 2 && !strcmp(argv[2], "memprobe"))
        test_memprobe();
#endif
    else {
        test_cfg_template();
        test_log();
        test_clock();
        test_store();
        test_backoff();
        test_copy();
    }
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
