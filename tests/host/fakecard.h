/* The fake card of test_ini.c and test_modsw.c: the driver's file calls over files in shared memory, each start of core a
 * process of its own. A write reaches the card at fclose, one sector of 512 bytes after another, and the power can go at
 * each: before the sector, or with that sector half new, zeros, 0xff or not readable. Making, removing or resizing a file
 * is counted apart (sh->folder): on a card that is several writes of its own, and a cut between them breaks the volume,
 * which a model of files cannot show (docs/platform/om5m2/storage.md). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "omk_core.h"
#include "omk_drv.h"
#include "omk_ini.h"
#include "omk_log.h"

#define FILES 8
#define SIZE 9216
#define SEC 512
#define CUT 77                              /* a start's exit code: the power went */
#define BAD 78                              /* a check in it failed */
struct file {
    char name[24];                          /* with its folder: "STORE\OMKIT.SAV" */
    u8 data[SIZE], lost[SIZE / SEC];        /* lost: the sector does not read */
    u32 len;
    int used;
};
enum { T_BEFORE, T_HALF, T_ZEROS, T_ONES, T_LOST, TORN };   /* what the cut write leaves of its sector */
enum { F_NONE, F_FAIL, F_FAIL_DONE, F_SHORT, F_FLIP, F_LIE, FAULTS };
/* What a failing call does: nothing; its work, but says it failed; half of its work; a wrong byte read; a write that says
 * it went well and left its second sector (or its only one) as it was */
struct shared {
    struct file files[FILES];
    int writes, cut_at, torn;               /* sectors written so far, the one the power goes at (0 none), how */
    int calls, fault_at, fault;             /* the same for any card call */
    int fault2_at;                          /* a second one that fails the same way */
    int folder;                             /* files made, removed or resized */
    int no_write;                           /* no file opens to be written */
    int finished, left;                     /* the log said a cut save is finished, the file is a person's */
    u32 v[8];                               /* a test's own, from the start's process */
    char why[96];
};
static struct shared *sh;
static struct {
    struct file *f;
    u32 at, n;
    int write, made;
    u8 data[SIZE];
} open_file;
static int failed, checks;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct file *find(const char *name)
{
    int i;

    for (i = 0; i < FILES; i++)
        if (sh->files[i].used && !strcasecmp(sh->files[i].name, name))
            return &sh->files[i];
    return 0;
}

static struct file *put(const char *name, const void *data, u32 len)
{
    struct file *f = find(name);
    int i;

    for (i = 0; !f && i < FILES; i++)
        if (!sh->files[i].used)
            f = &sh->files[i];
    if (!f || len > SIZE)
        abort();
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", name);
    memcpy(f->data, data, len);
    f->len = len;
    f->used = 1;
    return f;
}

static void (*on_call)(void);               /* a test's own, at every card call */
static int fault(void)
{
    if (on_call)
        on_call();
    sh->calls++;
    return sh->calls == sh->fault_at || sh->calls == sh->fault2_at ? sh->fault : F_NONE;
}

const char *drv_platform(void) { return "om5m2"; }
const char *drv_root(void) { return "C:\\OMKIT\\"; }
char drv_sep(void) { return '\\'; }
int drv_mkdir(const char *path) { (void)path; sh->folder++; return 0; }
int drv_exists(const char *path) { (void)path; return 1; }   /* the folder STORE: core makes it at its start */
void mem_copy(void *dst, const void *src, u32 n) { memmove(dst, src, n); }
void mem_set(void *dst, int v, u32 n) { memset(dst, v, n); }
#ifdef OMK_DEBUG
void core_card_write(int begin, const char *what) { (void)begin; (void)what; }
#endif

static const char *base(const char *path)
{
    if (strncmp(path, drv_root(), strlen(drv_root())))
        abort();
    return path + strlen(drv_root());
}

void (log_printf)(int level, const char *fmt, ...)
{
    va_list ap;

    sh->finished |= !!strstr(fmt, "finished from the journal");
    sh->left |= !!strstr(fmt, "it stays as it is");
    if (!getenv("VERBOSE"))
        return;
    va_start(ap, fmt);
    printf("    log %d: ", level);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

void *drv_fopen(const char *path, const char *mode)
{
    struct file *f = find(base(path));
    int how = fault();

    if (open_file.f)
        abort();
    if (how == F_FAIL || how == F_FAIL_DONE || (sh->no_write && strcmp(mode, "r")))
        return 0;
    memset(&open_file, 0, sizeof(open_file));
    if (!strcmp(mode, "wb")) {
        open_file.made = !f;
        f = f ? f : put(base(path), "", 0);
        sh->folder += open_file.made;
    } else if ((strcmp(mode, "r") && strcmp(mode, "r+b")) || !f)
        return 0;
    open_file.write = mode[0] == 'w' || mode[1] == '+';
    memcpy(open_file.data, f->data, f->len);
    open_file.f = f;
    return &open_file;
}

u32 drv_fread(void *buf, u32 size, u32 n, void *fp)
{
    struct file *f = open_file.f;
    u32 k = f->len - open_file.at < size * n ? f->len - open_file.at : size * n, i;
    int how = fault();

    if (fp != &open_file || size != 1)
        abort();
    if (how == F_FAIL || how == F_FAIL_DONE)
        k = 0;
    if (how == F_SHORT)
        k /= 2;
    for (i = 0; i < k && !f->lost[(open_file.at + i) / SEC]; i++)
        ;
    k = i;
    memcpy(buf, f->data + open_file.at, k);
    if (how == F_FLIP && k)
        ((u8 *)buf)[k / 3] ^= 1;
    open_file.at += k;
    return k;
}

u32 drv_fwrite(const void *buf, u32 size, u32 n, void *fp)
{
    u32 k = size * n;
    int how = fault();

    if (fp != &open_file || !open_file.write || open_file.at + k > SIZE)
        abort();
    if (how == F_FAIL || how == F_SHORT)
        k /= 2;
    memcpy(open_file.data + open_file.at, buf, k);
    open_file.at += k;
    if (open_file.n < open_file.at)
        open_file.n = open_file.at;
    return how == F_FAIL_DONE ? 0 : k / size;
}

int drv_fclose(void *fp)
{
    struct file *f = open_file.f;
    int how = fault();
    u32 at, k;

    if (fp != &open_file || !f)
        abort();
    open_file.f = 0;
    if (!open_file.write)
        return how == F_FAIL ? 5 : 0;
    if (open_file.n > f->len) {
        sh->folder += !open_file.made;
        f->len = open_file.n;
    }
    for (at = 0; at < open_file.n; at += SEC) {
        k = open_file.n - at < SEC ? open_file.n - at : SEC;
        if ((how == F_FAIL && at) || (how == F_LIE && at == (open_file.n > SEC ? SEC : 0)))
            continue;
        if (++sh->writes == sh->cut_at) {
            if (sh->torn == T_HALF)
                memcpy(f->data + at, open_file.data + at, k / 2);
            else if (sh->torn == T_ZEROS || sh->torn == T_ONES)
                memset(f->data + at, sh->torn == T_ONES ? 0xff : 0, k);
            else if (sh->torn == T_LOST)
                f->lost[at / SEC] = 1;
            _exit(CUT);
        }
        memcpy(f->data + at, open_file.data + at, k);
        f->lost[at / SEC] = 0;
    }
    return how && how != F_LIE ? 5 : 0;
}

int drv_remove(const char *path)
{
    struct file *f = find(base(path));

    if (fault() == F_FAIL || !f)
        return 2;
    f->used = 0;
    sh->folder++;
    return 0;
}

int drv_findfirst(const char *mask, void *entry)
{
    struct file *f = find(base(mask));
    u8 *e = entry;

    if (fault() || !f)
        return -1;
    memcpy(e + 16, &f->len, 4);
    snprintf((char *)e + 24, DRV_FIND_ENTRY - 24, "%s", f->name);
    return 5;
}
int drv_findclose(int handle) { if (handle != 5) abort(); return 0; }
