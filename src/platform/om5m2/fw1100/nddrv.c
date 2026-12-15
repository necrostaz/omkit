/* Live ND beyond ND16 (API 22, core/nd.c) for OM-5 Mark II 1.1: ND32 (5 EV) and ND64 (6 EV), as the OM-1 has them.
 *
 * The firmware knows both already: the ND number setting 1710 MODE_DIGITAL_ND_NUMBER has 7 values in its list (ND2..ND128,
 * table B of the backup), the menu's popup record (GUI overlay, 0x611f0fa8) lists 7 items with their strings (3722 ND32,
 * 4660 ND64), the CP button has a show cell for every step (2213..2218 MODE_CP_DISP_DIGITAL_ND_NUMBER_1..6_ONOFF) and its
 * mode list 2228 MODE_CP_ORIGINALLY a value for each (ND2..ND64 = 3..8). What keeps the OM-5 II at ND16 (E148 1.100,
 * static analysis and the emulator):
 *  - the settings' range records (hash table 0x620dc288; {u16 id, u16 flags, u32 the allowed values, u32 0, u16 their
 *    size in bytes, u16 a value's size}) allow 1..4 for 1710 (0x6051485c -> bytes 0x6050d499) and 1..6, 14..17 for 2228
 *    (0x60515694 -> u16 0x6050da8e): the popup shows as many rows as the record has values (0x602d1cee, 0x602e1889), the
 *    CP mode cycle takes only allowed values. Here the records point at our lists: 1710 1..max, 2228 with 7 (ND32) and
 *    8 (ND64). Main data, the protected range: written past the cache, CPU 0's cache then pushed out by reading;
 *  - the CP Button Settings screen (0x16f) lists the show cells of ND2..ND16 only: its entry in the GUI's screen table
 *    (0x611943a4 {u32 screen, u32 the list, u32 its count}; the list u16 2211..2216, 2224..2227 at 0x61193dc0) points at
 *    ours, with 2217 (ND32) and 2218 (ND64) after 2216. GUI overlay data (section 6/7): the firmware unpacks it again
 *    after a sleep or a change of language, so the service puts ours back while the entry is stock;
 *  - the exposure module's step selector 0x6023c84d (after the provider callback (0xa26ffa0c) filled the ND settings: +28
 *    on, +29 the number) turns the number 1..4 into steps of the EV step (85/128/256 -> 3/2/1 a stop) at (84,sp) and
 *    logs 2319 and gives 0 for any other: drv_tramp_nd (thunks.s) at 0x6023c858 gives 5 and 6 too. The Tv tables and the
 *    composition (frames = 1 << number, 0x6023ca85) take them as they are;
 *  - but the camera fails at the end of a shot of more than 16 frames when they are longer than 1/8 s (on the camera:
 *    ND32 4 s works, 5 s fails; ND64 8 s works, 10 s fails; ND16 60 s, 3.75 s frames, works; noise reduction off changes
 *    nothing). The OM-3 1.1 (E147), which has ND64, has the same conversions and Tv tables; it differs in the image
 *    engine (6 DIGITAL_ND_9BIT_BAYER buffers to our 3) and in the frame_max table 0x6023c982 (30 per second of the total,
 *    up to 960 to our 240; at ND32 5 s both give 151, so not the cause). The camera's own merge holds every frame's
 *    buffer to the end and loses the frames past 16 (below); OMKit's merge (drv_nd_merge) keeps them all. Without it the
 *    frames are held at 1/8 s at the longest above ND16. The exposure's own limit: rule 26 (Live ND on) of the Tv limit
 *    table 0x6058aa88 calls 0x6023bcc4, the slowest frame by number (ND2 32 s, ND4 16 s, ND8 8 s, any other 4 s; the
 *    OM-3 has ND32 2 s, ND64 1 s): there drv_tramp_nd_slow gives 5 and 6 the OM-3's while OMKit's merge is in
 *    (drv_nd_long: 60 s in all, as ND16), else 1/8 s, so the program stops the aperture (A) or the shutter at ND32 4 s,
 *    ND64 8 s, as at ND16 60 s. While the merge is in it also keeps their frames at 1/32 s or longer (the rule's +14
 *    has 1/64 s: ND32 1 s, ND64 2 s at the shortest; on the camera frames of 1/32 s work and of 1/64 s stop it - the
 *    likely reason, not measured: they come in faster than the merge gives their buffers back). Besides, drv_tramp_nd_total / drv_tramp_nd_frame in the
 *    lookups of frame -> total 0x6023c899 and total -> frame 0x6023c902 (the shutter speed shown, 0x614ba17d; call 131367) keep the 1/8 s limit
 *    while it holds. ND2..ND16 unchanged.
 * The camera's settings never hold a value of ours (without OMKit the popup would have an empty row and the selector give
 * no ND, log 2319): they hold ND16, 1710 = 4 and 2228 = 6, and the choice beside each (SH_NUMBER, SH_CP) says when ND32 or
 * ND64 is meant (ndvirt.h). The UI sees ours through the UI settings object's hooks, which the profiles and the film look
 * share (drv_nd_ui_read, drv_nd_ui_write), the shot through its one read of the number (drv_tramp_nd_number), the merge
 * through nd_number; core/nd.c keeps the choice in LIVEND's store. One choice for the camera: a custom mode C1..C4 saved
 * with ND32 holds ND16 and is ND32 again while the choice is on. Used on the camera (0.4.0 test release): the menus, the CP button, the
 * exposure. Not tried there yet: many 64-frame compositions (this camera has 3 DIGITAL_ND_9BIT_BAYER buffers, the OM-1 6),
 * the live view simulation (1711); the pictures below (emulator only) */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "ndvirt.h"

#define UNCACHED DRV_UNCACHED
#define REC_ND 0x6051485cu                  /* 1710's range record */
#define REC_CP 0x60515694u                  /* 2228's */
#define REC_VALUES 4                        /* u32: the allowed values */
#define REC_SIZE 12                         /* u16: their size in bytes */
#define REC_ELEM 14                         /* u16: a value's size */
#define STOCK_ND_VALUES 0x6050d499u
#define STOCK_CP_VALUES 0x6050da8eu
#define ID_ND DRV_ND_ID_NUMBER
#define ID_CP DRV_ND_ID_CP
#define CP_ENTRY 0x611943a4u                /* the CP Button Settings screen's entry: screen, list, count */
#define CP_SCREEN 0x16f
#define CP_STOCK_LIST 0x61193dc0u
#define CP_STOCK_N 10
#define SEL_SITE 0x6023c858u                /* cmp 3,d0; beq 0x6023c869; cmp 4,d0 */
#define SLOW_SITE 0x6023bcc4u               /* Live ND's slowest frame: movbu (29,a0),d0; cmp 1,d0 */
#define TOTAL_SITE 0x6023c8c4u             /* frame -> total's lookup: mov (16,sp),a0; extbu d1; add d1,d1; movhu */
#define FRAME_SITE 0x6023c944u              /* total -> frame's, the same */
#define NUMBER_SITE 0x6023dd27u             /* the exposure's ND number: mov 7761,d0; mov 0,a0; clr d1; call 0x6005faa9 */
#define ND_STOCK_MAX 4
#define ND_MAX 6                            /* ND64; drv_tramp_nd takes 5..6 */

extern void drv_tramp_nd(void);
extern void drv_tramp_nd_slow(void);
extern void drv_tramp_nd_total(void);
extern void drv_tramp_nd_frame(void);
extern void drv_tramp_nd_number(void);

/* 1710's values 1..6 (bytes), 2228's (u16) with ND32 and ND64, the CP Button Settings list with their cells. Constants of
 * the core image: the settings server and the GUI only read them */
static const u8 nd_values[ND_MAX] = {1, 2, 3, 4, 5, 6};
static const u16 cp_values[2][12] = {{1, 2, 3, 4, 5, 6, 7, 14, 15, 16, 17}, {1, 2, 3, 4, 5, 6, 7, 8, 14, 15, 16, 17}};
#define CP_STOCK_VALUES 10
static const u16 cp_list[2][12] = {{2211, 2212, 2213, 2214, 2215, 2216, 2217, 2224, 2225, 2226, 2227},
                                   {2211, 2212, 2213, 2214, 2215, 2216, 2217, 2218, 2224, 2225, 2226, 2227}};
static const u16 cp_stock[CP_STOCK_N] = {2211, 2212, 2213, 2214, 2215, 2216, 2224, 2225, 2226, 2227};
static const u16 cp_stock_values[CP_STOCK_VALUES] = {1, 2, 3, 4, 5, 6, 14, 15, 16, 17};

/* Shared words, used only through the uncached alias (shared_word; the trampolines read them by address), in 64 bytes of
 * their own cache lines: the exposure module and the allocation's record run on any CPU.
 * SH_LONG (thunks.s, ND32's and ND64's slowest and fastest frame and the shutter speed's lookups): 0 - frames of 1/8 s at
 * most (4 s and 8 s in all), 1 - 2 s and 1 s (60 s in all, as ND16), only while our merge is in. SH_NDP (debug build): the
 * merge's state (ndp) for drv_ndp_alloc. SH_NUMBER, SH_CP: the choice of ND32 or ND64 beside 1710 (5, 6) and 2228 (7, 8),
 * 0 none (ndvirt.h); written by the UI's write hook, read by its read hook, the exposure (drv_tramp_nd_number) and the
 * merge. SH_MAX: max for the UI's write hook, which may run on any CPU (another CPU's cache may still hold max's line
 * as it was before the install). thunks.s reads words 0 and 2 by address: new words go after the last */
u32 drv_nd_long[16] __attribute__((aligned(64), section(".data.cpu_shared")));
enum { SH_LONG, SH_NDP, SH_NUMBER, SH_CP, SH_MAX };

static volatile u32 *shared_word(u32 i)
{
    return (volatile u32 *)((u32)&drv_nd_long[i] + UNCACHED);
}

static u32 max;                             /* 5 or 6 once installed; 0 */
#ifdef OMK_DEBUG
static u32 puts;                            /* the CP entry put back (the debug line of core/nd.c) */
#endif

static volatile u8 *mem8(u32 a)
{
    return (volatile u8 *)(a + UNCACHED);
}

static volatile u16 *mem16(u32 a)
{
    return (volatile u16 *)(a + UNCACHED);
}

static volatile u32 *mem32(u32 a)
{
    return (volatile u32 *)(a + UNCACHED);
}

/* The record of `id` as the stock firmware has it: its values at `values`, n of them of `elem` bytes */
static int rec_stock(u32 rec, u32 id, u32 values, u32 n, u32 elem)
{
    return *mem16(rec) == id && *mem32(rec + REC_VALUES) == values && *mem16(rec + REC_SIZE) == n * elem &&
           *mem16(rec + REC_ELEM) == elem;
}

/* The pointer first, the size second: a reader never sees more values than the list it points at holds (ours is the
 * longer one). Past the cache; the record's line is pushed out of CPU 0's cache afterwards (rec_cached) */
static void rec_put(u32 rec, const void *values, u32 n, u32 elem)
{
    *mem32(rec + REC_VALUES) = (u32)values;
    *mem16(rec + REC_SIZE) = n * elem;
}

/* The record as a cached read (the firmware's) sees it */
static int rec_cached(u32 rec, const void *values, u32 n, u32 elem)
{
    return *(volatile const u32 *)(rec + REC_VALUES) == (u32)values &&
           *(volatile const u16 *)(rec + REC_SIZE) == n * elem;
}

static int cp_entry_stock(void)
{
    volatile const u32 *e = (volatile const u32 *)CP_ENTRY;
    volatile const u16 *l = (volatile const u16 *)CP_STOCK_LIST;
    u32 i;

    if (e[0] != CP_SCREEN || e[1] != CP_STOCK_LIST || e[2] != CP_STOCK_N)
        return 0;
    for (i = 0; i < CP_STOCK_N; i++)
        if (l[i] != cp_stock[i])
            return 0;
    return 1;
}

/* GUI task data, CPU 0 (the core task's CPU): an ordinary write */
static void cp_entry_put(void)
{
    volatile u32 *e = (volatile u32 *)CP_ENTRY;

    e[1] = (u32)cp_list[max - 5];           /* the list first, the count last: never a long count over the stock list */
    e[2] = CP_STOCK_N + max - ND_STOCK_MAX;
}

/* The UI settings object's hooks (pictprof.c, drv_ui_read_fix and drv_ui_write_fix: shared with the profiles and the film
 * look) give us 1710 and 2228 alone. The UI reads and writes both only there (traced in the emulator: the ND Number popup,
 * the CP button, the shooting screen; the Super Control Panel does not show the step); the settings server reads them
 * itself for the old value of a write. A write of ND16 over ND16 (ND16 -> ND32) is stored and announced as any other: the
 * write method and the server do not compare the values (code, emulator) */
u32 drv_nd_ui_read(u32 id, u32 stored)
{
    return id == ID_ND ? ndv_read(stored, NDV_NUMBER, *shared_word(SH_NUMBER)) :
                         ndv_read(stored, NDV_CP, *shared_word(SH_CP));
}

u32 drv_nd_ui_write(u32 id, u32 value)
{
    u32 cp = id != ID_ND, m = *shared_word(SH_MAX), choice, r;

    if (!m)
        return value;
    r = ndv_write(value, cp ? NDV_CP : NDV_NUMBER, m - ND_STOCK_MAX, &choice);
    *shared_word(cp ? SH_CP : SH_NUMBER) = choice;
    return r;
}

/* The ND number in use: the setting's, ND32 and ND64 by the choice beside it */
static u32 nd_number(void)
{
    return drv_nd_ui_read(ID_ND, drv_setting_read(ID_ND));
}

u32 drv_nd_choice(void)
{
    return *shared_word(SH_NUMBER) | *shared_word(SH_CP) << 8;
}

/* LIVEND 1.0 (test builds) stored 5 and 6, 7 and 8 themselves: ND16 stored in their place, the choice ours. The settings
 * server's own write (CPU 0, as its getter); the values in the custom modes C1..C4 stay. Bit 0 the number, bit 1 the CP
 * mode */
u32 drv_nd_adopt(void)
{
    u32 r = 0, v;

    if (!max)
        return 0;
    v = drv_setting_read(ID_ND);
    if (ndv_valid(v, NDV_NUMBER, ND_MAX - ND_STOCK_MAX)) {
        drv_setting_write(ID_ND, drv_nd_ui_write(ID_ND, v > max ? ND_STOCK_MAX : v));
        r |= 1;
    }
    v = drv_setting_read(ID_CP);
    if (ndv_valid(v, NDV_CP, ND_MAX - ND_STOCK_MAX)) {
        drv_setting_write(ID_CP, drv_nd_ui_write(ID_CP, v > max + NDV_CP - ND_STOCK_MAX ? NDV_CP : v));
        r |= 2;
    }
    return r;
}

int drv_nd_supported(void)
{
    return ND_MAX;
}

/* A jump at site, as drv_code_jump; the log says which site failed and why */
static int nd_jump(u32 site, const u8 *before, void (*to)(void))
{
    int rc = drv_code_jump(site, before, (void *)to);

    if (rc)
        log_printf(OMK_LOG_WARN, "live nd: no jump at %08x: %s", site,
                   rc == 1 ? "its bytes are not the stock ones" : "the jump would cross a cache line");
    return rc;
}

static int nd_unexpected(const char *what)
{
    log_printf(OMK_LOG_WARN, "live nd: %s not as the stock firmware has it: nothing changed", what);
    return 1;
}

/* Everything checked first, nothing changed unless all of it is stock (the log says which check failed). 0, or 1 -
 * unexpected values (the firmware or another patch), 2 - the jump or the UI hooks could not go in, -1 bad max. choice: as
 * drv_nd_choice gave it in an earlier run */
int drv_nd_install(u32 m, u32 choice)
{
    static const u8 before[5] = {0xa0, 0x03, 0xc8, 0x0f, 0xa0};
    static const u8 lookup[5] = {0x5c, 0x10, 0x15, 0xe5, 0xf4};
    static const u8 slow[5] = {0xf8, 0x40, 0x1d, 0xa0, 0x01};
    static const u8 number[5] = {0x2c, 0x51, 0x1e, 0x90, 0x00};
    volatile const u8 *v = mem8(STOCK_ND_VALUES);
    volatile const u16 *c = mem16(STOCK_CP_VALUES);
    u32 i;
    int rc;

    if (max)
        return 0;
    if (m <= ND_STOCK_MAX || m > ND_MAX)
        return -1;
    if (!rec_stock(REC_ND, ID_ND, STOCK_ND_VALUES, ND_STOCK_MAX, 1))
        return nd_unexpected("the range record of 1710 (0x6051485c)");
    if (!rec_stock(REC_CP, ID_CP, STOCK_CP_VALUES, CP_STOCK_VALUES, 2))
        return nd_unexpected("the range record of 2228 (0x60515694)");
    for (i = 0; i < ND_STOCK_MAX; i++)
        if (v[i] != i + 1)
            return nd_unexpected("the values of 1710 (0x6050d499)");
    for (i = 0; i < CP_STOCK_VALUES; i++)
        if (c[i] != cp_stock_values[i])
            return nd_unexpected("the values of 2228 (0x6050da8e)");
    /* the frame limit first: alone it changes nothing (it acts on more than 4 EV of steps, which only the selector gives) */
    rc = nd_jump(SLOW_SITE, slow, drv_tramp_nd_slow);
    if (!rc)
        rc = nd_jump(TOTAL_SITE, lookup, drv_tramp_nd_total);
    if (!rc)
        rc = nd_jump(FRAME_SITE, lookup, drv_tramp_nd_frame);
    if (!rc)
        rc = nd_jump(SEL_SITE, before, drv_tramp_nd);
    if (!rc)
        rc = nd_jump(NUMBER_SITE, number, drv_tramp_nd_number);
    if (rc)
        return rc == 1 ? 1 : 2;
    /* the UI's hooks before the UI may choose a step of ours: none may reach the camera's settings */
    rc = drv_ui_share();
    if (rc) {
        log_printf(OMK_LOG_WARN, "live nd: no hooks of the UI settings (%d)", rc);
        return 2;
    }
    max = m;
    *shared_word(SH_MAX) = m;               /* before the range records: the UI's write hook sees it on any CPU */
    *shared_word(SH_NUMBER) = ndv_valid(choice & 0xff, NDV_NUMBER, m - ND_STOCK_MAX);
    *shared_word(SH_CP) = ndv_valid(choice >> 8 & 0xff, NDV_CP, m - ND_STOCK_MAX);
    rec_put(REC_ND, nd_values, m, 1);
    rec_put(REC_CP, cp_values[m - 5], CP_STOCK_VALUES + m - ND_STOCK_MAX, 2);
    drv_dcache_evict();                     /* CPU 0's cached view of both records (never dirty: the protected range) */
    if (!rec_cached(REC_ND, nd_values, m, 1) ||
        !rec_cached(REC_CP, cp_values[m - 5], CP_STOCK_VALUES + m - ND_STOCK_MAX, 2))
        log_printf(OMK_LOG_WARN, "live nd: the cached view of the range records is still old");
    if (cp_entry_stock())
        cp_entry_put();
    log_printf(OMK_LOG_INFO, "live nd: up to ND%u", 1u << m);
    return 0;
}

/* The pictures of ND32 and ND64. The firmware's picture table (as in pictprof.c: u32 object pointers, unused numbers at one
 * stub) has numbers for both but the stub there: the CP button's strip (80x60; lists 0x611b30c8 and 0x611b35c0: 9044..9047
 * ND2..ND16, 9048 ND32, 11396 ND64) and the shooting screen's sign (56x28; 8286..8289 ND2..ND16, list 0x61071ca4 with 8290
 * and 11005 after them; list 0x610eaacc with picture 1, the stub, for ND32 and ND64). The camera has no picture of a 3,
 * a 6 next to a 4 or of ND with two wide digits: ours are put together here, at run time, from the camera's own pictures
 * (nothing of the firmware's is in OMKit): "ND" and the 6 of ND16, the 4 of ND4, the 2 of ND2, a 3 made from the 8 of ND8
 * without the left halves of its loops. Only their sign pixels (palette 10, 11, 12) are taken; the outline around them
 * drawn again as the camera's is: 7 within a distance of sqrt 5 (strip), 7 next to the sign and 9 within 2 (sign) */
#define IMG_RECORD0 0xa3091004u             /* -> the table */
#define IMG_TABLE 0xa3435cccu
#define IMG_STUB 0xa3435cb8u
#define IMG_TYPE 14
#define BITMAP_0B 0x0b
#define INK_LO 10                           /* the sign: 10 face, 11 and 12 its edges */
#define INK_HI 12
#define PIC_MAX (80 * 60)
#define LV_LIST 0x610eaaccu                 /* {u32 0xffff, 7, 7, picture} a choice, ND2.. */
#define LV_CHOICE 16
#define LV_STOCK_PIC 1                      /* ND32's and ND64's there: the stub */
#define PICS 4

typedef struct {
    u16 pic;                                /* the source; 0 - clear the rectangle */
    u8 sx0, sy0, sx1, sy1;                  /* its rectangle (the canvas's for a clear) */
    u8 dx, dy;
} pic_op;

typedef struct {
    u16 number, w, h;
    u8 sign;                                /* 1 - the shooting screen's outline */
    u8 nops;
    const pic_op *ops;
} pic_def;

static const pic_op strip64[] = {{9047, 0, 0, 79, 29, 0, 0}, {9047, 40, 31, 50, 52, 29, 31}, {9045, 35, 31, 46, 52, 43, 31}};
static const pic_op strip32[] = {{9047, 0, 0, 79, 29, 0, 0}, {9046, 36, 31, 46, 52, 30, 31}, {9044, 35, 31, 44, 52, 44, 31},
                                 {0, 30, 37, 33, 39, 0, 0},  {0, 30, 40, 32, 42, 0, 0},     {0, 30, 43, 34, 43, 0, 0},
                                 {0, 30, 44, 33, 46, 0, 0}};
static const pic_op sign64[] = {{8289, 2, 0, 30, 27, 0, 0}, {8289, 43, 0, 53, 27, 30, 0}, {8287, 42, 0, 52, 27, 43, 0}};
static const pic_op sign32[] = {{8289, 0, 0, 30, 27, 0, 0}, {8288, 43, 0, 52, 27, 32, 0}, {8286, 44, 0, 53, 27, 44, 0},
                                {0, 32, 8, 36, 10, 0, 0},   {0, 32, 11, 35, 11, 0, 0},   {0, 32, 12, 34, 14, 0, 0},
                                {0, 32, 15, 36, 18, 0, 0}};
/* ND32's first: with max 5 only those */
static const pic_def pic_defs[PICS] = {{9048, 80, 60, 0, 7, strip32}, {8290, 56, 28, 1, 7, sign32},
                                       {11396, 80, 60, 0, 3, strip64}, {11005, 56, 28, 1, 3, sign64}};

static u32 pic_obj[PICS];                   /* our objects (arena); 0 - not built */
static u8 pics_state;                       /* 0 not tried yet, 1 built, 2 given up */

static u32 rd32(u32 a)
{
    volatile const u8 *p = (volatile const u8 *)a;

    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static void wr32(volatile u8 *p, u32 v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static int table_ok(void)
{
    return *(volatile const u32 *)IMG_RECORD0 == IMG_TABLE;
}

/* The sign pixels of picture `number`, w x h, BITMAP 0x0B (12-bit codes {palette index, repeat - 1}, five to a 64-bit word,
 * none across a row), into px (others 0). 0, or -1 not the picture expected */
static int pic_decode(u32 number, u32 w, u32 h, u8 *px)
{
    u32 o = ((volatile const u32 *)IMG_TABLE)[number], data, size, hdr, x = 0, y = 0, i, k, lo, hi, bit, code, c, run;

    if (!o || o == IMG_STUB || (rd32(o) & 0xffff) != IMG_TYPE || rd32(o) >> 16 != w || (rd32(o + 4) & 0xffff) != h)
        return -1;
    size = rd32(o + 12);
    data = rd32(o + 16);
    hdr = rd32(data);
    if (hdr >> 24 != BITMAP_0B || (hdr & 0xfff) != h - 1 || ((hdr >> 12) & 0xfff) != w - 1 || size > 4 + 8 * w * h)
        return -1;
    mem_set(px, 0, w * h);
    for (i = 4; i + 8 <= size && y < h; i += 8) {
        lo = rd32(data + i);
        hi = rd32(data + i + 4);
        for (k = 0; k < 5 && y < h; k++) {
            bit = 12 * k;
            code = (bit < 32 ? lo >> bit | (bit > 20 ? hi << (32 - bit) : 0) : hi >> (bit - 32)) & 0xfff;
            c = code >> 4;
            run = (code & 15) + 1;
            if (x + run > w)
                return -1;
            if (c >= INK_LO && c <= INK_HI)
                mem_set(px + y * w + x, c, run);
            x += run;
            if (x == w) {
                x = 0;
                y++;
            }
        }
    }
    return 0;
}

/* The outline around the sign of cv (w x h) */
static void pic_outline(u8 *cv, u32 w, u32 h, u32 sign)
{
    int x, y, dx, dy, d, best;

    for (y = 0; y < (int)h; y++)
        for (x = 0; x < (int)w; x++) {
            if (cv[y * w + x] >= INK_LO)
                continue;
            best = 99;
            for (dy = -2; dy <= 2; dy++)
                for (dx = -2; dx <= 2; dx++) {
                    if (y + dy < 0 || y + dy >= (int)h || x + dx < 0 || x + dx >= (int)w || cv[(y + dy) * w + x + dx] < INK_LO)
                        continue;
                    d = dx * dx + dy * dy;
                    if (d < best)
                        best = d;
                }
            cv[y * w + x] = sign ? (best == 1 ? 7 : best <= 4 ? 9 : 0) : best <= 5 ? 7 : 0;
        }
}

/* The codes of cv (out 0: count them only) */
static u32 pic_encode(const u8 *cv, u32 w, u32 h, volatile u8 *out)
{
    u32 x, y, n = 0, run, code, bit, lo = 0, hi = 0;

    for (y = 0; y < h; y++)
        for (x = 0; x < w; x += run) {
            for (run = 1; x + run < w && run < 16 && cv[y * w + x + run] == cv[y * w + x]; run++)
                ;
            if (out) {
                code = (u32)cv[y * w + x] << 4 | (run - 1);
                bit = 12 * (n % 5);
                if (bit < 32) {
                    lo |= code << bit;
                    if (bit > 20)
                        hi |= code >> (32 - bit);
                } else {
                    hi |= code << (bit - 32);
                }
                if (n % 5 == 4) {
                    wr32(out + 4 + n / 5 * 8, lo);
                    wr32(out + 8 + n / 5 * 8, hi);
                    lo = hi = 0;
                }
            }
            n++;
        }
    if (out && n % 5) {
        wr32(out + 4 + n / 5 * 8, lo);
        wr32(out + 8 + n / 5 * 8, hi);
    }
    return n;
}

/* Picture d put together in cv (src: work space); its object, 0 if a source is not as expected or no memory */
static u32 pic_build(const pic_def *d, u8 *cv, u8 *src)
{
    const pic_op *op;
    u32 i, x, y, size;
    volatile u8 *obj;

    mem_set(cv, 0, d->w * d->h);
    for (i = 0; i < d->nops; i++) {
        op = &d->ops[i];
        if (op->pic && pic_decode(op->pic, d->w, d->h, src))
            return 0;
        for (y = op->sy0; y <= op->sy1; y++)
            for (x = op->sx0; x <= op->sx1; x++)
                if (!op->pic)
                    cv[y * d->w + x] = 0;
                else if (src[y * d->w + x])
                    cv[(y - op->sy0 + op->dy) * d->w + x - op->sx0 + op->dx] = src[y * d->w + x];
    }
    pic_outline(cv, d->w, d->h, d->sign);
    size = 4 + (pic_encode(cv, d->w, d->h, 0) + 4) / 5 * 8;
    obj = mem_alloc(24 + size);
    if (!obj)
        return 0;
    wr32(obj, IMG_TYPE | (u32)d->w << 16);
    wr32(obj + 4, d->h | 8u << 16);
    wr32(obj + 8, 0);
    wr32(obj + 12, size);
    wr32(obj + 16, (u32)obj + 24);
    wr32(obj + 20, 0);
    wr32(obj + 24, ((d->h - 1) & 0xfff) | ((d->w - 1) & 0xfff) << 12 | (u32)BITMAP_0B << 24);
    pic_encode(cv, d->w, d->h, obj + 24);
    return (u32)obj;
}

static u32 pics_n(void)
{
    return max == ND_MAX ? PICS : PICS / 2;
}

/* Once, when the table is there: all of ours built, the table's numbers still the stub; otherwise none, given up */
static void pics_build(void)
{
    volatile const u32 *t = (volatile const u32 *)IMG_TABLE;
    u8 *cv, *src;
    u32 i;

    if (!table_ok())
        return;
    pics_state = 2;
    for (i = 0; i < pics_n(); i++)
        if (t[pic_defs[i].number] != IMG_STUB) {
            log_printf(OMK_LOG_WARN, "live nd: picture %u not the stub, no ND32/ND64 pictures", pic_defs[i].number);
            return;
        }
    cv = mem_alloc(2 * PIC_MAX);
    if (!cv)
        return;
    src = cv + PIC_MAX;
    for (i = 0; i < pics_n(); i++)
        if (!(pic_obj[i] = pic_build(&pic_defs[i], cv, src))) {
            log_printf(OMK_LOG_WARN, "live nd: picture %u could not be made, no ND32/ND64 pictures", pic_defs[i].number);
            mem_free(cv);
            for (i = 0; i < PICS; i++)
                pic_obj[i] = 0;             /* what was built stays in the arena: never in the table */
            return;
        }
    mem_free(cv);
    pics_state = 1;
}

/* Ours into the table where the stub is, the sign list's ND32 and ND64 choices at our numbers while they are the stub's
 * (GUI overlay data, CPU 0: ordinary writes). Count of words written */
static u32 pics_put(void)
{
    volatile u32 *t = (volatile u32 *)IMG_TABLE, *l = (volatile u32 *)LV_LIST;
    u32 i, n = 0;

    if (pics_state != 1 || !table_ok())
        return 0;
    for (i = 0; i < pics_n(); i++)
        if (t[pic_defs[i].number] == IMG_STUB) {
            t[pic_defs[i].number] = pic_obj[i];
            n++;
        }
    for (i = 0; i < 4; i++)
        if (l[4 * i] != 0xffff || l[4 * i + 3] != 8286 + i)
            return n;                       /* not the list we know */
    for (i = 4; i < 4 + pics_n() / 2; i++)
        if (l[4 * i] == 0xffff && l[4 * i + 3] == LV_STOCK_PIC) {
            l[4 * i + 3] = pic_defs[2 * (i - 4) + 1].number;
            n++;
        }
    return n;
}

/* Core loop: the CP Button Settings entry back after the firmware unpacked the GUI's data again, the pictures (made once
 * the table is there) back in the table and the sign list. 1 - something put back */
int drv_nd_service(void)
{
    int r = 0;

    if (!max)
        return 0;
    if (!pics_state)
        pics_build();
    if (pics_put())
        r = 1;
    if (drv_ui_share_service() > 0)
        r = 1;
    if (cp_entry_stock()) {
        cp_entry_put();
        r = 1;
    }
#ifdef OMK_DEBUG
    puts += r;
#endif
    return r;
}

#ifdef OMK_DEBUG
/* For the debug log: the highest step (0 - not installed), the ND number now, the times the entry was put back */
void drv_nd_state(u32 *m, u32 *number, u32 *put)
{
    *m = max;
    *number = nd_number();
    *put = puts;
}
#endif

/* Every frame of ND32 and ND64 merged ([LIVEND] merge, core/nd.c). The capture's composition (ISEQ task, CPU 0): the
 * shot's start 0x6067c0e4 sets the light list, entries {u16 id, x, y, w, h} at 0xa273f7f0, their count at 0xa273f7ee;
 * every frame is added with 0x6067c8c9 (d0 0 light / 1 dark, d1 its buffer id, a0 the ISEQ's context), which only
 * writes the entry and the count; after the last frame 0x6067c33a makes the parameters of job 11 (0xa273f898 for light:
 * per input {u32 address, u16 x, y, w, h}, +384 the output's address, +396 the count, +400..408 three words, +412 four
 * clip levels; the builder 0x6067c9f2) and asks for it with 0x6067ceea {callback, context, parameters}; the image
 * engine's end callbacks are 0x6067cda6 (light) and 0x6067ce45 (dark). The job merges its inputs into their mean.
 * Why the camera keeps 16 frames: every frame has a buffer of the pool 0x6b00 (19 buffers, about 32.8 MB each; the
 * buffer manager: 0x604125b2 allocates, 0x6041271e frees, 0x60412c0d a pool's free count, 0x60412932 a buffer's
 * address), all held until the merge at the end. The capture allocates one per frame about 3 ms before it comes in, and
 * once the pool is empty asks again every 240 ms until the exposure ends: frames past 16 are lost (on the camera, ND32
 * 4 s and ND64 8 s pictures held the first 2 s).
 * The merge here: the firmware keeps frame 0 in its list (it frees it at the end); every later frame is taken from
 * 0x6067c8c9 (it returns 0 at once: the ISEQ has its reference already) into our list. Every 4 frames are merged into a
 * new buffer of the pool once the frame after them has come in (the newest one may not be written yet) and, once the
 * job ended, given back (0x6041271e); two results of the same number of frames are merged in turn. At the firmware's
 * request (its list: frame 0 alone) what is left is merged two at a time, the fewest frames first, each weighted by its
 * frames, and the picture handed to the firmware's list as its 2nd entry (the count 2: the firmware frees it), the
 * request changed to it twice. Our jobs take the words the merge handler would make: +400..408 the builder's constants,
 * +412 each (level x min(g1, g2) / gi) >> 2 with g the white balance words x2 (0x6068574c's block +50..56) and the level
 * from 0x605a4671 (from those, the frame's four words and the handler context's +6708 word). The white balance words
 * and that word come in between frame 0 and frame 1 (0 at frame 0 after power-on, else the shot before's), so they are
 * read at frame 1. On the camera: 32 of 32 frames at ND32 4 s, 64 of 64 at ND64 8 s (a stopwatch on a phone: the
 * picture covers the whole exposure), the pool never below 4 free, our words the firmware's own, the first shot after
 * power-on and after a change of white balance included.
 * Only compositions of ND32 and ND64 (the ND number setting at frame 0): at ND2..ND16 every hook returns at once and the
 * camera merges as it always has. Should our job fail, every buffer of ours is given back and the request goes as it is
 * (its list: frame 0 alone; the picture wrong, never the pool); should a job of ours never end, no merge of ours until
 * the camera restarts, and the frames held at 1/8 s again (drv_nd_long).
 * Everything the hooks touch is in arena memory (uncached); they do nothing off CPU 0, but for the allocation's record */
#define NDP_FRAME_SITE 0x6067c8c9u
#define NDP_REQ_SITE 0x6067ceeau
#define NDP_LDONE_SITE 0x6067cda6u
#define NDP_DDONE_SITE 0x6067ce45u
#define NDP_ALLOC_SITE 0x604125b2u
#define NDP_LIGHT_CB 0x6067cda6u            /* a request's word 0 for light */
#define NDP_COUNT 0xa273f7eeu               /* u16: light frames in */
#define NDP_ENTRY 0xa273f7f0u               /* {u16 id, x, y, w, h} */
#define NDP_POOL 0x6b00u                    /* the frames' (PRIM_DIGITAL_ND_BAYER) */
#define NDP_CTX_WORDS 28620                 /* the ISEQ context's four words of the frame (x, y, w, h of an entry) */
#define NDP_CTX_LEVEL 6708                  /* the ISEQ context's word of the clip level's block (<< 2) */
#define NDP_HCTX 0xa273f598u                /* the merge handler's context pointer (0x6067d6f8) */
#define NDP_WB 0xa27403ccu                  /* 0x6068574c's block: +50, +52, +54, +56 the white balance words */
#define NDP_LEVEL 15351u                    /* 0x605a4671's level on every shot seen: green's clip level 3837 = it >> 2 */
#define NDP_K01 5240u                       /* +400, +404: the builder's constants */
#define NDP_K2 3912u                        /* +408 */
#define NDP_PARAM_WORDS 105                 /* 420 bytes */
#define NDP_P_OUT 96                        /* words */
#define NDP_P_N 99
#define NDP_P_K 100
#define NDP_P_RECT16 206                    /* u16 */
#define NDP_FULL 16                         /* a job's inputs at most */
#define NDP_GROUP 4                         /* frames per first-level job */
#define NDP_LAG 1                           /* frames that must have come in after a group's last before its job */
#define NDP_PEND 24                         /* frames waiting for their job */
#define NDP_RES 12                          /* results waiting for their pair (and, at the end, the frames left) */
#define NDP_WAIT_MS 1000                    /* a job of ours waited for this long at the most */
#define NDP_QUIET_US 5000000u               /* the log written this long after the last event... */
#define NDP_WAIT_US 70000000u               /* ...if the composition ended (or after this long anyway) */
#define NDP_TEV 200
#define NDP_IEV 48
#define NDP_AEV 200
#define NDP_SUMS 8
#define NDP_NONE 0xffffffffu                /* no buffer (ids are u16) */

enum { EV_LIGHT = 1, EV_DARK, EV_REQ, EV_SUBMIT, EV_WAIT, EV_FWDONE, EV_DONE, EV_ALLOC, EV_TAKE, EV_RETIRE, EV_NOALLOC,
       EV_DROP, EV_LEFT, EV_TAKEN, EV_LIMITS, EV_FAIL };
/* a shot's outcome (the summary) */
enum { OUT_MERGED = 1, OUT_STUCK, OUT_NOWB, OUT_FAILED, OUT_NEVER };

typedef struct {
    u32 t;                                  /* drv_ticks */
    u32 c;
    u16 b;
    u8 kind, a;
} ndp_ev;

typedef struct {
    u16 id;                                 /* buffer */
    u16 w[4];                               /* the four words of its frame (a result: those of its first input) */
    u8 own;                                 /* 1 - ours to give back; 0 - frame 0, the firmware's */
    u8 n;                                   /* frames in it */
} ndp_item;

typedef struct {
    u8 nd, outcome;
    u8 frames, merged;                      /* light frames come in; frames in the picture */
} ndp_sum;

typedef struct {
    u32 param[NDP_PARAM_WORDS];             /* ours, first: 16-aligned */
    u32 rec[19];
    u32 last;                               /* drv_ticks of the last event (the summary waits for a quiet camera) */
#ifdef OMK_DEBUG
    u32 ntev, niev, naev, shots;
#endif
    u32 posted, ended, failed;              /* our jobs in this composition: posted, ended (callbacks), not 0 among them */
    u32 k[3];                               /* +400..408 */
    u16 rect[4];                            /* +412 */
    u16 blk[10];                            /* the clip level's block (0x605a4671) */
    u32 have;                               /* k and rect made for a shot before */
    u32 lvl;                                /* the level of the firmware's last light request (its green << 2 | 2), 0 none */
    u32 frames, dark;                       /* light and dark frames of this composition */
    u32 nd;                                 /* its ND number */
    u32 take, bad, busy, stuck;             /* ours; something failed; a job of ours running; one never ended */
    u32 npend, nres, jn, freed, dropped;
    u32 fin[2];                             /* a job of ndp_finish: its inputs' buffers (in res, not jin), else NDP_NONE */
    ndp_item f0, jout;                      /* frame 0; the running job's output */
    ndp_item pend[NDP_PEND], res[NDP_RES], jin[NDP_FULL];
    u32 shead, stail;                       /* the summaries: written by the task, read by the core loop */
    u32 slost, sseen;                       /* summaries dropped (the task counts) / of those, logged (the core loop) */
    ndp_sum sums[NDP_SUMS];
#ifdef OMK_DEBUG                            /* [LIVEND] log: the events of a shot */
    ndp_ev tev[NDP_TEV];                    /* the task's (ISEQ, CPU 0) */
    ndp_ev iev[NDP_IEV];                    /* the interrupts' (end callbacks) */
    ndp_ev aev[NDP_AEV];                    /* the frames' pool's allocations (any CPU) */
#endif
} ndp_t;

extern void drv_tramp_ndp_frame(void);
extern void drv_tramp_ndp_req(void);
extern void drv_tramp_ndp_done(void);
u32 drv_fw_buf_free(u32 pool);
u32 drv_fw_buf_addr(u32 id);
u32 drv_fw_nd_merge(volatile u32 *rec);
u32 drv_fw_nd_limit(volatile u16 *blk);
u32 drv_ndp_frame(u32 type, u32 id, u32 ctx);
u32 drv_fw_buf_alloc(u32 pool, u16 *id);
u32 drv_fw_buf_release(u32 id);
void drv_ndp_req(u32 req);
void drv_ndp_done(u32 result);

static void nd_long_set(u32 on)
{
    *shared_word(SH_LONG) = on;
}

static volatile ndp_t *ndp;                 /* set once, before the hooks; read on CPU 0 alone */

#ifdef OMK_DEBUG
extern void drv_tramp_ndp_ldone(void);
extern void drv_tramp_ndp_ddone(void);
extern void drv_tramp_ndp_alloc(void);
void drv_ndp_fwdone(u32 result, u32 dark);
void drv_ndp_alloc(u32 pool, u32 caller);

static u32 ndp_log;                         /* [LIVEND] log = on */

static void ndp_put(volatile ndp_ev *list, volatile u32 *n, u32 max, u32 kind, u32 a, u32 b, u32 c)
{
    u32 i = *n, t = drv_ticks();

    if (i < max) {
        list[i].t = t;
        list[i].kind = kind;
        list[i].a = a;
        list[i].b = b;
        list[i].c = c;
    }
    *n = i + 1;
    ndp->last = t;
}

static void ndp_task(volatile ndp_t *p, u32 kind, u32 a, u32 b, u32 c)
{
    ndp_put(p->tev, &p->ntev, NDP_TEV, kind, a, b, c);
}
#else
#define ndp_log 0                           /* the events are the debug build's alone */
#define ndp_task(p, kind, a, b, c) ((void)sizeof((p)->last + (kind) + (a) + (b) + (c))) /* never evaluated */
#endif

static void ndp_summary(volatile ndp_t *p, u32 outcome, u32 merged)
{
    volatile ndp_sum *s;

    if (p->shead - p->stail >= NDP_SUMS) {  /* the core loop has not logged the last NDP_SUMS yet */
        p->slost++;
        p->last = drv_ticks();
        return;
    }
    s = &p->sums[p->shead % NDP_SUMS];
    s->nd = p->nd;
    s->outcome = outcome;
    s->frames = p->frames < 255 ? p->frames : 255;
    s->merged = merged < 255 ? merged : 255;
    p->shead++;
    p->last = drv_ticks();
}

static void item_set(volatile ndp_item *d, u32 id, const volatile u16 *w, u32 own, u32 n)
{
    u32 k;

    d->id = id;
    for (k = 0; k < 4; k++)
        d->w[k] = w[k];
    d->own = own;
    d->n = n;
}

static void item_copy(volatile ndp_item *d, const volatile ndp_item *s)
{
    item_set(d, s->id, s->w, s->own, s->n);
}

static void item_release(volatile ndp_t *p, const volatile ndp_item *it)
{
    if (it->own) {
        drv_fw_buf_release(it->id);
        p->freed++;
    }
}

static void list_drop(volatile ndp_item *l, volatile u32 *n, u32 at, u32 count)
{
    u32 i;

    for (i = at; i + count < *n; i++)
        item_copy(&l[i], &l[i + count]);
    *n -= count;
}

/* Our job of n items into buffer out, with this shot's words. 1 posted */
static int ndp_post(volatile ndp_t *p, const volatile ndp_item *in, u32 n, u32 out)
{
    volatile u16 *q16 = (volatile u16 *)p->param;
    u32 i, k, rc;

    if (p->ended != p->posted || !n || n > NDP_FULL)
        return 0;
    for (i = 0; i < NDP_PARAM_WORDS; i++)
        p->param[i] = 0;
    for (i = 0; i < n; i++) {
        p->param[3 * i] = drv_fw_buf_addr(in[i].id);
        for (k = 0; k < 4; k++)
            q16[6 * i + 2 + k] = in[i].w[k];
    }
    p->param[NDP_P_OUT] = drv_fw_buf_addr(out);
    p->param[NDP_P_N] = n;
    for (i = 0; i < 3; i++)
        p->param[NDP_P_K + i] = p->k[i];
    for (i = 0; i < 4; i++)
        q16[NDP_P_RECT16 + i] = p->rect[i];
    for (i = 0; i < 19; i++)
        p->rec[i] = 0;
    p->rec[0] = (u32)drv_tramp_ndp_done;
    p->rec[1] = (u32)p;
    p->rec[2] = (u32)p->param;
    rc = drv_fw_nd_merge(p->rec);
    ndp_task(p, EV_SUBMIT, n, out, (u32)in[0].id << 16 | rc);
    if (rc)
        return 0;
    p->posted++;
    return 1;
}

/* The job of jin[0..n-1] into a new buffer of the pool (frames: their sum). 1 running */
static int ndp_start(volatile ndp_t *p, u32 n, u32 frames)
{
    u16 id;

    if (drv_fw_buf_alloc(NDP_POOL, &id)) {
        ndp_task(p, EV_NOALLOC, n, 0, drv_fw_buf_free(NDP_POOL));
        return 0;
    }
    item_set(&p->jout, id, p->jin[0].w, 1, frames);
    if (!ndp_post(p, p->jin, n, id)) {
        drv_fw_buf_release(id);
        p->bad = 1;
        return 0;
    }
    p->busy = 1;
    p->jn = n;
    return 1;
}

/* Our jobs ended (callbacks counted) within NDP_WAIT_MS; 1 all ended. It polls: the end callback runs in an interrupt
 * and nothing of the driver's can wake the ISEQ task from there, so the task sleeps 1 ms at a time. Bounded by
 * NDP_WAIT_MS (1 s); the longest wait in the logs of the camera tests: about 140 ms */
static int ndp_wait(volatile ndp_t *p)
{
    u32 t = drv_ticks();

    while (p->ended != p->posted && drv_ticks_since(t) < NDP_WAIT_MS * 1000u)
        drv_sleep(1);
    ndp_task(p, EV_WAIT, p->ended == p->posted, 0, drv_ticks_since(t));
    return p->ended == p->posted;
}

/* Task (ISEQ): the ended job retired (its inputs given back, its output a result), then the next one started: two results
 * of the same frames first, else the first NDP_GROUP frames waiting once `lag` more have come in */
static void ndp_pump(volatile ndp_t *p, u32 lag)
{
    u32 i, j;

    if (p->busy) {
        if (p->ended != p->posted)
            return;
        p->busy = 0;
        for (i = 0; i < p->jn; i++)
            item_release(p, &p->jin[i]);
        if (p->failed) {                    /* ended, but no merge: its inputs and output back, the picture lost */
            p->bad = 1;
            item_release(p, &p->jout);
            return;
        }
        if (p->nres < NDP_RES) {
            item_copy(&p->res[p->nres++], &p->jout);
        } else {
            item_release(p, &p->jout);
            p->bad = 1;
        }
        ndp_task(p, EV_RETIRE, p->jn, p->jout.id, drv_fw_buf_free(NDP_POOL));
    }
    if (p->bad)
        return;
    for (i = 0; i < p->nres; i++)
        for (j = i + 1; j < p->nres; j++)
            if (p->res[i].n == p->res[j].n) {
                item_copy(&p->jin[0], &p->res[i]);
                item_copy(&p->jin[1], &p->res[j]);
                if (ndp_start(p, 2, p->res[i].n + p->res[j].n)) {
                    list_drop(p->res, &p->nres, j, 1);
                    list_drop(p->res, &p->nres, i, 1);
                }
                return;
            }
    if (p->npend >= NDP_GROUP + lag) {
        for (i = 0; i < NDP_GROUP; i++)
            item_copy(&p->jin[i], &p->pend[i]);
        if (ndp_start(p, NDP_GROUP, NDP_GROUP))
            list_drop(p->pend, &p->npend, 0, NDP_GROUP);
    }
}

/* Every buffer of ours given back but those a job of ours may still use; count. A posted job owns its inputs jin[0..jn)
 * (out of the lists) and its output jout; one of ndp_finish's has its two inputs in res (fin). A job that never ended
 * keeps those (they cannot be freed: the image engine may still read and write them) until the camera restarts: the
 * frames and results waiting go back to the pool, so the camera's own steps still have their buffers */
static u32 ndp_give_back(volatile ndp_t *p)
{
    u32 i, n = p->freed, running = p->busy && p->ended != p->posted;

    if (running) {
        p->stuck = 1;
        nd_long_set(0);                     /* the camera's own merge from now on: frames of 1/8 s at most */
    } else if (p->busy) {
        for (i = 0; i < p->jn; i++)
            item_release(p, &p->jin[i]);
        item_release(p, &p->jout);
        p->busy = 0;
    }
    for (i = 0; i < p->npend; i++)
        item_release(p, &p->pend[i]);
    for (i = 0; i < p->nres; i++)
        if (!running || (p->res[i].id != p->fin[0] && p->res[i].id != p->fin[1]))
            item_release(p, &p->res[i]);
    p->npend = p->nres = 0;
    return p->freed - n;
}

/* The handler's context (0x6067d6f8), else the frame's */
static u32 ndp_hctx(u32 ctx)
{
    u32 h = *(volatile u32 *)NDP_HCTX;

    return h ? h : ctx;
}

/* This shot's words, as the merge handler (0x6067c33a) will make them. 1 made */
static int ndp_limits(volatile ndp_t *p, u32 ctx)
{
    volatile u16 *wb = (volatile u16 *)(NDP_WB + 50), *w;
    u32 g[4], m, x, i, rc, h = ndp_hctx(ctx), lw;

    w = (volatile u16 *)(h + NDP_CTX_WORDS);
    lw = *(volatile u16 *)(h + NDP_CTX_LEVEL);
    for (i = 0; i < 4; i++)
        g[i] = 2u * wb[i];                  /* +50, +52, +54, +56 */
    if (!g[0] || !g[1] || !g[2] || !g[3]) {
        ndp_task(p, EV_LIMITS, 0, lw, g[0] | g[3] << 16);
        return 0;
    }
    p->blk[0] = g[0];
    p->blk[1] = g[3];
    p->blk[2] = g[1];
    p->blk[3] = g[2];
    for (i = 0; i < 4; i++)
        p->blk[4 + i] = w[i];
    p->blk[8] = lw << 2;
    p->blk[9] = 0;
    rc = lw ? drv_fw_nd_limit(p->blk) : 1;
    if (!rc && p->blk[9])
        x = p->blk[9];                      /* the firmware's own: what its merge handler will make */
    else
        x = p->lvl ? p->lvl : NDP_LEVEL;    /* the level of the firmware's last light request, else the one seen always */
    m = g[1] < g[2] ? g[1] : g[2];
    for (i = 0; i < 4; i++)
        p->rect[i] = (x * m / g[i]) >> 2;
    p->k[0] = p->k[1] = NDP_K01;
    p->k[2] = NDP_K2;
    p->have = 1;
    ndp_task(p, EV_LIMITS, 1 | (rc || !p->blk[9]) << 1, x, g[0] | g[3] << 16);
    return 1;
}

/* Light frame idx of buffer id: 1 taken (the firmware's add returns at once) */
static u32 ndp_take_frame(volatile ndp_t *p, u32 idx, u32 id, u32 ctx)
{
    const volatile u16 *w = (const volatile u16 *)(ctx + NDP_CTX_WORDS);
    u32 n;

    if (!idx) {
        if (p->take) {                      /* a composition before that never came to its request */
            n = ndp_give_back(p);
            ndp_task(p, EV_LEFT, 0, 0, n);
            ndp_summary(p, OUT_NEVER, 0);
        }
        p->take = 0;
        p->nd = nd_number();
        if (p->nd <= ND_STOCK_MAX) {        /* ND2..ND16: the camera's own */
            if (ndp_log)
                ndp_task(p, EV_TAKE, 0, id, p->nd | 0x40);
            return 0;
        }
        if (!p->stuck) {
            p->posted = p->ended = p->failed = 0;
            p->fin[0] = p->fin[1] = NDP_NONE;
        }
        p->take = !p->stuck;
        p->bad = p->busy = 0;
        p->npend = p->nres = p->freed = p->dropped = 0;
        ndp_task(p, EV_TAKE, p->take, id, p->nd);
        if (!p->take) {
            ndp_summary(p, OUT_STUCK, 0);
            return 0;
        }
        item_set(&p->f0, id, w, 0, 1);
        item_copy(&p->pend[p->npend++], &p->f0);
        return 0;                           /* the firmware's own list: frame 0 alone */
    }
    if (!p->take)
        return 0;
    if (idx == 1 && !ndp_limits(p, ctx) && !p->have) {
        p->take = 0;                        /* nothing taken yet: the firmware's composition from here, as without us */
        p->npend = 0;
        ndp_task(p, EV_TAKE, 0, id, p->nd | 0x80);
        ndp_summary(p, OUT_NOWB, 0);
        return 0;
    }
    if (p->bad || p->npend >= NDP_PEND) {
        drv_fw_buf_release(id);             /* the frame lost, its buffer back in the pool */
        p->dropped++;
        ndp_task(p, EV_DROP, idx, id, p->bad);
    } else {
        item_set(&p->pend[p->npend++], id, w, 1, 1);
    }
    ndp_pump(p, NDP_LAG);
    return 1;
}

static u32 ndp_gcd(u32 a, u32 b)
{
    u32 t;

    while (b) {
        t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* At the end: the results and frames left merged into one, two at a time, the fewest frames first, each input repeated as
 * many times as its frames weigh against the other's (16 inputs at most: the weights rounded beyond). 1 one left */
static int ndp_finish(volatile ndp_t *p)
{
    u32 i, j, k, a, b, wa, wb, g;

    if (p->nres + p->npend > NDP_RES)
        return 0;
    for (i = 0; i < p->npend; i++)
        item_copy(&p->res[p->nres++], &p->pend[i]);
    p->npend = 0;
    while (p->nres > 1) {
        for (i = 0, k = 1; k < p->nres; k++)
            if (p->res[k].n < p->res[i].n)
                i = k;
        for (j = i ? 0 : 1, k = 0; k < p->nres; k++)
            if (k != i && p->res[k].n < p->res[j].n)
                j = k;
        a = p->res[i].n;
        b = p->res[j].n;
        g = ndp_gcd(a, b);
        wa = a / g;
        wb = b / g;
        if (wa + wb > NDP_FULL) {
            wa = (NDP_FULL * a + (a + b) / 2) / (a + b);
            if (!wa)
                wa = 1;
            if (wa > NDP_FULL - 1)
                wa = NDP_FULL - 1;
            wb = NDP_FULL - wa;
        }
        for (k = 0; k < wa; k++)
            item_copy(&p->jin[k], &p->res[i]);
        for (k = 0; k < wb; k++)
            item_copy(&p->jin[wa + k], &p->res[j]);
        p->fin[0] = p->res[i].id;
        p->fin[1] = p->res[j].id;
        if (!ndp_start(p, wa + wb, a + b))
            return 0;
        p->jn = 0;                          /* its inputs stay in res until it ended: each given back once */
        if (!ndp_wait(p) || p->failed)
            return 0;                       /* never ended: fin kept for good (ndp_give_back) */
        p->fin[0] = p->fin[1] = NDP_NONE;
        p->busy = 0;
        item_release(p, &p->res[i]);
        item_release(p, &p->res[j]);
        list_drop(p->res, &p->nres, i > j ? i : j, 1);
        list_drop(p->res, &p->nres, i > j ? j : i, 1);
        item_copy(&p->res[p->nres++], &p->jout);
        ndp_task(p, EV_RETIRE, wa + wb, p->jout.id, drv_fw_buf_free(NDP_POOL));
    }
    return p->nres == 1;
}

/* At the firmware's light request q (its list: frame 0 alone): ours finished into one picture, handed to the list as its
 * 2nd entry, and q changed to it twice */
static void ndp_take_end(volatile ndp_t *p, volatile u32 *q)
{
    volatile ndp_item *f;
    volatile u16 *e;
    u32 i, n, guard;

    p->take = 0;
    for (guard = 0; guard < 2 * NDP_PEND + NDP_RES; guard++) {
        if (p->busy && !ndp_wait(p))
            break;
        ndp_pump(p, 0);                     /* the exposure over: every frame written */
        if (!p->busy)
            break;
    }
    if (p->busy || p->bad || !ndp_finish(p))
        goto fail;
    f = &p->res[0];
    if (f->id != p->f0.id) {                /* the firmware's list: frame 0 and our picture, both freed by it */
        e = (volatile u16 *)(NDP_ENTRY + 10);
        e[0] = f->id;
        for (i = 0; i < 4; i++)
            e[1 + i] = f->w[i];
        *(volatile u16 *)NDP_COUNT = 2;
    }
    for (i = 0; i < NDP_P_OUT; i++)
        q[i] = 0;
    for (i = 0; i < 2; i++) {
        q[3 * i] = drv_fw_buf_addr(f->id);
        ((volatile u16 *)q)[6 * i + 2] = f->w[0];
        ((volatile u16 *)q)[6 * i + 3] = f->w[1];
        ((volatile u16 *)q)[6 * i + 4] = f->w[2];
        ((volatile u16 *)q)[6 * i + 5] = f->w[3];
    }
    q[NDP_P_N] = 2;
    ndp_task(p, EV_TAKEN, f->n, f->id, p->frames);
    ndp_summary(p, OUT_MERGED, f->n);
    p->npend = p->nres = 0;                 /* the picture is the firmware's now */
    return;
fail:
    n = ndp_give_back(p);
    ndp_task(p, EV_FAIL, p->stuck, n, p->bad);
    ndp_summary(p, p->stuck ? OUT_STUCK : OUT_FAILED, 0);
}

u32 drv_ndp_frame(u32 type, u32 id, u32 ctx)
{
    volatile ndp_t *p = ndp;
    u32 idx;

    if (!p || drv_cpu())
        return 0;
    if (type) {
        if (ndp_log)
            ndp_task(p, EV_DARK, p->dark, id, drv_fw_buf_free(NDP_POOL));
        p->dark++;
        return 0;
    }
    if (!*(volatile u16 *)NDP_COUNT)        /* a new composition */
        p->frames = p->dark = 0;
    idx = p->frames++;
    if (ndp_log)
        ndp_task(p, EV_LIGHT, idx, id, drv_fw_buf_free(NDP_POOL));
    return ndp_take_frame(p, idx, id, ctx);
}

void drv_ndp_req(u32 req)
{
    volatile ndp_t *p = ndp;
    volatile u32 *r = (volatile u32 *)req, *q;
    volatile u16 *q16;
    u32 i;

    if (!p || drv_cpu() || !r || !r[2])
        return;
    q = (volatile u32 *)r[2];
    q16 = (volatile u16 *)q;
    if (r[0] != NDP_LIGHT_CB) {
        if (ndp_log)
            ndp_task(p, EV_REQ, 1, q[NDP_P_N], (u32)q);
        return;
    }
    ndp_task(p, EV_REQ, 0, q[NDP_P_N], (u32)q);
    i = q16[NDP_P_RECT16 + 1] > q16[NDP_P_RECT16 + 2] ? q16[NDP_P_RECT16 + 1] : q16[NDP_P_RECT16 + 2];
    if (i && i < 0x4000)                    /* the green of min(g1, g2): the level >> 2 */
        p->lvl = i << 2 | 2;
    if (!p->take)
        return;
#ifdef OMK_DEBUG
    if (ndp_log) {                          /* ours against the firmware's */
        ndp_task(p, EV_LIMITS, 4, p->rect[0], p->rect[1] | (u32)p->rect[2] << 16);
        ndp_task(p, EV_LIMITS, 5, p->rect[3], p->k[0] | p->k[2] << 16);
        ndp_task(p, EV_LIMITS, 6, q16[NDP_P_RECT16], q16[NDP_P_RECT16 + 1] | (u32)q16[NDP_P_RECT16 + 2] << 16);
        ndp_task(p, EV_LIMITS, 7, q16[NDP_P_RECT16 + 3], q[NDP_P_K] | q[NDP_P_K + 2] << 16);
    }
#endif
    ndp_take_end(p, q);
}

#ifdef OMK_DEBUG
/* The hooks that only record, the debug build's [LIVEND] log */
void drv_ndp_fwdone(u32 result, u32 dark)
{
    if (ndp && !drv_cpu())
        ndp_put(ndp->iev, &ndp->niev, NDP_IEV, EV_FWDONE, dark, 0, result);
}

/* Any CPU, any task: the pointer is in the shared uncached block (memory.md, section 6, rule 4), set once before the hook,
 * so a CPU that does not see it yet only misses the record; two CPUs at once may write the same entry */
void drv_ndp_alloc(u32 pool, u32 caller)
{
    volatile ndp_t *p = (volatile ndp_t *)*shared_word(SH_NDP);

    if (p && (pool & 0xff00) == NDP_POOL)
        ndp_put(p->aev, &p->naev, NDP_AEV, EV_ALLOC, drv_cpu(), pool, caller);
}
#endif

void drv_ndp_done(u32 result)
{
    volatile ndp_t *p = ndp;

    if (!p || drv_cpu())
        return;
    if (result)
        p->failed++;
    p->ended++;
#ifdef OMK_DEBUG
    if (ndp_log)
        ndp_put(p->iev, &p->niev, NDP_IEV, EV_DONE, 0, 0, result);
#endif
}

/* The merge's hooks in, once; log (debug build, else ignored): every event of an ND32 or ND64 shot to the log, the end
 * callbacks and the pool's allocations too (0, or as drv_nd_install: 1 unexpected bytes, 2; -1 no memory) */
int drv_nd_merge(u32 log)
{
    static const u8 frame[5] = {0x93, 0x86, 0x83, 0x9a, 0x00};
    static const u8 req[5] = {0x93, 0x0c, 0x00, 0x42, 0x04};
#ifdef OMK_DEBUG
    static const u8 done[5] = {0xcf, 0xe0, 0xf8, 0xfe, 0xb0};
    static const u8 alloc[5] = {0x43, 0x18, 0xfc, 0xcf, 0x02};
#else
    (void)log;
#endif
    volatile ndp_t *p;
    u32 i;
    int rc = 0;

    if (ndp)
        return 0;
    if (!max)
        return -1;
    p = mem_alloc(sizeof(ndp_t));
    if (!p)
        return -1;
    for (i = 0; i < sizeof(ndp_t) / 4; i++)
        ((volatile u32 *)p)[i] = 0;
    p->fin[0] = p->fin[1] = NDP_NONE;
    ndp = p;                                /* before the hooks: they look at it */
#ifdef OMK_DEBUG
    ndp_log = log;
    *shared_word(SH_NDP) = (u32)p;
    if (log) {                              /* these only record */
        rc = nd_jump(NDP_LDONE_SITE, done, drv_tramp_ndp_ldone);
        if (!rc)
            rc = nd_jump(NDP_DDONE_SITE, done, drv_tramp_ndp_ddone);
        if (!rc)
            rc = nd_jump(NDP_ALLOC_SITE, alloc, drv_tramp_ndp_alloc);
    }
#endif
    if (!rc)
        rc = nd_jump(NDP_REQ_SITE, req, drv_tramp_ndp_req);
    if (!rc)                                /* the frame's last: until it is in, the request's hook sees no shot of ours */
        rc = nd_jump(NDP_FRAME_SITE, frame, drv_tramp_ndp_frame);
    if (rc)
        return rc == 1 ? 1 : 2;             /* those in stay: without the frame's they do nothing */
    nd_long_set(1);
    log_printf(OMK_LOG_INFO, "live nd: every frame of %s merged by OMKit, frames up to %s (60 s in all)%s",
               max > 5 ? "ND32 and ND64" : "ND32", max > 5 ? "2 s at ND32, 1 s at ND64" : "2 s",
               ndp_log ? "; every shot's events to the log" : "");
    return 0;
}

static const char *const ndp_outcomes[] = {"?", "merged", "the camera's own merge: a job of ours never ended (until the "
                                           "camera restarts; frames of 1/8 s at most again)",
                                           "the camera's own merge: no white balance at frame 1",
                                           "our merge failed: the picture holds the first frame alone",
                                           "the shot ended before its merge"};

#ifdef OMK_DEBUG
static void ndp_line(const volatile ndp_ev *e, u32 t0)
{
    u32 us = (e->t - t0) & DRV_TICKS_MASK, ms = us / 1000, f = us % 1000;

    switch (e->kind) {
    case EV_LIGHT:
    case EV_DARK:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms %s %u, buffer %04x, pool free %u", ms, f,
                   e->kind == EV_LIGHT ? "light" : "dark", e->a, e->b, e->c);
        break;
    case EV_TAKE:
        if (e->c & 0x40)
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms ND%u, frame 0 in buffer %04x: the camera's own merge (ND16 "
                       "and below)", ms, f, 1u << (e->c & 0x3f), e->b);
        else if (e->c & 0x80)
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms ND%u, frame 1 (buffer %04x): no white balance and no shot "
                       "before: the camera's own merge from here", ms, f, 1u << (e->c & 0x7f), e->b);
        else
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms ND%u, frame 0 in buffer %04x: %s", ms, f, 1u << e->c, e->b,
                       e->a ? "ours" : "the camera's own (a job of ours never ended)");
        break;
    case EV_LIMITS:
        if (!e->a)
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms no white balance words at frame 1 (level word %u, red %u "
                       "blue %u): %s", ms, f, e->b, e->c & 0xffff, e->c >> 16, ndp->have ? "the shot before's words" : "-");
        else if (e->a < 4)
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms level %u (%s), white balance words x2 red %u blue %u", ms,
                       f, e->b, e->a & 2 ? "not the firmware's: the last seen" : "the firmware's", e->c & 0xffff,
                       e->c >> 16);
        else if (e->a == 4 || e->a == 6)
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms clip levels %s: %u %u %u", ms, f, e->a == 6 ?
                       "the firmware's" : "ours          ", e->b, e->c & 0xffff, e->c >> 16);
        else
            log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms   ... and %u; words %u, %u", ms, f, e->b, e->c & 0xffff,
                       e->c >> 16);
        break;
    case EV_RETIRE:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms ours ended: %u inputs, the result in %04x, pool free %u", ms, f,
                   e->a, e->b, e->c);
        break;
    case EV_NOALLOC:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms no buffer for our job of %u (pool free %u): later", ms, f, e->a,
                   e->c);
        break;
    case EV_DROP:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms frame %u (buffer %04x) lost: %s", ms, f, e->a, e->b,
                   e->c ? "a failure before" : "our list full");
        break;
    case EV_LEFT:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms %u buffers of the shot before given back", ms, f, e->c);
        break;
    case EV_TAKEN:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms the camera's request changed: our merge of %u of %u frames, "
                   "buffer %04x", ms, f, e->a, e->c, e->b);
        break;
    case EV_FAIL:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms our merge failed (%s): %u buffers given back, the request as it "
                   "was", ms, f, e->a ? "a job never ended" : e->c ? "a job failed" : "no buffer", e->b);
        break;
    case EV_ALLOC:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms allocation from %04x by %08x (CPU %u)", ms, f, e->b, e->c, e->a);
        break;
    case EV_REQ:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms request (%s), %u inputs, parameters %08x", ms, f,
                   e->a ? "dark" : "light", e->b, e->c);
        break;
    case EV_SUBMIT:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms ours: %u inputs (the first buffer %04x) into buffer %04x, post %x",
                   ms, f, e->a, e->c >> 16, e->b, e->c & 0xffff);
        break;
    case EV_WAIT:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms waited %u us for our jobs: %s", ms, f, e->c,
                   e->a ? "ended" : "NOT ended");
        break;
    default:
        log_printf(OMK_LOG_INFO, "live nd log: %6u.%03u ms %s%s, result %x", ms, f,
                   e->kind == EV_FWDONE ? "done" : "ours done", e->kind == EV_FWDONE ? (e->a ? " (dark)" : " (light)") : "",
                   e->c);
    }
}

/* Debug build: a shot's events, in time order, once the camera has been quiet a while */
static void ndp_events(volatile ndp_t *p)
{
    const volatile ndp_ev *list[3], *e, *best;
    u32 n[3], at[3] = {0, 0, 0}, t0 = 0, k, b, first = 1;

    if (ndp_log && (p->ntev || p->niev || p->naev)) {
        list[0] = p->tev;
        list[1] = p->iev;
        list[2] = p->aev;
        n[0] = p->ntev < NDP_TEV ? p->ntev : NDP_TEV;
        n[1] = p->niev < NDP_IEV ? p->niev : NDP_IEV;
        n[2] = p->naev < NDP_AEV ? p->naev : NDP_AEV;
        for (k = 0; k < 3; k++)             /* the earliest event: the start */
            if (n[k] && (first || ((list[k][0].t - t0) & DRV_TICKS_MASK) > DRV_TICKS_MASK / 2)) {
                t0 = list[k][0].t;
                first = 0;
            }
        p->shots++;
        log_printf(OMK_LOG_INFO, "live nd log: shot %u, from %u us: %u task events, %u end callbacks, %u allocations from "
                   "%04x%s", p->shots, t0, p->ntev, p->niev, p->naev, NDP_POOL,
                   p->ntev > NDP_TEV || p->niev > NDP_IEV || p->naev > NDP_AEV ? " (not all kept)" : "");
        for (;;) {
            best = 0;
            b = 0;
            for (k = 0; k < 3; k++) {
                if (at[k] >= n[k])
                    continue;
                e = &list[k][at[k]];
                if (!best || ((e->t - t0) & DRV_TICKS_MASK) < ((best->t - t0) & DRV_TICKS_MASK)) {
                    best = e;
                    b = k;
                }
            }
            if (!best)
                break;
            at[b]++;
            ndp_line(best, t0);
        }
    }
    p->ntev = p->niev = p->naev = 0;
}
#endif

/* Core loop: once the camera has been quiet a while after a shot, its summary (ND32 and ND64) and, with log (debug
 * build), its events */
void drv_nd_merge_service(void)
{
    volatile ndp_t *p = ndp;
    volatile ndp_sum *s;
    u32 want;
#ifdef OMK_DEBUG
    u32 quiet;

    if (!p || (!p->ntev && !p->niev && !p->naev && p->shead == p->stail && p->slost == p->sseen))
        return;
    quiet = drv_ticks_since(p->last);
    if (quiet < NDP_QUIET_US || (ndp_log && !p->niev && quiet < NDP_WAIT_US))
        return;
    ndp_events(p);
#else
    if (!p || (p->shead == p->stail && p->slost == p->sseen) || drv_ticks_since(p->last) < NDP_QUIET_US)
        return;
#endif
    while (p->stail != p->shead) {
        s = &p->sums[p->stail % NDP_SUMS];
        want = 1u << s->nd;                 /* the composition's frames (0x6023ca80) */
        if (s->outcome == OUT_MERGED && s->merged == want)
            log_printf(OMK_LOG_INFO, "live nd: ND%u shot, %u of %u frames merged", want, s->merged, want);
        else if (s->outcome == OUT_MERGED)  /* frames the capture never got (no buffer), or lost on our side */
            log_printf(OMK_LOG_WARN, "live nd: ND%u shot, %u of %u frames merged (%u came in)", want, s->merged, want,
                       s->frames);
        else
            log_printf(OMK_LOG_WARN, "live nd: ND%u shot, %u of %u frames came in: %s", want, s->frames, want,
                       ndp_outcomes[s->outcome < sizeof(ndp_outcomes) / sizeof(ndp_outcomes[0]) ? s->outcome : 0]);
        p->stail++;
    }
    if (p->slost != p->sseen) {
        log_printf(OMK_LOG_WARN, "live nd: %u shot summaries lost (more than %u shots before the log)",
                   p->slost - p->sseen, NDP_SUMS);
        p->sseen = p->slost;
    }
}
