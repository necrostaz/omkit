/* Switches of OMKIT.INI set by core (ini.c, cfg.c) on the fake card (fakecard.h): the power cut at every sector a save
 * writes, then at every sector the start after it writes. After any of them the next whole start has all the old or all
 * the new switches and every other byte as it was; only a missing journal is ever made; a person's file is not touched. */
#include "fakecard.h"

#define SAV "STORE\\OMKIT.SAV"
#define SAV_LEN (512 + 8192)
#define SAV_SECTORS (SAV_LEN / SEC)
static char old_ini[SIZE], new_ini[SIZE], third[SIZE];
static u32 ini_len, ini_sectors;

/* Switches in the first sector, over the end of the second one (LIVEND's word), in the third and in the last */
static void texts(void)
{
    char *p = old_ini;

    p += sprintf(p, "; my notes\r\n[core]\r\nlog_level = info\r\n[modules]\r\nenabled = on\r\nHELLO = off\r\n; ");
    while (p - old_ini < 2 * SEC - 13)
        *p++ = '.';
    p += sprintf(p, "\r\nLIVEND = false\r\nCREATPRF = no\r\n; ");
    while (p - old_ini < 5 * SEC + 40)
        *p++ = '-';
    sprintf(p, "\r\nFILMLOOK = yes\r\n[LIVEND]\r\nHELLO = off\r\nmax = 32");
    ini_len = (u32)strlen(old_ini);
    ini_sectors = (ini_len + SEC - 1) / SEC;
    CHECK(strstr(old_ini, "false") - old_ini < 2 * SEC && strstr(old_ini, "false") + 4 - old_ini >= 2 * SEC);
    strcpy(new_ini, old_ini);
    memcpy(strstr(new_ini, "HELLO = off"), "HELLO = 1  ", 11);
    memcpy(strstr(new_ini, "LIVEND = false"), "LIVEND = 1    ", 14);
    memcpy(strstr(new_ini, "FILMLOOK = yes"), "FILMLOOK = 0  ", 14);
    strcpy(third, new_ini);                 /* new, then these from it */
    memcpy(strstr(third, "HELLO = 1  "), "HELLO = 0  ", 11);
    memcpy(strstr(third, "CREATPRF = no"), "CREATPRF = 1 ", 13);
}

static void card(const char *ini)
{
    memset(sh->files, 0, sizeof(sh->files));
    if (ini)
        put("OMKIT.INI", ini, (u32)strlen(ini));
}

static int holds(const char *text)
{
    struct file *f = find("OMKIT.INI");
    u32 i;

    for (i = 0; f && i < SIZE / SEC; i++)
        if (f->lost[i])
            return 0;
    return f && f->len == strlen(text) && !memcmp(f->data, text, f->len);
}

static int journal_pending(void)
{
    struct file *f = find(SAV);

    return f && f->data[8];
}

static const char *set(const char *names, int last)     /* "HELLO=1 LIVEND=0" */
{
    static char keep[INI_SWITCHES][12];
    ini_switch sw[INI_SWITCHES];
    u32 n = 0;

    for (; *names; names += strcspn(names, " "), names += *names == ' ') {
        u32 k = (u32)strcspn(names, "=");

        memcpy(keep[n], names, k);
        keep[n][k] = 0;
        sw[n].value = cfg_str("modules", keep[n], 0);
        sw[n++].on = names[k + 1] == '1';
    }
    return ini_save(sw, n, last);
}

#define NEW "HELLO=1 LIVEND=1 FILMLOOK=0 CREATPRF=0 enabled=1"
#define THIRD "HELLO=0 LIVEND=1 FILMLOOK=0 CREATPRF=1 enabled=1"
enum { START, SAVE, LAST, TWICE, AGAIN };
/* One start. SAVE: the switches of NEW; LAST: the same at a power-off; TWICE: then those of THIRD; AGAIN: tried until it
 * is done, at most five times. v[0] cfg_load, v[1] ini_block at the start, v[2] saved, v[3] ini_block at the end */
static int start(int what, int cut_at, int torn, int fault_at, int how)
{
    int st, i;
    pid_t pid;

    sh->writes = sh->calls = sh->folder = sh->finished = sh->left = 0;
    sh->cut_at = cut_at, sh->torn = torn, sh->fault_at = fault_at, sh->fault = how;
    memset(sh->v, 0, sizeof(sh->v));
    fflush(stdout);
    pid = fork();
    if (!pid) {
        const char *why = "none";

        sh->v[0] = (u32)cfg_load();
        sh->v[1] = (u32)ini_block();
        if (what)
            why = set(NEW, what == LAST);
        for (i = 0; what == AGAIN && why && i < 4; i++)
            why = set(NEW, 0);
        if (what == TWICE && !why)
            why = set(THIRD, 0);
        sh->v[2] = !why;
        sh->v[3] = (u32)ini_block();
        snprintf(sh->why, sizeof(sh->why), "%s", why ? why : "");
        _exit(0);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid)
        abort();
    return WIFEXITED(st) ? WEXITSTATUS(st) : BAD;
}
static int boot(void) { return start(START, 0, 0, 0, 0); }

static struct file kept[FILES];
static void snap(void) { memcpy(kept, sh->files, sizeof(kept)); }
static int unchanged(void) { return !memcmp(kept, sh->files, sizeof(kept)); }

static void plain(void)
{
    card(old_ini);
    CHECK(!boot() && sh->v[0] == 1 && !sh->v[1] && !sh->writes && !sh->folder && !find(SAV));
    CHECK(!start(SAVE, 0, 0, 0, 0) && sh->v[2] && holds(new_ini) && !journal_pending());
    CHECK(find(SAV)->len == SAV_LEN && sh->folder == 1);    /* the journal made, nothing else */
    CHECK(sh->writes == SAV_SECTORS + (int)ini_sectors + 1);
    snap();
    CHECK(!start(SAVE, 0, 0, 0, 0) && sh->v[2] && unchanged() && !sh->writes);   /* the card has them already */
    CHECK(!boot() && unchanged());
    card(old_ini);
    CHECK(!start(TWICE, 0, 0, 0, 0) && sh->v[2] && holds(third) && sh->folder == 1);
    CHECK(!boot() && !sh->writes && holds(third));
}

/* The last save of a power-off: in place alone */
static void at_the_end(void)
{
    card(old_ini);
    CHECK(!start(LAST, 0, 0, 0, 0) && !sh->v[2] && !sh->writes && !sh->folder && holds(old_ini) && !sh->v[3]);
    put(SAV, "short", 5);
    CHECK(!start(LAST, 0, 0, 0, 0) && !sh->v[2] && !sh->writes && !sh->folder);
    CHECK(!start(SAVE, 0, 0, 0, 0) && sh->v[2] && find(SAV)->len == SAV_LEN);     /* made anew while the camera runs */
    put("OMKIT.INI", old_ini, ini_len);
    CHECK(!start(LAST, 0, 0, 0, 0) && sh->v[2] && !sh->folder && holds(new_ini));
    card(old_ini);                          /* an empty journal of the right length, as a card package may bring */
    put(SAV, "", 0)->len = SAV_LEN;
    CHECK(!start(LAST, 0, 0, 0, 0) && sh->v[2] && !sh->folder && holds(new_ini));
}

/* The power goes at every sector of a save, and at every sector the next start writes */
static void cuts(int what)
{
    const char *was = what == TWICE ? new_ini : old_ini, *made = what == TWICE ? third : new_ini;
    static struct file after[FILES];
    int before = what == TWICE ? SAV_SECTORS + (int)ini_sectors + 1 : 0, at, torn, at2, torn2, rc, n = 0, ended = 0;

    for (at = before + 1; !ended; at++)
        for (torn = 0; torn < TORN && !ended; torn++) {
            int written = at > before + SAV_SECTORS;    /* the journal is whole: the save is as good as made */

            card(old_ini);
            put(SAV, "", 0)->len = SAV_LEN;
            rc = start(what, at, torn, 0, 0);
            if (!rc) {
                CHECK(sh->v[2] && holds(made) && at == before + SAV_SECTORS + (int)ini_sectors + 2);
                ended = 1;
                break;
            }
            CHECK(rc == CUT && !sh->folder);
            memcpy(after, sh->files, sizeof(after));
            for (torn2 = 0; torn2 < TORN; torn2++)
                for (at2 = 1; ; at2++) {
                    memcpy(sh->files, after, sizeof(after));
                    rc = start(START, at2, torn2, 0, 0);
                    n++;
                    CHECK(rc == CUT || !rc);
                    if (rc)
                        CHECK(!boot());     /* whole: whatever the two cuts left is put right */
                    /* the journal's last sector (zeros) and its first one, half new, may be whole all the same */
                    CHECK(holds(made) || (!written && holds(was)));
                    CHECK(sh->v[0] == 1 && !sh->v[1] && !sh->left && !sh->folder);
                    snap();
                    CHECK(!boot() && unchanged() && !sh->writes);
                    if (n % 7 == 0)         /* and a save goes through again */
                        CHECK(!start(TWICE, 0, 0, 0, 0) && sh->v[2] && (what == TWICE || holds(third)));
                    if (!rc)
                        break;
                }
        }
    printf("  %s: %d pairs of cuts\n", what == TWICE ? "the second save of a run" : what == LAST ? "at a power-off" : "a save", n);
}

/* Cut, and then the file changed on a computer: it stays, whatever the journal has */
static void persons(void)
{
    static char mine[SIZE];
    int at, k, i, how;

    for (at = SAV_SECTORS + 1; at <= SAV_SECTORS + (int)ini_sectors; at++)
        for (k = 0; k < 5; k++) {
            card(old_ini);
            CHECK(start(SAVE, at, T_BEFORE, 0, 0) == CUT && journal_pending());
            memset(mine, 0, sizeof(mine));
            memcpy(mine, find("OMKIT.INI")->data, ini_len);
            if (k == 0)
                memcpy(strstr(mine, "max = 32"), "max = 64", 8);
            else if (k == 1)
                strcat(mine, "\r\n; more");
            else if (k == 2)
                mine[ini_len - 9] = 0;
            else if (k == 3)
                memcpy(strstr(mine, "CREATPRF = no"), "CREATPRF = on", 13);
            else
                memcpy(mine, "; MY", 4);
            put("OMKIT.INI", mine, (u32)strlen(mine));
            CHECK(!boot() && sh->left && holds(mine) && !journal_pending() && !sh->v[1]);
            CHECK(!boot() && !sh->left && holds(mine) && !sh->writes);
            for (i = 1; !k && i < 60; i++)  /* one read of it that fails does not make it a cut save's */
                for (how = F_FAIL; how <= F_SHORT; how++) {
                    card(old_ini);
                    CHECK(start(SAVE, at, T_BEFORE, 0, 0) == CUT);
                    put("OMKIT.INI", mine, (u32)strlen(mine));
                    CHECK(!start(START, 0, 0, i, how) && holds(mine));
                }
            if (!k)                         /* and is saved to; not with the word cut in two at the sector's end */
                CHECK(!start(SAVE, 0, 0, 0, 0) && (sh->v[2] || (at == SAV_SECTORS + 3 && sh->v[3] == INI_SWITCH)));
            card(old_ini);                  /* or the file is gone: the sample, as ever */
            CHECK(start(SAVE, at, T_BEFORE, 0, 0) == CUT);
            find("OMKIT.INI")->used = 0;
            CHECK(!boot() && !sh->v[0] && find("OMKIT.INI"));
            CHECK(!boot() && sh->v[0] == 1 && !journal_pending());
        }
}

/* One card call fails, in a save that is tried again and in the start after a cut; the card works after that */
static void faults(void)
{
    int at, how, c, n = 0, read_by[2];      /* the start has the file: no failure after it makes it a person's */

    for (c = 0; c < 2; c++) {
        card(old_ini);
        if (c)
            put(SAV, "", 0)->len = SAV_LEN;
        CHECK(!boot());
        read_by[c] = sh->calls;
    }
    for (how = 1; how < FAULTS; how++) {
        for (c = 0; c < 2; c++)
            for (at = 1; at < 400; at++, n++) {
                card(old_ini);
                if (c)
                    put(SAV, "", 0)->len = SAV_LEN;
                CHECK(!start(AGAIN, 0, 0, at, how));
                if (sh->calls < at)
                    break;
                if (sh->v[2])
                    CHECK(holds(new_ini));
                else                        /* the start read a wrong byte, or the save did: not the file it knows */
                    CHECK((at <= read_by[c] || how == F_FLIP) &&
                          (sh->v[1] || sh->v[3] == INI_CHANGED || sh->v[3] == INI_SWITCH || !sh->v[0]));
                CHECK(!boot() && sh->v[0] == 1 && (holds(new_ini) || holds(old_ini)));
            }
        for (c = SAV_SECTORS + 1; c <= SAV_SECTORS + (int)ini_sectors + 1; c++)
            for (at = 1; at < 400; at++, n++) {
                card(old_ini);
                CHECK(start(SAVE, c, how == F_FLIP ? T_BEFORE : T_ZEROS, 0, 0) == CUT);
                CHECK(!start(START, 0, 0, at, how));
                if (sh->calls < at)
                    break;
                CHECK(!boot() && (holds(new_ini) || (how == F_FLIP && !journal_pending())));
            }
    }
    printf("  faults: %d\n", n);
}

/* A write that is lost without a word, then the power cut later in that save */
static void lied(void)
{
    int at, cut, rc, n = 0;

    for (at = 1; at < 400; at++) {
        for (cut = 1; ; cut++, n++) {
            card(old_ini);
            put(SAV, "", 0)->len = SAV_LEN;
            rc = start(AGAIN, cut, T_ZEROS, at, F_LIE);
            if (!rc)
                break;
            CHECK(!boot() && (holds(new_ini) || holds(old_ini)));
        }
        if (sh->calls < at)
            break;
    }
    printf("  lost writes and a cut: %d\n", n);
}

/* A write that does not go through: the save says so and OMKIT.INI is as it was, or the journal has it */
static void refused(void)
{
    static char long_ini[SIZE];
    int i;

    card(old_ini);
    sh->no_write = 1;
    CHECK(!start(SAVE, 0, 0, 0, 0) && !sh->v[2] && !sh->v[3] && holds(old_ini));
    sh->no_write = 0;
    card(0);
    CHECK(!boot() && !sh->v[0] && !sh->v[1]);           /* the sample is made and can be saved to */
    card(0);
    put("OMKIT.INI", "", 0);
    CHECK(!boot() && sh->v[0] == 1 && sh->v[1] == INI_NONE);
    memset(long_ini, ';', 8193);
    memcpy(long_ini, old_ini, ini_len);
    card(long_ini);
    snap();
    CHECK(!start(SAVE, 0, 0, 0, 0) && !sh->v[2] && sh->v[1] == INI_LONG && unchanged());
    card("[modules]\nHELLO = maybe\nLIVEND = off\nFILMLOOK = on\nCREATPRF = on\nenabled = on\n");
    snap();
    CHECK(!start(SAVE, 0, 0, 0, 0) && !sh->v[2] && sh->v[3] == INI_SWITCH && unchanged());
    /* the journal damaged anywhere, its save pending or not: no start acts on it, and the next save writes it whole */
    for (i = 0; i < SAV_LEN; i += 61) {
        card(old_ini);
        CHECK(start(SAVE, SAV_SECTORS + 1, T_BEFORE, 0, 0) == CUT);
        find(SAV)->data[i] ^= 0x10;
        CHECK(!boot() && (holds(old_ini) || (i >= (int)(512 + ini_len) && holds(new_ini))));
        CHECK(!start(SAVE, 0, 0, 0, 0) && sh->v[2] && holds(new_ini));
    }
}

/* A switch changed in place by something other than core between a cut save and the next start: a person's change, unless
 * it is the journal's own word */
static void others(void)
{
    static char was[SIZE];
    int at;

    for (at = 1; at <= SAV_SECTORS + (int)ini_sectors + 1; at++) {
        char *p;

        card(old_ini);
        CHECK(start(SAVE, at, T_BEFORE, 0, 0) == CUT);
        p = strstr((char *)find("OMKIT.INI")->data, "CREATPRF = no");
        memcpy(p, "CREATPRF = 1 ", 13);
        memset(was, 0, sizeof(was));
        memcpy(was, find("OMKIT.INI")->data, ini_len);
        CHECK(!boot() && sh->v[0] == 1 && !sh->v[1] && holds(was) && (at <= SAV_SECTORS || !journal_pending()));
    }
}

int main(void)
{
    sh = mmap(0, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (sh == MAP_FAILED)
        return 2;
    texts();
    plain();
    at_the_end();
    cuts(SAVE);
    cuts(LAST);
    cuts(TWICE);
    persons();
    faults();
    lied();
    refused();
    others();
    printf("test_ini: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
