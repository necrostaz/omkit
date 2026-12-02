/* The memory probe (a debug build alone): is a window of RAM the firmware's code does not name free on the camera?
 *
 *   [debug]
 *   mem_probe = read          ; off (default), read - page hashes, sample - a sample written and checked
 *   mem_probe_lo = 0xa16a5000 ; the range, whole 4 KB pages inside a window the driver allows (drv_probe_window);
 *   mem_probe_hi = 0xa19e0000 ; default: that window whole. The cached view (0x6...) is taken as the uncached one
 *   mem_probe_pages = 16      ; pages a chunk (1..256), a chunk every 250 ms at most: 16 - 64 KB, ~11 ms past the
 *                             ; cache; W1 whole (827 pages) in ~13 s
 *
 * read: the first sweep takes each page's hash (FNV-1a of its words), each sweep after it compares and logs the pages
 * that changed (the first time a page changes, and how many changes in all). Nothing is written.
 * sample: the first sweep writes a value of each word's address (omk_memprobe.h mp_word) - first counting the pages that
 * still hold it from the run before (a restart keeps RAM, a power-off does not) - each sweep after it compares and logs
 * the pages not as written (the first bad word, the count); a bad page is not written again and not checked again.
 *
 * The sweeps run in the core loop (not in a power-off or a sleep), one chunk of pages every PASS_MS at most (the loop
 * runs more often while the test scenario presses keys: the camera's tasks get their time), past the cache: the
 * memory is never read or written through a cache, so no line of it is in any CPU's cache. Crumbs (drv_probe_crumb,
 * 4 words that outlive a reset): the magic, the mode and the sweep's number, the last whole sweep's digest (read) or the
 * bad pages (sample), the page being read or written - after a hang the next start logs them. Refused while core uses
 * the range ([core] w1 = on and the range inside W1). The risk of sample is the probe's point: if the firmware reads the
 * memory it writes, the firmware may fail - the probe is for a session that expects it. */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_memprobe.h"

#ifdef OMK_DEBUG

#define CRUMB_MAGIC 0x4250524du             /* "MRPB" */
#define MODE_READ 1
#define MODE_SAMPLE 2
#define LINE_RUNS 6                         /* page runs named in one line of the log */
#define QUIET_MS 60000                      /* a sweep with no change: its line at most this often */
#define DEFAULT_PAGES 16
#define PASS_MS 250                         /* a chunk at most this often: the core loop's own period */

static struct {
    u32 mode, lo, pages, per;               /* the range: lo (its address as a number, for the log and the sample's
                                               words), pages; pages a pass */
    u8 *base;                               /* the range's first byte */
    u32 *hash;                              /* read: each page's hash (the arena) */
    u32 at;                                 /* the next page of the sweep */
    u32 sweep;                              /* 0 - the first (hashes or the sample's writes) */
    u32 digest, dig;                        /* the last whole sweep's digest; the one being made */
    u32 changed, events;                    /* read: pages changed at least once, changes in all */
    u32 kept;                               /* sample: pages that held the run before's sample at the first sweep */
    u32 bad;                                /* sample: pages not as written */
    u32 runs, run_lo, run_hi, newp;         /* this sweep's new pages: runs listed, the run being made, new pages */
    char line[160];
    u32 len;
    u32 quiet_ms, start_ms, next_ms;
    u32 mark[MP_PAGES_MAX / 32];            /* a page changed (read) or bad (sample) */
} mp;

static volatile u32 *crumb(void)
{
    return drv_probe_crumb();
}

static const char *mode_name(u32 m)
{
    return m == MODE_READ ? "read" : m == MODE_SAMPLE ? "sample" : "?";
}

static void crumbs_before(void)
{
    volatile u32 *c = crumb();

    if (c[0] != CRUMB_MAGIC) {
        log_printf(OMK_LOG_INFO, "mem probe: no crumbs of the run before (no probe then, or the memory not kept)");
        return;
    }
    log_printf(OMK_LOG_INFO, "mem probe: crumbs of the run before: %s, sweep %u, %s %08x, last page %08x",
               mode_name(c[1] >> 28), c[1] & 0x0fffffff, c[1] >> 28 == MODE_SAMPLE ? "bad pages" : "digest", c[2], c[3]);
}

static void line_flush(const char *what)
{
    if (!mp.runs)
        return;
    log_printf(OMK_LOG_WARN, "mem probe: sweep %u at %u ms: %s %s", mp.sweep, omk_ms() - mp.start_ms, what, mp.line);
    mp.runs = 0;
    mp.len = 0;
    mp.line[0] = 0;
}

static void put_hex(u32 v)
{
    u32 i;

    for (i = 0; i < 8 && mp.len + 1 < sizeof(mp.line); i++)
        mp.line[mp.len++] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    mp.line[mp.len] = 0;
}

static void put_ch(char c)
{
    if (mp.len + 1 < sizeof(mp.line)) {
        mp.line[mp.len++] = c;
        mp.line[mp.len] = 0;
    }
}

/* The run of new pages ends: into the line (a full line logged) */
static void run_end(const char *what)
{
    if (!mp.run_hi)
        return;
    if (mp.runs)
        put_ch(' ');
    put_hex(mp.run_lo);
    put_ch('.');
    put_ch('.');
    put_hex(mp.run_hi - 1);
    mp.run_hi = 0;
    if (++mp.runs == LINE_RUNS)
        line_flush(what);
}

static void page_new(u32 addr, const char *what)
{
    mp.newp++;
    if (mp.run_hi == addr) {
        mp.run_hi = addr + MP_PAGE;
        return;
    }
    run_end(what);
    mp.run_lo = addr;
    mp.run_hi = addr + MP_PAGE;
}

/* The driver's window that holds [lo, hi) as whole pages: 1, *wb its first byte, *wlo its address as a number */
static int window(u32 lo, u32 hi, u8 **wb, u32 *wlo)
{
    u8 *b, *e;
    u32 i, a;

    for (i = 0; drv_probe_window(i, &b, &e); i++) {
        a = (u32)(uptr)b;
        if (mp_range_ok(lo, hi, a, a + (u32)(e - b))) {
            *wb = b;
            *wlo = a;
            return 1;
        }
    }
    return 0;
}

void mem_probe_setup(void)
{
    const char *m = cfg_str("debug", "mem_probe", "off");
    u32 wlo = 0, whi = 0, lo, hi, n;
    u8 *wb = 0, *we = 0;
    int per;

    crumbs_before();
    mem_set(&mp, 0, sizeof(mp));
    if (str_ieq(m, "read"))
        mp.mode = MODE_READ;
    else if (str_ieq(m, "sample"))
        mp.mode = MODE_SAMPLE;
    else if (!str_ieq(m, "off"))
        log_printf(OMK_LOG_WARN, "config: [debug] mem_probe = %s unknown (off, read, sample): off", m);
    if (!mp.mode)
        return;
    if (drv_probe_window(0, &wb, &we)) {
        wlo = (u32)(uptr)wb;                /* (the camera's addresses are 32 bits) */
        whi = wlo + (u32)(we - wb);
    }
    lo = (u32)cfg_int("debug", "mem_probe_lo", (int)wlo);
    hi = (u32)cfg_int("debug", "mem_probe_hi", (int)whi);
    if (!window(lo, hi, &wb, &wlo) && lo >= 0x60000000u && hi <= 0x70000000u) {
        lo += 0x40000000u;                  /* the cached view given: the same memory past the cache */
        hi += 0x40000000u;
    }
    if (!window(lo, hi, &wb, &wlo)) {
        log_printf(OMK_LOG_WARN, "mem probe: %08x..%08x is not whole pages inside a window the driver allows (at most "
                   "%u pages): no probe", lo, hi, MP_PAGES_MAX);
        mp.mode = 0;
        return;
    }
    if (mem_w1_state() != MEM_W1_OFF) {
        void *b;
        u32 sz;

        if (drv_mem_w1(&b, &sz) && lo < (u32)(uptr)b + sz && hi > (u32)(uptr)b) {
            log_printf(OMK_LOG_WARN, "mem probe: %08x..%08x is core's W1 ([core] w1 = on): no probe", lo, hi);
            mp.mode = 0;
            return;
        }
    }
    per = cfg_int("debug", "mem_probe_pages", DEFAULT_PAGES);
    mp.per = per < 1 ? 1 : per > 256 ? 256 : (u32)per;
    mp.lo = lo;
    mp.base = wb + (lo - wlo);
    mp.pages = (hi - lo) / MP_PAGE;
    if (mp.mode == MODE_READ) {
        mp.hash = mem_alloc(4 * mp.pages);
        if (!mp.hash) {
            log_printf(OMK_LOG_WARN, "mem probe: no memory for %u hashes: no probe", mp.pages);
            mp.mode = 0;
            return;
        }
    }
    mp.start_ms = mp.quiet_ms = omk_ms();
    n = mp.pages * MP_PAGE;
    crumb()[0] = 0;                         /* this run's from here: the magic last */
    crumb()[1] = mp.mode << 28;
    crumb()[2] = 0;
    crumb()[3] = lo;
    crumb()[0] = CRUMB_MAGIC;
    log_printf(OMK_LOG_WARN, "mem probe: %s %08x..%08x (%u pages, %u bytes), %u pages every %u ms%s",
               mode_name(mp.mode), lo, lo + n, mp.pages, n, mp.per, PASS_MS,
               mp.mode == MODE_SAMPLE ? ": the sample is written there (a test)" : ": nothing written");
}

static void sweep_end(void)
{
    const char *what = mp.mode == MODE_READ ? "changed for the first time" : "not as written";
    u32 now = omk_ms();

    run_end(what);
    line_flush(what);
    if (!mp.sweep) {
        if (mp.mode == MODE_READ)
            log_printf(OMK_LOG_INFO, "mem probe: sweep 0 at %u ms: %u page hashes taken, digest %08x", now - mp.start_ms,
                       mp.pages, mp.dig);
        else
            log_printf(OMK_LOG_INFO, "mem probe: sweep 0 at %u ms: the sample written, %u of %u pages held it from the "
                       "run before", now - mp.start_ms, mp.kept, mp.pages);
        mp.quiet_ms = now;
    } else if (mp.newp || now - mp.quiet_ms >= QUIET_MS) {
        if (mp.mode == MODE_READ)
            log_printf(mp.newp ? OMK_LOG_WARN : OMK_LOG_INFO, "mem probe: sweep %u at %u ms: %u pages new, %u of %u "
                       "pages changed so far (%u changes), digest %08x", mp.sweep, now - mp.start_ms, mp.newp,
                       mp.changed, mp.pages, mp.events, mp.dig);
        else
            log_printf(mp.newp ? OMK_LOG_WARN : OMK_LOG_INFO, "mem probe: sweep %u at %u ms: %u pages new, %u of %u "
                       "pages not as written so far", mp.sweep, now - mp.start_ms, mp.newp, mp.bad, mp.pages);
        mp.quiet_ms = now;
    }
    mp.digest = mp.dig;
    mp.dig = 0;
    mp.newp = 0;
    mp.at = 0;
    mp.sweep++;
    crumb()[1] = mp.mode << 28 | (mp.sweep & 0x0fffffff);
    crumb()[2] = mp.mode == MODE_READ ? mp.digest : mp.bad;
}

void mem_probe_service(u32 now)
{
    const char *what = mp.mode == MODE_READ ? "changed for the first time" : "not as written";
    u32 k, addr, h, first = 0, got = 0, n;
    volatile u32 *p;

    if (!mp.mode || (int)(now - mp.next_ms) < 0)
        return;
    mp.next_ms = now + PASS_MS;
    for (k = 0; k < mp.per && mp.at < mp.pages; k++, mp.at++) {
        addr = mp.lo + mp.at * MP_PAGE;
        p = (volatile u32 *)(mp.base + mp.at * MP_PAGE);
        crumb()[3] = addr;
        if (mp.mode == MODE_READ) {
            h = mp_hash(p, MP_WORDS);
            mp.dig = (mp.dig ^ h) * 0x01000193u;
            if (mp.sweep && h != mp.hash[mp.at]) {
                mp.events++;
                if (!(mp.mark[mp.at >> 5] >> (mp.at & 31) & 1)) {
                    mp.mark[mp.at >> 5] |= 1u << (mp.at & 31);
                    mp.changed++;
                    page_new(addr, what);
                }
            }
            mp.hash[mp.at] = h;
        } else if (!mp.sweep) {
            mp.kept += !mp_bad(p, MP_WORDS, addr, &first, &got);
            mp_fill(p, MP_WORDS, addr);
        } else if (!(mp.mark[mp.at >> 5] >> (mp.at & 31) & 1)) {
            n = mp_bad(p, MP_WORDS, addr, &first, &got);
            if (n) {
                mp.mark[mp.at >> 5] |= 1u << (mp.at & 31);
                mp.bad++;
                log_printf(OMK_LOG_WARN, "mem probe: page %08x: %u words not as written, the first at %08x: %08x, not "
                           "%08x", addr, n, addr + 4 * first, got, mp_word(addr + 4 * first));
                page_new(addr, what);
            }
        }
    }
    if (mp.at == mp.pages)
        sweep_end();
}

#endif
