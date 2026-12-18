/* Tests of the debug service (core/dring.c, core/debug.c, the driver's memread.h). Run by tests/host/run.sh:
 *   test_debug <empty dir> ring|memread|proto|write|nocard|stuck|usbmtp|usbmtp_off|usbmtp_scenario|usbmtp_session */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omk_core.h"
#include "omk_debug.h"
#include "omk_dring.h"
#include "omk_handsfree.h"
#include "omk_log.h"
#include "omk_shoot.h"
#include "omk_store.h"
#include "memread.h"
#include "host_drv.h"

static int failed;

void modules_power(u32 event)                /* power.c's call into module.c, not in this build */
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

/* ---- the ring ---- */
typedef struct {
    u32 n, first, last, bad, types[8], gaps, skipped;
    char text[64];
} seen_t;

static void count(u32 type, u32 seq, u32 ms, const u8 *data, u32 len, void *ctx)
{
    seen_t *s = ctx;

    (void)ms;
    if (!s->n)
        s->first = seq;
    else if (seq != s->last + 1)
        s->bad++;
    s->last = seq;
    s->n++;
    s->types[type & 7]++;
    if (len < sizeof(s->text)) {
        memcpy(s->text, data, len);
        s->text[len] = 0;
    }
}

static u8 walk_buf[1 << 16];

static seen_t walk(const dring_bank *b)
{
    seen_t s;

    memset(&s, 0, sizeof(s));
    dring_walk(b, walk_buf, b->size / 4, count, &s, &s.gaps, &s.skipped);
    return s;
}

static void test_ring(void)
{
    dring r;
    seen_t s;
    char line[40];
    u32 i, head, seq, n;
    u8 big[0x5000];

    CHECK(crc32_update(0, "123456789", 9) == 0xcbf43926);   /* the CRC-32 the computer's side checks (zlib's) */
    memset(host_keep, 0x5a, sizeof(host_keep));   /* power-on 1: what RAM holds after the battery was out */
    CHECK(dring_open(&r, host_keep, sizeof(host_keep), "AAAAAAAA", 7, 0) == 0);
    CHECK(r.prev == -1 && r.cur == 0 && r.bank[0].size == 65536);
    CHECK(dring_valid(&r.bank[0]) && r.bank[0].h[DH_BOOT] == 1 && r.bank[0].h[DH_CAUSE] == 7);
    for (i = 0; i < 100; i++) {
        n = snprintf(line, sizeof(line), "line %u", i);
        CHECK(dring_put(&r.bank[0], DR_LOG, i, line, n, 0, 0));
    }
    s = walk(&r.bank[0]);
    CHECK(s.n == 100 && s.first == 0 && s.last == 99 && !s.bad && !strcmp(s.text, "line 99"));

    /* a reset in the middle of a record: the tail and the bytes written, the head not - the record is not read */
    head = r.bank[0].h[DH_HEAD];
    seq = r.bank[0].h[DH_SEQ];
    CHECK(dring_put(&r.bank[0], DR_LOG, 0, "torn", 4, 0, 0));
    r.bank[0].h[DH_HEAD] = head;
    r.bank[0].h[DH_SEQ] = seq;
    s = walk(&r.bank[0]);
    CHECK(s.n == 100 && !strcmp(s.text, "line 99"));

    /* power-on 2: bank 0 is the run before and is kept, bank 1 is new */
    CHECK(dring_open(&r, host_keep, sizeof(host_keep), "BBBBBBBB", 0, 0) == 0);
    CHECK(r.prev == 0 && r.cur == 1 && r.bank[1].h[DH_BOOT] == 2);
    s = walk(&r.bank[0]);
    CHECK(s.n == 100 && !strcmp(s.text, "line 99"));

    /* wrap: many records, the oldest go, the numbers stay in a row; one too long for a quarter of the bank is lost */
    for (i = 0; i < 5000; i++) {
        n = snprintf(line, sizeof(line), "wrap %u", i);
        dring_put(&r.bank[1], i % 3 ? DR_LOG : DR_SNAP, i, line, n, "..", 2);
    }
    s = walk(&r.bank[1]);
    CHECK(s.n > 1000 && s.n < 5000 && s.last == 4999 && !s.bad && !strcmp(s.text, "wrap 4999.."));
    CHECK(r.bank[1].h[DH_HEAD] - r.bank[1].h[DH_TAIL] <= r.bank[1].size && !s.gaps && !s.skipped);
    /* the RAM of a camera that went down (a bank of 85 s, 2 records read with version 1): damage in the middle -
     * a header's bit, a data bit (the CRC), a run of zeros over several records - costs the records it hits, the walk
     * goes on to the head */
    {
        seen_t whole = s;
        u32 p1 = r.bank[1].h[DH_TAIL], k, len;
        u8 *d = (u8 *)r.bank[1].d;

        for (k = 0; k < 10; k++) {          /* the 11th record from the tail */
            len = d[(p1 + 2) % 65536] | d[(p1 + 3) % 65536] << 8;
            p1 += DRING_REC + (len + 3) / 4 * 4;
        }
        d[(p1 + 5) % 65536] ^= 0x10;        /* its number */
        d[(p1 + 300) % 65536] ^= 0x01;      /* a few records on: a byte of data or header */
        memset(d + (p1 + 2000) % 65000 / 4 * 4, 0, 400);   /* further on: 400 bytes of zeros */
        s = walk(&r.bank[1]);
        CHECK(s.gaps == 3 && s.skipped > 400 && s.n + 4 < whole.n && s.n + 20 > whole.n && s.last == 4999);
        CHECK(!strcmp(s.text, "wrap 4999.."));
    }
    memset(big, 1, sizeof(big));
    CHECK(!dring_put(&r.bank[1], DR_SNAP, 0, big, sizeof(big), 0, 0) && r.bank[1].h[DH_LOST] == 1);

    /* power-on 3: the newer bank (1) is the run before; bank 0 starts again */
    CHECK(dring_open(&r, host_keep, sizeof(host_keep), "CCCCCCCC", 0, 0) == 0);
    CHECK(r.prev == 1 && r.cur == 0 && r.bank[0].h[DH_BOOT] == 3);
    CHECK(walk(&r.bank[0]).n == 0 && walk(&r.bank[1]).last == 4999);

    /* a damaged header (a word of the fixed part) is not a run before */
    r.bank[0].h[DH_SIZE] ^= 4;
    r.bank[1].h[DH_RUN0] ^= 1;
    CHECK(!dring_valid(&r.bank[0]) && !dring_valid(&r.bank[1]));
    CHECK(dring_open(&r, host_keep, sizeof(host_keep), "DDDDDDDD", 0, 0) == 0 && r.prev == -1);
    r.bank[1].h[DH_RUN0] ^= 1;
    CHECK(dring_valid(&r.bank[1]));
    CHECK(dring_open(&r, host_keep, 100, "x", 0, 0) == -1);
}

/* ---- the memory the computer may read ---- */
static void test_memread(void)
{
    u32 at;

    CHECK(!mem_read_ok(0xa3470000, 16384, &at) && at == 0xa3470000);
    CHECK(!mem_read_ok(0x60041cf4, 4, &at) && at == 0xa0041cf4);       /* cached alias: read past the cache */
    CHECK(!mem_read_ok(0x6ffffffc, 4, &at) && at == 0xaffffffc);
    CHECK(mem_read_ok(0xafffffff, 2, &at) == -1);                      /* past the end of RAM */
    CHECK(mem_read_ok(0x70000000, 4, &at) == -1);
    CHECK(mem_read_ok(0xb0000000, 4, &at) == -1);                      /* the windows */
    CHECK(mem_read_ok(0x8ff00004, 4, &at) == -1);                      /* registers and shared words */
    CHECK(mem_read_ok(0x9890014c, 4, &at) == -1);
    CHECK(mem_read_ok(0x5ffffffc, 8, &at) == -1);
    CHECK(mem_read_ok(0xa0000000, 0, &at) == -1);
    CHECK(mem_read_ok(0xa0000000, 0xffffffff, &at) == -1);
}

/* ---- the USB operations ---- */
static const drv_ptp_fn *op(u32 code)
{
    u32 i;

    for (i = 0; i < host_ptp_n; i++)
        if (host_ptp[i].code == code)
            return &host_ptp[i].fn;
    return 0;
}

static drv_ptp_msg call(u32 code, u32 p1, u32 p2, u32 p3, u32 p4)
{
    drv_ptp_msg q = {code, 4, {p1, p2, p3, p4, 0}}, r = {0, 9, {0}};
    const drv_ptp_fn *f = op(code);

    host_ptp_out_n = host_ptp_sends = host_ptp_total = 0;
    if (f)
        (*f)(&q, &r);
    else
        r.code = 0x2005;
    return r;
}

static drv_ptp_msg put(u32 sub, u32 p2, const void *data, u32 len)
{
    host_ptp_in = data;
    host_ptp_in_n = len;
    return call(DBG_OP_PUT, sub, p2, 0, 0);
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

static u32 now_ms;

static void service(void)
{
    now_ms += 50;
    host_ticks = (host_ticks + 50000) & 0x3fffffff;
    dbg_service(omk_ms());
}

static void start(const char *ini)
{
    host_in_task = 1;
    write_file("OMKIT.INI", ini);
    CHECK(cfg_load() == 1);
    dbg_setup("RUN00001");
    log_setup(1, OMK_LOG_INFO);
    dbg_start();
}

static u32 job_wait(void)
{
    drv_ptp_msg r;
    u32 i;

    for (i = 0; i < 10; i++) {
        service();
        r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
        if ((r.p[0] >> 8 & 0xff) >= DBG_J_DONE)
            return r.p[1] | ((r.p[0] >> 8 & 0xff) == DBG_J_FAILED ? 0x100 : 0);
    }
    return 0xdead;
}

/* PUT PATH, then a READ: 0x2001 - the path taken (the job then runs), 0x201d - refused */
static u32 read_code(const char *p)
{
    CHECK(put(DBG_PATH, 0, p, strlen(p)).code == 0x2001);
    return call(DBG_OP_CMD, DBG_READ, 0, 100, 0).code;
}

/* Paths: long names (the last part, up to 39 characters, its case kept), 8.3 parts in either case; what is refused */
static void test_paths(void)
{
    static const char *const bad[] = {
        "OMKIT\\..\\OMKIT.INI", "OMKIT\\.", "OMKIT\\FILMLOOK\\..", "DCIM\\..\\X", "MISC\\A.TXT", "C:\\OMKIT\\OMKIT.INI",
        "OMKIT\\\\OMKIT.INI", "OMKIT\\OMKIT.INI\\", "\\OMKIT\\OMKIT.INI", "OMKIT\\FILMLOOK\\A:B.ISP",
        "OMKIT\\FILMLOOK\\A*.ISP", "OMKIT\\FILMLOOK\\A?.ISP", "OMKIT\\FILMLOOK\\A\"B.ISP", "OMKIT\\FILMLOOK\\A<B.ISP",
        "OMKIT\\FILMLOOK\\A>B.ISP", "OMKIT\\FILMLOOK\\A|B.ISP", "OMKIT\\FILMLOOK\\ LEAD.ISP", "OMKIT\\FILMLOOK\\.HIDDEN",
        "OMKIT\\FILMLOOK\\TRAIL.", "OMKIT\\FILMLOOK\\TRAIL ", "OMKIT\\FILMLOOK\\TAB\tX.ISP", "OMKIT\\FILMLOOK\\\x80X.ISP",
        "OMKIT\\LONG FOLDER\\A.ISP", "OMKIT\\FILMLOOKER\\A.ISP",
        "OMKIT\\FILMLOOK\\0123456789012345678901234567890123456.ISP",   /* 40 characters */
    };
    static const char long39[] = "Kodak Tri-X 400 push one stop v2 ab.ISP";
    static const char body[] = "a preset";
    char p[80];
    u32 i;
    drv_ptp_msg r;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        if (read_code(bad[i]) != 0x201d) {
            fprintf(stderr, "taken: %s\n", bad[i]);
            failed++;
        }
    CHECK(sizeof(long39) - 1 == 39);
    CHECK(drv_mkdir("C:\\OMKIT\\FILMLOOK") == 0);
    snprintf(p, sizeof(p), "FILMLOOK/%s", long39);
    write_file(p, body);
    write_file("FILMLOOK/KDK5222HC.ISP", body);
    /* 39 characters, spaces, lower case: read as named (the host's file system tells the case) */
    snprintf(p, sizeof(p), "omkit/filmlook/%s", long39);
    CHECK(read_code(p) == 0x2001 && job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[2] == sizeof(body) - 1);
    CHECK(call(DBG_OP_GET, DBG_XFER, 0, r.p[2], 0).code == 0x2001 && !memcmp(host_ptp_out, body, sizeof(body) - 1));
    /* a 9.3 name; the 8.3 parts in lower case are taken as upper */
    CHECK(read_code("omkit/filmlook/KDK5222HC.ISP") == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0).p[2] == sizeof(body) - 1);
    /* a long name's case is kept: another case is another file on the host (the camera compares without case) */
    CHECK(read_code("OMKIT\\FILMLOOK\\kdk5222hc.isp") == 0x2001 && job_wait() == (0x100 | DBG_E_OPEN));
    /* the folder listed: the long names whole */
    host_find = 1;
    CHECK(put(DBG_PATH, 0, "OMKIT/FILMLOOK", 14).code == 0x2001 && call(DBG_OP_CMD, DBG_LIST, 0, 0, 0).code == 0x2001);
    CHECK(job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[2] == 2 * DBG_LIST_REC);
    call(DBG_OP_GET, DBG_XFER, 0, r.p[2], 0);
    CHECK(!strcmp((char *)host_ptp_out + 16, long39) || !strcmp((char *)host_ptp_out + DBG_LIST_REC + 16, long39));
    host_find = 0;
}

static void test_proto(void)
{
    drv_ptp_msg r;
    seen_t s;
    dring_bank b;

    memset(host_keep, 0, sizeof(host_keep));
    host_tasks[0].id = 7, host_tasks[0].state = DRV_TS_RUN, strcpy(host_tasks[0].name, "OMK_LOAD");
    host_tasks[1].id = 0x51, host_tasks[1].state = DRV_TS_WAI, host_tasks[1].wait = DRV_TW_RDTQ;
    host_tasks[1].wobj = 0x30, strcpy(host_tasks[1].name, "FILECLBK");
    host_ntasks = 2;
    start("[debug]\r\nenabled = on\r\nring_level = info\r\nbogus = 1\r\n");
    CHECK(host_ptp_n == 3 && host_ptp_installs == 1);
    CHECK(host_ptp[0].phase == 0 && host_ptp[1].phase == 1 && host_ptp[2].phase == 2);
    r = call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0);
    CHECK(r.code == 0x2001 && r.n == 5 && r.p[0] == DBG_MAGIC && r.p[1] == DBG_PROTOCOL && r.p[2] == ((u32)atoi(CORE_VERSION) << 16 | (u32)atoi(strchr(CORE_VERSION, '.') + 1)));
    CHECK((r.p[3] & (DBG_F_RING | DBG_F_PTP | DBG_F_BUFFERS)) == (DBG_F_RING | DBG_F_PTP | DBG_F_BUFFERS));
    CHECK(!(r.p[3] & (DBG_F_WRITE | DBG_F_NO_CARD)) && r.p[4] == 1);
    CHECK(call(DBG_OP_CMD, 0x41, 0, 0, 0).code == 0x2005);              /* camera control: kept free */
    CHECK(call(DBG_OP_CMD, 99, 0, 0, 0).code == 0x2005);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 10, 0, 0).code == 0x200f);        /* no write key */
    CHECK(r.p[3] & DBG_F_FILES);
    write_file("GONE.TXT", "x");
    CHECK(put(DBG_PATH, 0, "OMKIT\\GONE.TXT", 14).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_REMOVE, 0, 0, 0).code == 0x200f && file_size("GONE.TXT") == 1);
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x200f);
    CHECK(put(DBG_WDATA, 0, "x", 1).code == 0x200f);
    /* the test scenario: its state for anyone, a start or a stop only with the write key; the build and the run */
    r = call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_STATUS, 0, 0);
    CHECK(r.code == 0x2001 && r.n == 5 && r.p[0] == SHOOT_IDLE);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_START, 0, 0).code == 0x200f);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, 7, 0, 0).code == 0x201d);
    CHECK(call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & (DBG_F_SHOOT | DBG_F_INFO));
    r = call(DBG_OP_GET, DBG_INFO, 0, 0, 0);
    host_ptp_out[host_ptp_out_n] = 0;
    CHECK(r.code == 0x2001 && r.p[0] == host_ptp_out_n && host_ptp_out_n < DBG_INFO_MAX);
    {
        static const char want[] = "core=" CORE_VERSION "\nbuild=" CORE_BUILD "\nrun=RUN00001\npower-on=1\n";

        CHECK(!strncmp((char *)host_ptp_out, want, sizeof(want) - 1));
    }
    CHECK(strstr((char *)host_ptp_out, "\nrestart=no\nshoot=idle\n") != 0);
    CHECK(strstr((char *)host_ptp_out, "\nkind=debug\n") != 0);          /* the build's kind */

    /* the log reaches the ring; the snapshots name the watched tasks; the core task's write of the log is marked */
    log_printf(OMK_LOG_INFO, "hello ring");
    log_printf(OMK_LOG_DEBUG, "not kept: below the ring's level");
    service();
    log_flush();
    r = call(DBG_OP_GET, DBG_BANKS, 0, 0, 0);
    CHECK(r.code == 0x2001 && host_ptp_out_n == 144 && host_ptp_total == 144);
    CHECK(!memcmp(host_ptp_out, "OMKD", 4) && host_ptp_out[136] == 0 && host_ptp_out[140] == 0xff);
    b.h = (volatile u32 *)host_keep;
    b.d = host_keep + 128;
    b.size = 65536;
    s = walk(&b);
    CHECK(s.n > 5 && s.types[DR_LOG] && s.types[DR_MAP] == 1 && s.types[DR_SNAP] >= 2 && s.types[DR_MARK] >= 2 && !s.bad);
    r = call(DBG_OP_GET, DBG_BANK, 0, 0, 4096);
    CHECK(r.code == 0x2001 && r.n == 3 && r.p[0] == 4096 && host_ptp_out_n == 4096 && r.p[1] == 0 && r.p[2] > 100);
    CHECK(host_ptp_out[0] == DRING_SYNC);
    CHECK(call(DBG_OP_GET, DBG_BANK, 1, 0, 64).code == 0x201d);          /* no run before */
    CHECK(call(DBG_OP_GET, DBG_BANK, 0, 0, DBG_STAGE + 2).code == 0x201d);

    /* memory: the white list, the copy */
    memset(host_mem, 0xab, sizeof(host_mem));
    r = call(DBG_OP_GET, DBG_MEM, 0xa0001000, 256, 0);
    CHECK(r.code == 0x2001 && host_ptp_out_n == 256 && host_ptp_out[255] == 0xab);
    CHECK(call(DBG_OP_GET, DBG_MEM, 0x90000000, 4, 0).code == 0x201d && host_ptp_out_n == 0);
    CHECK(call(DBG_OP_GET, DBG_MEM, 0xa0001000, DBG_STAGE + 4, 0).code == 0x201d);
    r = call(DBG_OP_GET, DBG_HIST, 0, 0, 0);
    CHECK(r.code == 0x2001 && host_ptp_out_n == 488);
    CHECK(call(DBG_OP_GET, 77, 0, 0, 0).code == 0x2005);

    /* jobs: the path, a read, the task snapshot; paths outside OMKIT and DCIM are refused */
    CHECK(put(DBG_PATH, 0, "omkit/omkit.ini", 15).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_READ, 0, 1000, 0).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2019);           /* one job at a time */
    CHECK(job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[2] == (u32)file_size("OMKIT.INI") && r.p[4] == r.p[2]);
    r = call(DBG_OP_GET, DBG_XFER, 0, r.p[2], 0);
    CHECK(r.code == 0x2001 && !memcmp(host_ptp_out, "[debug]", 7));
    CHECK(call(DBG_OP_GET, DBG_XFER, 0, 100000, 0).code == 0x201d);
    /* the next piece from an offset; past the end - nothing, no error (the tool stops at a short piece) */
    CHECK(call(DBG_OP_CMD, DBG_READ, 1, 6, 0).code == 0x2001 && job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[2] == 6 && r.p[4] == 7);
    r = call(DBG_OP_GET, DBG_XFER, 0, 6, 0);
    CHECK(r.code == 0x2001 && !memcmp(host_ptp_out, "debug]", 6));
    CHECK(call(DBG_OP_CMD, DBG_READ, 100000, 10, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0).p[2] == 0);
    /* a folder: attributes, size (the firmware's entry +16), times, name */
    host_find = 1;
    CHECK(put(DBG_PATH, 0, "OMKIT", 5).code == 0x2001 && call(DBG_OP_CMD, DBG_LIST, 0, 0, 0).code == 0x2001);
    CHECK(job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[2] >= DBG_LIST_REC && r.p[2] % DBG_LIST_REC == 0 && !(r.p[4] >> 31));
    r = call(DBG_OP_GET, DBG_XFER, 0, r.p[2], 0);
    {
        u32 i, found = 0;

        for (i = 0; i < host_ptp_out_n; i += DBG_LIST_REC)
            if (!strcmp((char *)host_ptp_out + i + 16, "OMKIT.INI"))
                found = *(u32 *)(host_ptp_out + i) == 0x20 && *(u32 *)(host_ptp_out + i + 4) == (u32)file_size("OMKIT.INI") &&
                        *(u32 *)(host_ptp_out + i + 12) == 0x5d787263;
        CHECK(found);
    }
    host_find = 0;
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0);
    CHECK(r.p[4] == 2 && r.p[2] == DBG_SNAP_HEAD + 2 * DBG_SNAP_TASK + DBG_SNAP_OBJ);
    r = call(DBG_OP_GET, DBG_XFER, 0, r.p[2], 0);
    CHECK(!memcmp(host_ptp_out, "OMKS", 4) && !strcmp((char *)host_ptp_out + DBG_SNAP_HEAD + DBG_SNAP_TASK + 72, "FILECLBK"));
    CHECK(put(DBG_PATH, 0, "DCIM\\..\\X", 9).code == 0x2001 && call(DBG_OP_CMD, DBG_READ, 0, 10, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "MISC\\A.TXT", 10).code == 0x2001 && call(DBG_OP_CMD, DBG_READ, 0, 10, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "OMKIT\\TOOLONGFOLDER\\A.TXT", 25).code == 0x2001 &&
          call(DBG_OP_CMD, DBG_READ, 0, 10, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "DCIM\\100OLYMP", 13).code == 0x2001 && call(DBG_OP_CMD, DBG_LIST, 0, 0, 0).code == 0x2001);
    CHECK(job_wait() == 0);
    CHECK(put(DBG_PATH, 0, "OMKIT\\NONE.TXT", 14).code == 0x2001 && call(DBG_OP_CMD, DBG_READ, 0, 10, 0).code == 0x2001);
    CHECK(job_wait() == (0x100 | DBG_E_OPEN));
    test_paths();
    /* level and mark */
    r = call(DBG_OP_CMD, DBG_LEVEL, OMK_LOG_DEBUG, 0, 0);
    CHECK(r.code == 0x2001 && r.p[0] == OMK_LOG_INFO);
    CHECK(call(DBG_OP_CMD, DBG_LEVEL, 9, 0, 0).code == 0x201d);
    CHECK(call(DBG_OP_CMD, DBG_MARK, 5, 0, 0).code == 0x2001);
    service();
    log_printf(OMK_LOG_DEBUG, "kept now");
    s = walk(&b);
    CHECK(strstr(s.text + 1, " D kept now") && s.text[0] == OMK_LOG_DEBUG);
}

static u32 crc_of(const char *s, u32 n)
{
    return crc32_update(0, s, n);
}

static void test_write(void)
{
    static const char body[] = "new module image";
    drv_ptp_msg r;
    long n;

    memset(host_keep, 0, sizeof(host_keep));
    write_file("MODULES_OLD", "x");
    start("[debug]\r\nenabled = on\r\nwrite = on\r\n");
    CHECK(call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & DBG_F_WRITE);
    /* writes: the OMKit folder only */
    CHECK(put(DBG_PATH, 0, "DCIM\\100OLYMP\\P1.JPG", 20).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "OMKIT", 5).code == 0x2001 && call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "OMKIT\\OMKDBG.TMP", 16).code == 0x2001 && call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x2001);
    CHECK(job_wait() == (0x100 | DBG_E_PATH));
    CHECK(put(DBG_WDATA, 0, "abcd", 4).code == 0x201d);                 /* no file open */
    /* a file in a folder that is not there yet, in two pieces, then replaced; every card operation takes 5 ms (the job ends
     * later than the service pass began: the open file must not look idle) */
    host_fopen_us = 5000;
    CHECK(put(DBG_PATH, 0, "OMKIT\\MODULES\\HELLO.OMM", 23).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, sizeof(body) - 1, crc_of(body, sizeof(body) - 1), 0).code == 0x2001);
    CHECK(job_wait() == 0);
    CHECK(put(DBG_WDATA, 4, body, 6).code == 0x201d);                   /* not where the file ends */
    CHECK(put(DBG_WDATA, 0, body, 6).code == 0x2001 && job_wait() == 0);
    CHECK(put(DBG_WDATA, 6, body + 6, 100).code == 0x201d);             /* past the size given */
    CHECK(put(DBG_WDATA, 6, body + 6, sizeof(body) - 7).code == 0x2001 && job_wait() == 0);
    CHECK(file_size("MODULES/HELLO.OMM") == -1 && file_size("MODULES/OMKDBG.TMP") >= 0);
    CHECK(call(DBG_OP_CMD, DBG_WCOMMIT, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    n = file_size("MODULES/HELLO.OMM");
    CHECK(n == (long)sizeof(body) - 1 && file_size("MODULES/OMKDBG.TMP") == -1);
    host_fopen_us = 0;
    /* a wrong sum: the old file stays */
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 3, 12345, 0).code == 0x2001 && job_wait() == 0);
    CHECK(put(DBG_WDATA, 0, "xyz", 3).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_WCOMMIT, 0, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_CRC));
    CHECK(file_size("MODULES/HELLO.OMM") == n && file_size("MODULES/OMKDBG.TMP") == -1);
    /* too short: the old file stays; abort drops the temporary file */
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 10, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_WCOMMIT, 0, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_SIZE));
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 10, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_WABORT, 0, 0, 0).code == 0x2001 && job_wait() == 0 && file_size("MODULES/OMKDBG.TMP") == -1);
    /* the restart: the key word; refused while a file is open; else the job ends first, the firmware's reboot request
     * follows half a second later, once; no power-off in 5 s - a warning, and a new restart may be asked for */
    CHECK(call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & DBG_F_RESTART);
    CHECK(call(DBG_OP_CMD, DBG_RESTART, 1, 0, 0).code == 0x201d);
    CHECK(put(DBG_PATH, 0, "OMKIT/A.TXT", 11).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 10, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_STATE));
    CHECK(call(DBG_OP_CMD, DBG_WABORT, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    host_restarts = 0;
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_STATUS, 0, 0, 0).p[4] == 500 && host_restarts == 0);
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_STATE));
    {
        u32 i;

        for (i = 0; i < 12; i++)                /* 600 ms */
            service();
        CHECK(host_restarts == 1);
        for (i = 0; i < 100; i++)               /* 5 s more: not taken */
            service();
        CHECK(host_restarts == 1);
    }
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x2001 && job_wait() == 0);

    /* the test scenario over USB: the steps of PUT TEXT; it waits while the camera does not shoot (host_app 0: not the
     * shooting state, as in the MTP mode), one at a time, stopped; a step not understood */
    CHECK(put(DBG_TEXT, 0, "keep\x01", 5).code == 0x201d);
    CHECK(put(DBG_TEXT, 0, "keep", 4).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_START, 0, 0).code == 0x2001 && job_wait() == 0);
    r = call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_STATUS, 0, 0);
    CHECK(r.p[0] == (SHOOT_RUNNING | 1 << 8) && r.p[2] == 0 && r.p[4] >> 16 == 1);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_START, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_BUSY));
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_STOP, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_STATUS, 0, 0).p[0] == SHOOT_STOPPED);
    CHECK(put(DBG_TEXT, 0, "look:", 5).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_SHOOT, DBG_SHOOT_START, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_STEPS));
    r = call(DBG_OP_GET, DBG_INFO, 0, 0, 0);
    host_ptp_out[host_ptp_out_n] = 0;
    CHECK(strstr((char *)host_ptp_out, "\nshoot=stopped\n") != 0);
}

/* The RAM log of this power-on (bank 0) holds a record with this text */
static const char *has_text;
static int has_found;

static void has_fn(u32 type, u32 seq, u32 ms, const u8 *data, u32 len, void *ctx)
{
    u32 i, n = strlen(has_text);

    (void)type, (void)seq, (void)ms, (void)ctx;
    for (i = 0; i + n <= len && !has_found; i++)
        has_found = !memcmp(data + i, has_text, n);
}

static int ram_has(const char *text)
{
    dring_bank b;
    u32 gaps, skipped;

    b.h = (volatile u32 *)host_keep;
    b.d = host_keep + 128;
    b.size = 65536;
    has_text = text;
    has_found = 0;
    dring_walk(&b, walk_buf, b.size / 4, has_fn, 0, &gaps, &skipped);
    return has_found;
}

/* PUT PATH, then a REMOVE: its job's result (0x100 | code when it failed), 0x201d - the path refused */
static u32 remove_result(const char *p)
{
    u32 code;

    CHECK(put(DBG_PATH, 0, p, strlen(p)).code == 0x2001);
    code = call(DBG_OP_CMD, DBG_REMOVE, 0, 0, 0).code;
    return code == 0x2001 ? job_wait() : code;
}

/* DCIM (writes on): a new RAW in the camera's name forms only - its folders made, never a file that is there, never
 * another name; a removal takes it and its JPEG. The host keeps C:\DCIM as host_dir/C:/DCIM (not under the OMKit root) */
static void test_dcim(void)
{
    static const char *const bad[] = {
        "DCIM\\100OMSYS\\PC180001.JPG", "DCIM\\099OMSYS\\PC180001.ORF", "DCIM\\100OLYMP\\PC180001.ORF",
        "DCIM\\100OMSYS\\PC320001.ORF", "DCIM\\100OMSYS\\PC000001.ORF", "DCIM\\100OMSYS\\PD180001.ORF",
        "DCIM\\100OMSYS\\PC180000.ORF", "DCIM\\100OMSYS\\XC180001.ORF", "DCIM\\100OMSYS\\PC18001.ORF",
        "DCIM\\100OMSYS\\SUB\\PC180001.ORF", "DCIM\\PC180001.ORF", "DCIM\\100OMSYS\\PC180001.ORF1", "DCIM\\1A0OMSYS\\PC180001.ORF",
        "DCIM\\100OMSYS\\PC1A0001.ORF", "MISC\\100OMSYS\\PC180001.ORF"};
    static const char raw[] = "a synthetic raw";
    u32 i;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(put(DBG_PATH, 0, bad[i], strlen(bad[i])).code == 0x2001);
        CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x201d);
    }
    CHECK(remove_result("DCIM\\100OMSYS\\PC180001.TXT") == 0x201d);
    drv_mkdir("C:");                        /* the host's stand-in for the card's root (DCIM itself is made by core) */
    /* new folders, the file in lower case; the temporary file in that folder, gone after the commit */
    CHECK(put(DBG_PATH, 0, "dcim/101omsys/pc180001.orf", 26).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, sizeof(raw) - 1, crc_of(raw, sizeof(raw) - 1), 0).code == 0x2001 && job_wait() == 0);
    CHECK(put(DBG_WDATA, 0, raw, sizeof(raw) - 1).code == 0x2001 && job_wait() == 0);
    CHECK(file_size("C:/DCIM/101OMSYS/OMKDBG.TMP") >= 0);
    CHECK(call(DBG_OP_CMD, DBG_WCOMMIT, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(file_size("C:/DCIM/101OMSYS/PC180001.ORF") == (long)sizeof(raw) - 1);
    CHECK(file_size("C:/DCIM/101OMSYS/OMKDBG.TMP") == -1);
    CHECK(ram_has("I debug: C:\\DCIM\\101OMSYS\\PC180001.ORF written"));
    /* there already: never replaced */
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_KEPT));
    CHECK(file_size("C:/DCIM/101OMSYS/PC180001.ORF") == (long)sizeof(raw) - 1);
    CHECK(ram_has("debug: C:\\DCIM\\101OMSYS\\PC180001.ORF NOT written: there already"));
    /* a picture that comes while the data does: kept, ours dropped */
    CHECK(put(DBG_PATH, 0, "DCIM\\101OMSYS\\PC180002.ORF", 26).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 3, crc_of("xyz", 3), 0).code == 0x2001 && job_wait() == 0);
    CHECK(put(DBG_WDATA, 0, "xyz", 3).code == 0x2001 && job_wait() == 0);
    write_file("C:/DCIM/101OMSYS/PC180002.ORF", "camera's");
    CHECK(call(DBG_OP_CMD, DBG_WCOMMIT, 0, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_KEPT));
    CHECK(file_size("C:/DCIM/101OMSYS/PC180002.ORF") == 8 && file_size("C:/DCIM/101OMSYS/OMKDBG.TMP") == -1);
    /* the removal: the RAWs and a JPEG of the camera's form; not the folder */
    write_file("C:/DCIM/101OMSYS/PC180003.JPG", "jpeg");
    CHECK(remove_result("DCIM\\101OMSYS\\PC180003.JPG") == 0 && file_size("C:/DCIM/101OMSYS/PC180003.JPG") == -1);
    CHECK(remove_result("DCIM\\101OMSYS\\PC180001.ORF") == 0 && remove_result("DCIM\\101OMSYS\\PC180002.ORF") == 0);
    CHECK(remove_result("DCIM\\101OMSYS\\PC180001.ORF") == (0x100 | DBG_E_OPEN));
    CHECK(remove_result("DCIM\\101OMSYS") == 0x201d);
}

/* REMOVE (writes on): a file of the OMKit folder, never one core needs or a folder; a line in the log */
static void test_files(void)
{
    static const char *const kept[] = {"OMKIT\\CORE.BIN", "omkit/omkit.ini", "OMKIT\\LOG\\CORE.LOG", "OMKIT\\core.bin.bak",
                                       "OMKIT\\Core.Bin"};
    u32 i;

    memset(host_keep, 0, sizeof(host_keep));
    start("[debug]\r\nenabled = on\r\nwrite = on\r\n");
    write_file("CORE.BIN", "image");
    write_file("core.bin.bak", "image");
    drv_mkdir("C:\\OMKIT\\LOG");            /* the log's folder: made by core's start on the camera, maybe here */
    write_file("LOG/CORE.LOG", "log");
    CHECK(drv_mkdir("C:\\OMKIT\\FILMLOOK") == 0 && drv_mkdir("C:\\OMKIT\\FILMLOOK\\SUB") == 0);
    for (i = 0; i < sizeof(kept) / sizeof(kept[0]); i++)
        CHECK(remove_result(kept[i]) == (0x100 | DBG_E_KEPT));
    CHECK(file_size("CORE.BIN") == 5 && file_size("core.bin.bak") == 5 && file_size("OMKIT.INI") > 0 &&
          file_size("LOG/CORE.LOG") >= 3);
    /* a folder; outside the OMKit folder, the folder itself, a bad path - refused before a job */
    CHECK(remove_result("OMKIT\\FILMLOOK\\SUB") == (0x100 | DBG_E_KEPT) && remove_result("OMKIT\\FILMLOOK") == (0x100 | DBG_E_KEPT));
    CHECK(remove_result("OMKIT") == 0x201d && remove_result("DCIM\\100OLYMP\\P1.JPG") == 0x201d);
    CHECK(remove_result("OMKIT\\FILMLOOK\\..\\..\\X.TXT") == 0x201d && remove_result("OMKIT\\FILMLOOK\\A:B") == 0x201d);
    /* not there; an 8.3 file in lower case; a second time - not there */
    CHECK(remove_result("OMKIT\\FILMLOOK\\NONE.ISP") == (0x100 | DBG_E_OPEN));
    write_file("FILMLOOK/TRIXF.ISP", "preset");
    CHECK(remove_result("omkit/filmlook/trixf.isp") == 0 && file_size("FILMLOOK/TRIXF.ISP") == -1);
    CHECK(remove_result("OMKIT\\FILMLOOK\\TRIXF.ISP") == (0x100 | DBG_E_OPEN));
    CHECK(ram_has("I debug: C:\\OMKIT\\FILMLOOK\\TRIXF.ISP removed"));
    CHECK(ram_has("W debug: C:\\OMKIT\\CORE.BIN NOT removed: core needs it, or a folder"));
    /* not while a write over USB is open */
    write_file("FILMLOOK/TRIXHCF.ISP", "preset");
    CHECK(put(DBG_PATH, 0, "OMKIT\\FILMLOOK\\NEW.ISP", 22).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(remove_result("OMKIT\\FILMLOOK\\TRIXHCF.ISP") == (0x100 | DBG_E_STATE) && file_size("FILMLOOK/TRIXHCF.ISP") == 6);
    CHECK(call(DBG_OP_CMD, DBG_WABORT, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(remove_result("OMKIT\\FILMLOOK\\TRIXHCF.ISP") == 0 && file_size("FILMLOOK/TRIXHCF.ISP") == -1);
    /* long names: the firmware writes and removes 8.3 names only - refused with a line, nothing touched */
    write_file("FILMLOOK/KDK5222HCF.ISP", "preset");
    CHECK(remove_result("OMKIT\\FILMLOOK\\KDK5222HCF.ISP") == (0x100 | DBG_E_LONG) && file_size("FILMLOOK/KDK5222HCF.ISP") == 6);
    CHECK(remove_result("OMKIT\\FILMLOOK\\Kodak Tri-X 400.ISP") == (0x100 | DBG_E_OPEN));
    CHECK(ram_has("debug: C:\\OMKIT\\FILMLOOK\\KDK5222HCF.ISP NOT removed: a long name"));
    CHECK(put(DBG_PATH, 0, "OMKIT\\FILMLOOK\\KDK5222HC.ISP", 28).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_LONG));
    CHECK(file_size("FILMLOOK/KDK5222HC.ISP") == -1 && file_size("FILMLOOK/OMKDBG.TMP") == -1);
    CHECK(put(DBG_WDATA, 0, "abcd", 4).code == 0x201d);                 /* nothing open */
    CHECK(ram_has("debug: C:\\OMKIT\\FILMLOOK\\KDK5222HC.ISP NOT written: a long name"));
    /* an 8.3 target that is a folder */
    CHECK(put(DBG_PATH, 0, "OMKIT\\FILMLOOK\\SUB", 18).code == 0x2001);
    CHECK(call(DBG_OP_CMD, DBG_WBEGIN, 4, 0, 0).code == 0x2001 && job_wait() == (0x100 | DBG_E_PATH));
    test_dcim();
}

static void test_nocard(void)
{
    omk_store *s;
    u32 v = 5;

    memset(host_keep, 0, sizeof(host_keep));
    start("[debug]\r\nenabled = on\r\ncard_writes = off\r\n");
    CHECK(!core_card_ok() && (call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & DBG_F_NO_CARD));
    s = store_open("TEST", 64);
    CHECK(s && store_set(s, 1, &v, 4, OMK_STORE_PERSIST) == 0);
    log_printf(OMK_LOG_INFO, "not on the card");
    host_ticks = (host_ticks + 20000000) & 0x3fffffff;
    store_service(omk_ms());
    store_save_all();
    log_flush();
    CHECK(file_size("STORE/TEST.STA") == -1 && file_size("STORE/TEST.STB") == -1 && file_size("LOG/CORE.LOG") == -1);
    CHECK(store_get(s, 1, &v, 4) == 4 && v == 5);
    CHECK(log_level() >= OMK_LOG_INFO);
}

/* [debug] stuck_mem: the ranges' words into the log once, when the application stays in a passing state; a range out of
 * the readable memory ends the list (warned) */
static void test_stuck(void)
{
    u32 i;
    long n;
    char *t, p[512];
    FILE *f;

    memset(host_keep, 0, sizeof(host_keep));
    for (i = 0; i < 64; i++)
        host_mem[i] = (u8)i;
    start("[debug]\r\nenabled = on\r\nstuck_mem = 0xa0001000:32, 0x60001010:4, 0x90000000:16, 0xa0001000:16\r\n");
    host_ui_state = DRV_UI_HALF;            /* the half-press state, for good */
    for (i = 0; i < 40; i++)
        service();
    host_ui_state = 0;
    log_flush();
    snprintf(p, sizeof(p), "%s/LOG/CORE.LOG", host_dir);
    f = fopen(p, "rb");
    t = calloc(1, 65536);
    n = f && t ? (long)fread(t, 1, 65535, f) : 0;
    if (f)
        fclose(f);
    CHECK(n > 0 && strstr(t, "debug: stuck_mem: a range not ADDR:LEN of readable memory"));
    CHECK(n > 0 && strstr(t, "debug: application state 5101 for"));
    CHECK(n > 0 && strstr(t, "debug: mem a0001000: 03020100 07060504 0b0a0908 0f0e0d0c"));
    CHECK(n > 0 && strstr(t, "debug: mem a0001010: 13121110 17161514 1b1a1918 1f1e1d1c"));
    CHECK(n > 0 && strstr(t, "debug: mem 60001010: 13121110 00000000 00000000 00000000"));
    CHECK(n > 0 && !strstr(t, "debug: mem a0001020"));     /* once a stay; the range after the bad one left out */
    CHECK(n > 0 && strstr(t, "debug: stuck_mem words (stuck)"));
    free(t);
}

/* ---- MTP after a restart over USB (debug.c and handsfree.c) ---- */
extern int host_rtc_ok;
extern u32 host_rtc_sec;

static volatile u32 *bank_head(int i)
{
    return (volatile u32 *)(host_keep + i * DRING_HEAD);
}

/* A start of core as main.c makes it: the ring, the log, the hold (no SHOOT.RUN unless written), the service */
static void power_on(const char *ini)
{
    host_ptp_n = 0;                         /* the operations are added anew at every start */
    start(ini);
    hf_setup(shoot_once());
}

/* The core loop for ms: the debug service and the hold; the camera in its USB dialog takes OK as the item under the
 * cursor (Storage), which the hook turns into the mode held */
static void run_usb(u32 ms)
{
    u32 end = now_ms + ms;

    while ((s32)(now_ms - end) < 0) {
        service();
        hf_service(omk_ms());
        if (host_ok_presses && host_usb_choice == DRV_USB_DIALOG)
            host_usb_take(DRV_USB_STORAGE);
    }
}

/* RESTART over USB, its request posted (the job ends, the request 500 ms later) */
static void restart_posted(void)
{
    int before;

    run_usb(5100);                          /* a request of an earlier start (the statics outlive it here) lapses */
    before = host_restarts;
    CHECK(call(DBG_OP_CMD, DBG_RESTART, DBG_RESTART_KEY, 0, 0).code == 0x2001 && job_wait() == 0);
    run_usb(600);
    CHECK(host_restarts == before + 1);
}

static char *read_log(void)
{
    static char t[1 << 17];
    char p[512];
    FILE *f;
    size_t n = 0;

    log_flush();
    snprintf(p, sizeof(p), "%s/LOG/CORE.LOG", host_dir);
    f = fopen(p, "rb");
    if (f) {
        n = fread(t, 1, sizeof(t) - 1, f);
        fclose(f);
    }
    t[n] = 0;
    return t;
}

static int info_has(const char *what)
{
    call(DBG_OP_GET, DBG_INFO, 0, 0, 0);
    host_ptp_out[host_ptp_out_n] = 0;
    return strstr((char *)host_ptp_out, what) != 0;
}

/* The start after core's RESTART answers the camera's USB dialog with MTP, once: the flag and the clock's second in the
 * bank of the run that asked; an ordinary start after that start finds none; a request whose restart did not come is
 * withdrawn after 5 s, and one older than 300 s is not taken; the clock not readable: no age, taken; the camera's own
 * MTP (its USB mode) lets the hold go at once */
static void test_usbmtp(void)
{
    static const char ini[] = "[debug]\r\nenabled = on\r\nwrite = on\r\n";
    u32 installs;

    memset(host_keep, 0, sizeof(host_keep));
    host_ui_state = -1;                     /* the PC mode of USB: the application state is not readable */
    host_usb_choice = DRV_USB_MTP;
    host_rtc_sec = 1000;
    power_on(ini);                          /* bank 0 */
    CHECK(host_usb_installs == 0 && host_usb_mode == 0 && info_has("\nusb_auto=none\n"));
    CHECK(call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & DBG_F_USB_MTP);
    restart_posted();
    CHECK((bank_head(0)[DH_FLAGS] & DF_RESTART) && bank_head(0)[DH_CAUSE] == 1000);
    dbg_ended();

    /* the restart: the dialog is up when core starts; OK at 3 s, the hook makes it MTP, the hold let go */
    host_rtc_sec = 1012;
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 1 */
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_RESTART) && (bank_head(0)[DH_FLAGS] & DF_ENDED));
    CHECK(host_usb_installs == 1 && host_usb_mode == DRV_USB_MTP && info_has("\nusb_auto=waiting\n"));
    run_usb(5000);
    CHECK(host_ok_presses == 1 && host_usb_hits == 1 && host_usb_choice == DRV_USB_MTP && host_usb_mode == 0);
    CHECK(info_has("\nusb_auto=mtp-by-core\n"));
    CHECK(strstr(read_log(), "debug: the start after a restart over USB 12 s ago: MTP held for the USB dialog") != 0);
    CHECK(strstr(read_log(), "debug: the USB dialog: MTP chosen after the debug restart (OK pressed 1 of 5, hook 1 times, "
                             "USB choice 2 (MTP)") != 0);
    dbg_ended();

    /* an ordinary power-on after it: nothing asked for, the dialog is the camera's own */
    installs = host_usb_installs;
    host_usb_choice = DRV_USB_DIALOG;
    host_ok_presses = host_usb_hits = 0;
    power_on(ini);                          /* bank 0 */
    run_usb(5000);
    CHECK(host_usb_installs == installs && host_usb_mode == 0 && host_ok_presses == 0 && info_has("\nusb_auto=none\n"));

    /* a request whose restart did not come (not taken in 5 s): withdrawn */
    host_usb_choice = DRV_USB_MTP;
    restart_posted();
    CHECK(bank_head(0)[DH_FLAGS] & DF_RESTART);
    run_usb(5000);
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_RESTART) && (bank_head(0)[DH_FLAGS] & DF_SESSION) &&
          bank_head(0)[DH_CAUSE] == 1012);  /* the session's mark (session_mtp on) keeps the job's second */
    CHECK(strstr(read_log(), "debug: the reboot request was not taken") != 0);

    /* one taken, but the camera came on only 6 minutes later, by hand: not taken */
    host_rtc_sec = 2000;
    restart_posted();
    dbg_ended();
    host_rtc_sec = 2000 + DBG_RESTART_MTP_S + 60;
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 1 */
    CHECK(host_usb_installs == installs && host_usb_mode == 0 && info_has("\nusb_auto=too-old\n"));
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_RESTART));
    CHECK(strstr(read_log(), "debug: the run before asked for a restart over USB 360 s ago (more than 300 s)") != 0);

    /* the clock not readable at the request: no age, taken; the camera's own MTP (its USB mode): let go at once */
    host_rtc_ok = 0;
    host_usb_choice = DRV_USB_MTP;
    restart_posted();
    CHECK((bank_head(1)[DH_FLAGS] & DF_RESTART) && bank_head(1)[DH_CAUSE] == 0);
    dbg_ended();
    host_rtc_ok = 1;
    host_ok_presses = 0;
    power_on(ini);                          /* bank 0 */
    CHECK(host_usb_mode == DRV_USB_MTP);
    run_usb(200);
    CHECK(host_usb_mode == 0 && host_ok_presses == 0 && info_has("\nusb_auto=camera-own\n"));
    CHECK(strstr(read_log(), "debug: the start after a restart over USB (its age unknown)") != 0);
}

/* A scenario without hands after the restart (session --hands-free): charge only, the request used up. A program of its
 * own: SHOOT.RUN is read once per program (once per start on the camera) */
static void test_usbmtp_scenario(void)
{
    static const char ini[] = "[debug]\r\nenabled = on\r\nwrite = on\r\n";

    memset(host_keep, 0, sizeof(host_keep));
    host_ui_state = -1;
    host_usb_choice = DRV_USB_MTP;
    host_ptp_n = 0;
    start(ini);                             /* bank 0, without SHOOT.RUN's reading */
    hf_setup(0);
    restart_posted();
    dbg_ended();
    write_file("SHOOT.RUN", "[shoot]\r\nsteps = keep\r\nhands_free = on\r\nsession = 0000000A\r\n");
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 1 */
    CHECK(host_usb_mode == DRV_USB_CHARGE && hf_active() && info_has("\nusb_auto=scenario\n"));
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_RESTART));
    CHECK(strstr(read_log(), "debug: the start after a restart over USB runs a scenario without hands") != 0);
    /* the scenario counts as a session: a reset in it gets MTP at the next start */
    host_rtc_ok = 1;
    host_rtc_sec = 7000;
    CHECK(!(bank_head(1)[DH_FLAGS] & DF_SESSION));
    run_usb(100);
    CHECK((bank_head(1)[DH_FLAGS] & DF_SESSION) && bank_head(1)[DH_CAUSE] == 7000);
    host_rtc_sec = 7030;
    run_usb(11000);
    CHECK(!hf_active() || bank_head(1)[DH_CAUSE] == 7030);
}

/* [debug] session_mtp: a reset in the middle of a session (no power-off's end) at most 120 s after a job: MTP for the
 * dialog, once; the same with the end of a power-off, too late, the clock unreadable or the key off: an ordinary start */
static void test_usbmtp_session(void)
{
    static const char ini[] = "[debug]\r\nenabled = on\r\nwrite = on\r\n";
    static const char off[] = "[debug]\r\nenabled = on\r\nwrite = on\r\nsession_mtp = off\r\n";
    u32 installs;

    memset(host_keep, 0, sizeof(host_keep));
    host_ui_state = -1;
    host_usb_choice = DRV_USB_MTP;
    host_rtc_ok = 1;
    host_rtc_sec = 5000;
    power_on(ini);                          /* bank 0 */
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_SESSION));
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK((bank_head(0)[DH_FLAGS] & DF_SESSION) && bank_head(0)[DH_CAUSE] == 5000);

    /* a crash: no dbg_ended; the camera restarts on its own and shows the dialog 40 s later */
    host_rtc_sec = 5040;
    host_usb_choice = DRV_USB_DIALOG;
    host_ok_presses = host_usb_hits = 0;
    installs = host_usb_installs;
    power_on(ini);                          /* bank 1 */
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_SESSION));
    CHECK(host_usb_installs == installs + 1 && host_usb_mode == DRV_USB_MTP && info_has("\nusb_auto=waiting\n"));
    run_usb(5000);
    CHECK(host_ok_presses == 1 && host_usb_choice == DRV_USB_MTP && host_usb_mode == 0);
    CHECK(strstr(read_log(), "debug: the start after a reset in a session over USB, its last job 40 s ago: MTP held") != 0);

    /* the same job, then the end of a power-off: an ordinary start */
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    dbg_ended();
    installs = host_usb_installs;
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 0 */
    run_usb(5000);
    CHECK(host_usb_installs == installs && host_usb_mode == 0 && info_has("\nusb_auto=none\n"));

    /* a crash 121 s after the last job: an ordinary start */
    host_rtc_sec = 6000;
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    host_rtc_sec = 6000 + DBG_SESSION_MTP_S + 1;
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 1 */
    run_usb(5000);
    CHECK(host_usb_installs == installs && host_usb_mode == 0);
    CHECK(strstr(read_log(), "121 s after its last job over USB (more than 120 s): an ordinary start") != 0);

    /* the clock unreadable at the job: no mark, an ordinary start */
    host_rtc_ok = 0;
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(!(bank_head(1)[DH_FLAGS] & DF_SESSION));
    host_rtc_ok = 1;
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);                          /* bank 0 */
    run_usb(5000);
    CHECK(host_usb_installs == installs && host_usb_mode == 0);

    /* session_mtp = off: no mark */
    power_on(off);                          /* bank 1 */
    CHECK(call(DBG_OP_CMD, DBG_SNAP, 0, 0, 0).code == 0x2001 && job_wait() == 0);
    CHECK(!(bank_head(1)[DH_FLAGS] & DF_SESSION));
    host_usb_choice = DRV_USB_DIALOG;
    power_on(off);                          /* bank 0 */
    run_usb(5000);
    CHECK(host_usb_installs == installs && host_usb_mode == 0);
}

/* [debug] restart_mtp = off: the restart asks for nothing (a test of the dialog by hand) */
static void test_usbmtp_off(void)
{
    static const char ini[] = "[debug]\r\nenabled = on\r\nwrite = on\r\nrestart_mtp = off\r\n";

    memset(host_keep, 0, sizeof(host_keep));
    host_ui_state = -1;
    host_usb_choice = DRV_USB_MTP;
    power_on(ini);
    CHECK(!(call(DBG_OP_CMD, DBG_HELLO, 0, 0, 0).p[3] & DBG_F_USB_MTP));
    restart_posted();
    CHECK(!(bank_head(0)[DH_FLAGS] & DF_RESTART));
    dbg_ended();
    host_usb_choice = DRV_USB_DIALOG;
    power_on(ini);
    CHECK(host_usb_installs == 0 && host_usb_mode == 0);
    CHECK(strstr(read_log(), "config: [debug] restart_mtp unknown") == 0);
}

int main(int argc, char **argv)
{
    const char *what = argc > 2 ? argv[2] : "ring";

    host_dir = argc > 1 ? argv[1] : ".";
    mem_init();
    if (!strcmp(what, "ring"))
        test_ring();
    else if (!strcmp(what, "memread"))
        test_memread();
    else if (!strcmp(what, "proto"))
        test_proto();
    else if (!strcmp(what, "write"))
        test_write();
    else if (!strcmp(what, "files"))
        test_files();
    else if (!strcmp(what, "nocard"))
        test_nocard();
    else if (!strcmp(what, "stuck"))
        test_stuck();
    else if (!strcmp(what, "usbmtp"))
        test_usbmtp();
    else if (!strcmp(what, "usbmtp_off"))
        test_usbmtp_off();
    else if (!strcmp(what, "usbmtp_scenario"))
        test_usbmtp_scenario();
    else if (!strcmp(what, "usbmtp_session"))
        test_usbmtp_session();
    else
        failed = 1;
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
