/* Lightweight Live ND32 (API 22, core/nd.c) for OM-5 Mark I (E144) fw 1.2:
 *  - No CP button on OM-5 Mk1 (only setting 1682 MODE_DIGITAL_ND_NUMBER).
 *  - No custom ISEQ job-11 merge: frames are capped at 1/8 s (max 4 s total for 32 frames),
 *    keeping the camera's own merge intact and safe within the 16-frame buffer budget.
 *  - Setting 1682's range record (0x60511064) holds u16 {1,2,3,4} (elem=2, 8 B) in stock fw;
 *    replaced with u16 {1,2,3,4,5} (10 B).
 *  - UI_VT (0x60bb761c) virtualizes ND32 (5) over stored ND16 (4) so flash never stores 5.
 *  - Exposure hooks: nd_slow (0x60238f72), nd_step (0x60239b03), nd_total (0x60239b75),
 *    nd_frame (0x60239bf5), nd_number (0x6023afe5) - all single-icache-line verified. */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "ndvirt.h"

#define UNCACHED DRV_UNCACHED
#define ID_ND 1682u                         /* E144 MODE_DIGITAL_ND_NUMBER */
#define REC_ND 0x60511064u                  /* 1682's range record */
#define REC_VALUES 4                        /* u32: allowed values pointer */
#define REC_SIZE 12                         /* u16: size in bytes */
#define REC_ELEM 14                         /* u16: element size (2 = u16 on E144) */
#define STOCK_ND_VALUES 0x6050a22cu         /* u16 {1, 2, 3, 4} */

#define SLOW_SITE 0x60238f72u               /* cmp 1,d0; beq +12; cmp 2,d0 */
#define SEL_SITE 0x60239b03u                /* cmp 3,d0; beq +15; cmp 4,d0 */
#define TOTAL_SITE 0x60239b75u              /* mov (0xa26b0864),d1 */
#define FRAME_SITE 0x60239bf5u              /* mov (0xa26b0864),d1 */
#define NUMBER_SITE 0x6023afe5u             /* mov 7761,d0; mov 0,a0 */

#define ND_STOCK_MAX 4
#define ND_MAX 5                            /* lightweight ND32 only */

extern void drv_tramp_nd(void);
extern void drv_tramp_nd_slow(void);
extern void drv_tramp_nd_total(void);
extern void drv_tramp_nd_frame(void);
extern void drv_tramp_nd_number(void);

/* E144 stores 1682's range values as u16 (elem = 2), NOT u8 */
static const u16 nd_values[ND_MAX] = {1, 2, 3, 4, 5};

/* Shared uncached words (accessed by thunks on any CPU):
 *   SH_LONG   (0): always 0 in lightweight ND32 (1/8 s frame cap, max 4 s total)
 *   SH_NDP    (1): unused (no custom merge)
 *   SH_NUMBER (2): virtualized choice beside stored 1682=4 (0 none, 5 ND32)
 *   SH_CP     (3): unused (no CP button on OM-5 Mk1)
 *   SH_MAX    (4): 5 once installed, else 0 */
u32 drv_nd_long[16] __attribute__((aligned(64), section(".data.cpu_shared")));
enum { SH_LONG, SH_NDP, SH_NUMBER, SH_CP, SH_MAX };

static volatile u32 *shared_word(u32 i)
{
    return (volatile u32 *)((u32)&drv_nd_long[i] + UNCACHED);
}

static u32 max;

static volatile u16 *mem16(u32 a)
{
    return (volatile u16 *)(a + UNCACHED);
}

static volatile u32 *mem32(u32 a)
{
    return (volatile u32 *)(a + UNCACHED);
}

static int rec_stock(u32 rec, u32 id, u32 values, u32 n, u32 elem)
{
    return *mem16(rec) == id && *mem32(rec + REC_VALUES) == values &&
           *mem16(rec + REC_SIZE) == n * elem && *mem16(rec + REC_ELEM) == elem;
}

static void rec_put(u32 rec, const void *values, u32 n, u32 elem)
{
    *mem32(rec + REC_VALUES) = (u32)values;
    *mem16(rec + REC_SIZE) = (u16)(n * elem);
}

static int rec_cached(u32 rec, const void *values, u32 n, u32 elem)
{
    return *(volatile const u32 *)(rec + REC_VALUES) == (u32)values &&
           *(volatile const u16 *)(rec + REC_SIZE) == n * elem;
}

/* Called by pictprof.c's shared UI_VT handlers */
u32 drv_nd_ui_read(u32 id, u32 stored)
{
    if (id != ID_ND)
        return stored;
    return ndv_read(stored, NDV_NUMBER, *shared_word(SH_NUMBER));
}

u32 drv_nd_ui_write(u32 id, u32 value)
{
    u32 m = *shared_word(SH_MAX), choice, r;

    if (!m || id != ID_ND)
        return value;
    r = ndv_write(value, NDV_NUMBER, m - ND_STOCK_MAX, &choice);
    *shared_word(SH_NUMBER) = choice;
    return r;
}

u32 drv_nd_choice(void)
{
    return *shared_word(SH_NUMBER);
}

/* E144 never shipped LIVEND 1.0, so no legacy value 5 exists in stock settings. */
u32 drv_nd_adopt(void)
{
    return 0;
}

int drv_nd_supported(void)
{
    return ND_MAX;
}

static u32 nd_number(void)
{
    return drv_nd_ui_read(ID_ND, drv_setting_read(ID_ND));
}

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

static void pics_build(void);
static u32 pics_put(void);

int drv_nd_install(u32 m, u32 choice)
{
    static const u8 slow[5] = {0xa0, 0x01, 0xc8, 0x0c, 0xa0};       /* cmp 1,d0; beq +12; cmp 2,d0 */
    static const u8 sel[5] = {0xa0, 0x03, 0xc8, 0x0f, 0xa0};        /* cmp 3,d0; beq +15; cmp 4,d0 */
    static const u8 lookup[5] = {0xfc, 0xa5, 0x64, 0x08, 0x6b};     /* mov (0xa26b0864),d1 (6th byte 0xa2) */
    static const u8 number[5] = {0x2c, 0x51, 0x1e, 0x90, 0x00};     /* mov 7761,d0; mov 0,a0 */
    volatile const u16 *v = mem16(STOCK_ND_VALUES);
    u32 i;
    int rc;

    if (max)
        return 0;
    if (m <= ND_STOCK_MAX || m > ND_MAX)
        return -1;
    if (!rec_stock(REC_ND, ID_ND, STOCK_ND_VALUES, ND_STOCK_MAX, 2))
        return nd_unexpected("the range record of 1682 (0x60511064)");
    for (i = 0; i < ND_STOCK_MAX; i++)
        if (v[i] != i + 1)
            return nd_unexpected("the values of 1682 (0x6050a22c)");
    if (*(volatile const u8 *)(TOTAL_SITE + 5 + UNCACHED) != 0xa2 ||
        *(volatile const u8 *)(FRAME_SITE + 5 + UNCACHED) != 0xa2)
        return nd_unexpected("the lookup sites (0x60239b75/0x60239bf5)");
    /* Frame limit first: alone it changes nothing until SEL_SITE emits 5 EV steps */
    rc = nd_jump(SLOW_SITE, slow, drv_tramp_nd_slow);
    if (!rc)
        rc = nd_jump(TOTAL_SITE, lookup, drv_tramp_nd_total);
    if (!rc)
        rc = nd_jump(FRAME_SITE, lookup, drv_tramp_nd_frame);
    if (!rc)
        rc = nd_jump(SEL_SITE, sel, drv_tramp_nd);
    if (!rc)
        rc = nd_jump(NUMBER_SITE, number, drv_tramp_nd_number);
    if (rc)
        return rc == 1 ? 1 : 2;

    *shared_word(SH_LONG) = 0;              /* lightweight ND32: 1/8 s frame cap, 4 s total max */
    *shared_word(SH_NUMBER) = ndv_valid(choice & 0xff, NDV_NUMBER, m - ND_STOCK_MAX);
    *shared_word(SH_CP) = 0;
    *shared_word(SH_MAX) = m;               /* before UI_VT and range record */

    rc = drv_ui_share();
    if (rc) {
        *shared_word(SH_MAX) = 0;
        log_printf(OMK_LOG_WARN, "live nd: UI_VT share failed (%d)", rc);
        return 2;
    }

    max = m;
    rec_put(REC_ND, nd_values, m, 2);
    drv_dcache_evict();
    if (!rec_cached(REC_ND, nd_values, m, 2))
        log_printf(OMK_LOG_WARN, "live nd: cached view of 1682 range record is still old");
    pics_build();
    pics_put();
    log_printf(OMK_LOG_INFO, "live nd: up to ND%u", 1u << m);
    return 0;
}

/* Runtime-composed shooting-screen icons for E144 v1.2:
 *   IMG_TABLE[8290] = ND32 (LV Simulation Off), built from 8289 (ND16) + 8288 (8->3) + 8286 (2)
 *   IMG_TABLE[8295] = ND32 LV (LV Simulation On), built from 8294 (ND16 LV) + 8288 (8->3) + 8286 (2)
 * All 6 GUI icon tables already reference 8290 and 8295, so no GUI table patching is needed. */
#define IMG_RECORD0 0xa3091010u
#define IMG_TABLE 0xa3638590u
#define IMG_TYPE 14
#define IMG_STUB_TYPE 1
#define IMG_PAL 7
#define BITMAP_0B 0x0b
#define PIC_W 39
#define PIC_H 40
#define PIC_MAX (PIC_W * PIC_H)
#define PIC_WHITE 4
#define PIC_ND32 8290u
#define PIC_ND32_LV 8295u
#define PIC_ND16 8289u
#define PIC_ND16_LV 8294u
#define PIC_ND8 8288u
#define PIC_ND2 8286u

static u32 pic_obj[2];                      /* [0] = 8290 (ND32), [1] = 8295 (ND32 LV) */
static u8 pics_state;                       /* 0 not tried, 1 built, 2 failed */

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

static int is_stub_pic(u32 o)
{
    return o && (rd32(o) & 0xffff) == IMG_STUB_TYPE && (rd32(o) >> 16) == 0 && (rd32(o + 4) & 0xffff) == 0;
}

static int pic_decode_full(u32 num, u8 *px)
{
    u32 o = ((volatile const u32 *)IMG_TABLE)[num], data, size, hdr, x = 0, y = 0, i, k, lo, hi, bit, code, c, run;

    if (!o || (rd32(o) & 0xffff) != IMG_TYPE || (rd32(o) >> 16) != PIC_W || (rd32(o + 4) & 0xffff) != PIC_H)
        return -1;
    size = rd32(o + 12);
    data = rd32(o + 16);
    hdr = rd32(data);
    if ((hdr >> 24) != BITMAP_0B || (hdr & 0xfff) != PIC_H - 1 || ((hdr >> 12) & 0xfff) != PIC_W - 1 ||
        size > 4 + 8 * PIC_MAX)
        return -1;
    mem_set(px, 0, PIC_MAX);
    for (i = 4; i + 8 <= size && y < PIC_H; i += 8) {
        lo = rd32(data + i);
        hi = rd32(data + i + 4);
        for (k = 0; k < 5 && y < PIC_H; k++) {
            bit = 12 * k;
            code = (bit < 32 ? lo >> bit | (bit > 20 ? hi << (32 - bit) : 0) : hi >> (bit - 32)) & 0xfff;
            c = code >> 4;
            run = (code & 15) + 1;
            if (x + run > PIC_W)
                return -1;
            mem_set(px + y * PIC_W + x, (u8)c, run);
            x += run;
            if (x == PIC_W) {
                x = 0;
                y++;
            }
        }
    }
    return 0;
}

static u32 pic_encode(const u8 *cv, volatile u8 *out)
{
    u32 x, y, n = 0, run, code, bit, lo = 0, hi = 0;

    for (y = 0; y < PIC_H; y++)
        for (x = 0; x < PIC_W; x += run) {
            for (run = 1; x + run < PIC_W && run < 16 && cv[y * PIC_W + x + run] == cv[y * PIC_W + x]; run++)
                ;
            if (out) {
                code = (u32)cv[y * PIC_W + x] << 4 | (run - 1);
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

static u32 pic_build_nd32(u32 base_pic, u32 y0, u8 *cv, u8 *src)
{
    u32 x, y, size;
    volatile u8 *obj;

    if (pic_decode_full(base_pic, cv))
        return 0;
    /* Shift 'ND' left 1 px (x=4..18 -> x=3..17), clear x=18..35 to white fill */
    for (y = y0; y <= y0 + 12; y++) {
        for (x = 4; x <= 18; x++)
            cv[y * PIC_W + (x - 1)] = cv[y * PIC_W + x];
        for (x = 18; x <= 35; x++)
            cv[y * PIC_W + x] = PIC_WHITE;
    }
    /* Copy '8' from ND8 (x=26..32, y=13..25) to dx=19..25, dy=y0..y0+12 and carve left side into '3' */
    if (pic_decode_full(PIC_ND8, src))
        return 0;
    for (y = 0; y <= 12; y++)
        for (x = 0; x <= 6; x++)
            cv[(y0 + y) * PIC_W + (19 + x)] = src[(13 + y) * PIC_W + (26 + x)];
    {
        static const u8 carve[9][2] = {
            {1, 1}, /* dy+2: dx+1 */
            {0, 1}, /* dy+3: dx+0..1 */
            {0, 2}, /* dy+4: dx+0..2 */
            {0, 1}, /* dy+5: dx+0..1 */
            {0, 1}, /* dy+6: dx+0..1 */
            {0, 1}, /* dy+7: dx+0..1 */
            {0, 1}, /* dy+8: dx+0..1 */
            {0, 1}, /* dy+9: dx+0..1 */
            {1, 1}, /* dy+10: dx+1 */
        };
        u32 r, cx;

        for (r = 0; r < 9; r++)
            for (cx = carve[r][0]; cx <= carve[r][1]; cx++)
                cv[(y0 + 2 + r) * PIC_W + (19 + cx)] = PIC_WHITE;
    }
    /* Copy '2' from ND2 (x=26..33, y=13..25) to dx=27..34, dy=y0..y0+12 */
    if (pic_decode_full(PIC_ND2, src))
        return 0;
    for (y = 0; y <= 12; y++)
        for (x = 0; x <= 7; x++)
            cv[(y0 + y) * PIC_W + (27 + x)] = src[(13 + y) * PIC_W + (26 + x)];

    size = 4 + (pic_encode(cv, 0) + 4) / 5 * 8;
    obj = mem_alloc(24 + size);
    if (!obj)
        return 0;
    wr32(obj, IMG_TYPE | (u32)PIC_W << 16);
    wr32(obj + 4, PIC_H | 8u << 16);
    wr32(obj + 8, 0);
    wr32(obj + 12, size);
    wr32(obj + 16, (u32)obj + 24);
    wr32(obj + 20, IMG_PAL);
    wr32(obj + 24, ((PIC_H - 1) & 0xfff) | ((PIC_W - 1) & 0xfff) << 12 | (u32)BITMAP_0B << 24);
    pic_encode(cv, obj + 24);
    return (u32)obj;
}

static void pics_build(void)
{
    volatile const u32 *t = (volatile const u32 *)IMG_TABLE;
    u8 *cv, *src;

    if (pics_state || !table_ok())
        return;
    pics_state = 2;
    if (!is_stub_pic(t[PIC_ND32]) || !is_stub_pic(t[PIC_ND32_LV])) {
        log_printf(OMK_LOG_WARN, "live nd: picture 8290/8295 not stub, no ND32 shooting icons");
        return;
    }
    cv = mem_alloc(2 * PIC_MAX);
    if (!cv)
        return;
    src = cv + PIC_MAX;
    pic_obj[0] = pic_build_nd32(PIC_ND16, 13, cv, src);
    pic_obj[1] = pic_build_nd32(PIC_ND16_LV, 10, cv, src);
    mem_free(cv);
    if (!pic_obj[0] || !pic_obj[1]) {
        log_printf(OMK_LOG_WARN, "live nd: could not build ND32 shooting icons");
        pic_obj[0] = pic_obj[1] = 0;
        return;
    }
    pics_state = 1;
}

static u32 pics_put(void)
{
    volatile u32 *t = (volatile u32 *)IMG_TABLE;
    u32 n = 0;

    if (pics_state != 1 || !table_ok())
        return 0;
    if (is_stub_pic(t[PIC_ND32])) {
        t[PIC_ND32] = pic_obj[0];
        n++;
    }
    if (is_stub_pic(t[PIC_ND32_LV])) {
        t[PIC_ND32_LV] = pic_obj[1];
        n++;
    }
    return n;
}

/* Re-apply UI_VT and ND32 shooting icons if firmware unpacked GUI data after sleep/language change */
int drv_nd_service(void)
{
    int r = 0;

    if (!max)
        return 0;
    if (!pics_state)
        pics_build();
    if (pics_put())
        r = 1;
    if (drv_ui_share_service())
        r = 1;
    return r;
}

#ifdef OMK_DEBUG
void drv_nd_state(u32 *m, u32 *number, u32 *put)
{
    *m = max;
    *number = drv_nd_ui_read(ID_ND, drv_setting_read(ID_ND));
    *put = 0;
}
#endif

#define NDP_FRAME_SITE 0x6067e244u
#define NDP_REQ_SITE 0x6067e865u
#define NDP_LDONE_SITE 0x6067e721u
#define NDP_DDONE_SITE 0x6067e7c0u
#define NDP_ALLOC_SITE 0x6040dc41u
#define NDP_LIGHT_CB 0x6067e721u            /* a request's word 0 for light */
#define NDP_COUNT 0xa26f0642u               /* u16: light frames in */
#define NDP_ENTRY 0xa26f0644u               /* {u16 id, x, y, w, h} */
#define NDP_POOL 0x6b00u                    /* the frames' (PRIM_DIGITAL_ND_BAYER) */
#define NDP_CTX_WORDS 28612                 /* the ISEQ context's four words of the frame (x, y, w, h of an entry) */
#define NDP_CTX_LEVEL 6708                  /* the ISEQ context's word of the clip level's block (<< 2) */
#define NDP_HCTX 0xa26f03ecu                /* the merge handler's context pointer (0x6067d6f8) */
#define NDP_WB 0xa26f121cu                  /* 0x6068574c's block: +50, +52, +54, +56 the white balance words */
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

/* The handler's context (0x6067f073), else the frame's */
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
    static const u8 alloc[5] = {0xfc, 0xcf, 0x02, 0x9b, 0x00};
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
        if (!rc && *(volatile const u8 *)(NDP_ALLOC_SITE + 5 + UNCACHED) == 0x00)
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
