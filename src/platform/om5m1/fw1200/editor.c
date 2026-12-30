/* Film look C3D OpenVG cassette renderer and Color Creator widget polish for OM-5 Mark I (E144) fw 1.2.
 *
 * OM-5 Mk1 has no left editor column on the Picture Mode strip (0x0407) and no items 5373..5377, so FILMLOOK reuses
 * the camera's own Color Creator full-screen editor (SS_REC/ID_ST_SETVAL, 0x0202).
 *
 * When entering 0x0202 with Film Look active, pictprof.c calls drv_edp_look_enter() to publish EDP_LOOK and swap the
 * panel 129 side widgets ("Color" / colour sample / "Vivid +/-0" -> "Prev" / "Next", sample/sign/digit blanked).
 * On CPU 1 inside C3D_MAIN, _drv_tramp_c3d (hooked at C3D_SITE = 0x60ccf624) calls drv_edp_draw(), which draws the
 * preset's CANI cassette (or fallback grey card with name in font5) and the "n / N" counter (capfont.h) using the
 * firmware's OpenVG 1.1 library, then calls eglSwapBuffers (0x60ccf239).
 *
 * drv_edp_draw runs on CPU 1, whose data cache is not coherent with CPU 0. It touches NO cached core variables:
 * drv_edp_shared is accessed strictly via the uncached alias (+ UNCACHED), .rodata tables (font5, no_presets,
 * cap_glyphs, cap_heart) strictly via the uncached alias, and work/names/arts/CANI buffers live in the uncached arena.
 * No log calls, no memory allocation, and no floating-point instructions inside drv_edp_draw. */
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "capfont.h"
#include "edtrig.h"

#define UNCACHED DRV_UNCACHED

/* drv_edp_shared, words; thunks.s _drv_tramp_c3d uses EDP_RENDERS (+4) and EDP_CPU (+8) by offset */
#define EDP_ITEMS   0                       /* enter / dial step calls (GUI task) */
#define EDP_RENDERS 1                       /* Color Creator renderer calls (CPU 1) */
#define EDP_CPU     2                       /* CPU of the last renderer call */
#define EDP_SEQ     3                       /* odd while CPU 0 updates the block */
#define EDP_MODE    4                       /* EDP_OFF (0), EDP_LOOK (4), ... */
#define EDP_DRAWN   5                       /* frames drawn by us */
#define EDP_FAILED  6                       /* frames left to the native renderer */
#define EDP_WORK    7                       /* arena work buffer for OpenVG path data */
#define EDP_NAMES   8                       /* film look: entries' names, LOOK_NAME bytes each (arena) */
#define EDP_INDEX   9                       /* film look: chosen entry | (count << 16) */
#define EDP_ARTS    10                      /* film look: arena u32[] of CANI pointers (0 - none) */
#define EDP_DROPPED 11                      /* points dropped when a path filled up */
#define EDP_SURF    12                      /* renderer: surface size w | (h << 16) */
#define EDP_GNAMES  13                      /* grain: tile names, LOOK_NAME bytes each (arena) */
#define EDP_GVALUE  14                      /* grain: tile | (count << 8) | (level << 16) */
#define EDP_VALUE   15                      /* level: filter | level<<8; curve: (hi+7)|(mid+7)<<8|(sh+7)<<16|(mid_mode&1)<<24 */
#define EDP_SAT     16                      /* vivid: 3 words (16..18), sat[i]+5 in byte i */
#define EDP_CUR     19                      /* vivid: cur | (all << 8) */
#define EDP_FAV     20                      /* fav: entry | slot<<8 | slots<<16 | heart<<24 (heart also used on EDP_LOOK) */
#define EDP_FSUM    21                      /* fav: summary string, 6 words (21..26) = 24 bytes */
#define EDP_PAGES   27                      /* bitmask of available pages in order[] (bits 0..5) */
#define EDP_WORDS   32                      /* two 64-byte cache lines */
#define SEQ_TRIES   100000

#define EDP_OFF        0
#define EDP_LOOK       4
#define EDP_LOOK_LEVEL 5
#define EDP_LOOK_VIVID 6
#define EDP_LOOK_CURVE 7
#define EDP_LOOK_GRAIN 8
#define EDP_LOOK_FAV   10

#define EDL_ANGLE   0                       /* 3 words: 12 angles (2.5 deg step) */
#define EDL_RGBA    3                       /* 12 words: RGBA vertex colours */
#define EDL_MASK    15                      /* 1 word: vivid_mask */
#define EDL_CURVE   16                      /* 16 words: 64 curve samples (0..255) */
#define EDL_WORDS   32                      /* two 64-byte cache lines */

enum {
    LABELS_STOCK = 0,
    LABELS_LOOK,
    LABELS_FAV,
    LABELS_LEVEL,
    LABELS_VIVID,
    LABELS_CURVE,
    LABELS_CURVE_MID,
    LABELS_GRAIN,
};
#define LOOK_NAME   32
#define HUES        12
#define MAX_PTS     320
#define MAX_SEG     352
#define EDP_SEG_SIZE MAX_SEG
#define EDP_WORK_SIZE (EDP_SEG_SIZE + 4 * MAX_PTS)

typedef char edp_layout_ok[4 * EDP_RENDERS == 4 && 4 * EDP_CPU == 8 && sizeof(u32) * EDP_WORDS == 128 ? 1 : -1];
u32 drv_edp_shared[EDP_WORDS] __attribute__((aligned(64), section(".data.cpu_shared")));
u32 drv_edp_lk[EDL_WORDS] __attribute__((aligned(64), section(".data.cpu_shared")));

static volatile u32 *edp(void)
{
    return (volatile u32 *)((u32)drv_edp_shared + UNCACHED);
}

static volatile u32 *edl(void)
{
    return (volatile u32 *)((u32)drv_edp_lk + UNCACHED);
}

/* E144 C3D_MAIN Color Creator renderer hook (single 16-byte icache line 0x60ccf620..0x60ccf62f) */
#define C3D_SITE    0x60ccf624u
#define C3D_SWAP    0x60ccf239u
#define SURFACE_W   0x62565c38u
#define SURFACE_H   0x62565c3cu

extern void drv_tramp_c3d(void);
u32 drv_gui_state(void);                    /* pictprof.c */
int drv_look_labels(void);                  /* pictprof.c: 1 when Prev/Next icons are installed */
int drv_look_grain_labels(void);            /* pictprof.c: 1 when Type/Strength icons are installed */
int drv_look_curve_labels(void);            /* pictprof.c: 1 when compact Hi/Sh/Mid icons are installed */

/* Panel 129 (Color Creator 0x0202) widget state words in Section 7 data (writable CPU 0 cached memory,
 * outside DbgSup 0x60000200..0x60cbe800). Access cached on CPU 0 to match the firmware's own view. */
#define GUI_CC_EDITOR   0x0202u
#define LABEL_REAR_DIAL 0x61020c2cu         /* upper-right "Color" (56x26) */
#define LABEL_FRONT_DIAL 0x61020ce4u        /* lower-right "Vivid" (52x26) */
#define PIC_HI          4215u               /* native "Hi" (92x26 pal=7) */
#define PIC_SH          4216u               /* native "Sh" (80x26 pal=7) */
#define PIC_MID         4339u               /* native "Mid" (82x26 pal=7) */
#define PIC_COLOR       4221u
#define PIC_VIVID       4222u
#define PIC_PREV        4234u
#define PIC_NEXT        4235u
#define PIC_TYPE        4240u
#define PIC_STRENGTH    4241u
#define PIC_HI_SM       4242u               /* compact 44x24 "Hi" */
#define PIC_SH_SM       4243u               /* compact 44x24 "Sh" */
#define PIC_MID_SM      4244u               /* compact 44x24 "Mid" */
#define PIC_HINT_FIRST  4247u               /* INFO Add / Del / Full / Added */
#define PIC_HINT_LAST   4250u
#define PIC_BLANK       4226u               /* native t=1 blank stub */

/* Panel 129 footer ("Reset OK Hold" at 0x61020dc4/dd8/dec + duplicate reset icon at 0x61020e90) */
#define HINT_W0         0x61020dc4u
#define HINT_W1         0x61020dd8u
#define HINT_W2         0x61020decu
#define HINT_W3         0x61020e90u
#define HINT_STOCK_0    7475u
#define HINT_STOCK_1    7474u
#define HINT_STOCK_2    7476u

#define SAMPLE_BASE     0x61020c40u
#define SAMPLE_COUNT    8u
static const u16 sample_stock[SAMPLE_COUNT] = {4228, 4229, 4230, 4231, 4232, 4233, 4226, 4227};

#define VIVID_SIGN_BASE 0x61020cf8u
#define VIVID_SIGN_COUNT 3u
static const u16 vivid_sign_stock[VIVID_SIGN_COUNT] = {4107, 1132, 1120};

#define VIVID_DIGIT_BASE 0x61020d30u
#define VIVID_DIGIT_COUNT 6u
static const u16 vivid_digit_stock[VIVID_DIGIT_COUNT] = {1130, 1121, 1122, 1123, 1124, 1125};

static void word_swap(u32 addr, u32 stock, u32 repl, int on)
{
    volatile u32 *w = (volatile u32 *)addr;
    u32 v = *w;
    u32 want = on ? repl : stock;

    if (v != want) {
        if (v == stock || v == repl || v == PIC_BLANK || v == PIC_PREV || v == PIC_NEXT || v == PIC_TYPE ||
            v == PIC_STRENGTH || v == PIC_HI || v == PIC_SH || v == PIC_MID ||
            v == PIC_HI_SM || v == PIC_SH_SM || v == PIC_MID_SM ||
            (v >= PIC_HINT_FIRST && v <= PIC_HINT_LAST))
            *w = want;
    }
}

static void hint_footer(int state, u32 hint_pic)
{
    (void)hint_pic;
    if (state == LABELS_LOOK || state == LABELS_FAV) {
        word_swap(HINT_W0, HINT_STOCK_0, PIC_BLANK, 1);
        word_swap(HINT_W1, HINT_STOCK_1, PIC_BLANK, 1);
        word_swap(HINT_W2, HINT_STOCK_2, PIC_BLANK, 1);
        word_swap(HINT_W3, HINT_STOCK_0, PIC_BLANK, 1);
    } else {
        word_swap(HINT_W0, HINT_STOCK_0, HINT_STOCK_0, 0);
        word_swap(HINT_W1, HINT_STOCK_1, HINT_STOCK_1, 0);
        word_swap(HINT_W2, HINT_STOCK_2, HINT_STOCK_2, 0);
        word_swap(HINT_W3, HINT_STOCK_0, HINT_STOCK_0, 0);
    }
}

static void labels(int state, u32 hint_pic)
{
    u32 i, rear = PIC_COLOR, front = PIC_VIVID;
    int look_on = state != LABELS_STOCK;

    if ((state == LABELS_LOOK || state == LABELS_FAV) && drv_look_labels()) {
        rear = PIC_PREV;
        front = PIC_NEXT;
    } else if (state == LABELS_GRAIN && drv_look_grain_labels()) {
        rear = PIC_STRENGTH;                /* rear (sub) dial steps strength Off..High */
        front = PIC_TYPE;                   /* front (main) dial steps grain tile */
    } else if (state == LABELS_LEVEL) {
        rear = PIC_COLOR;
        front = drv_look_grain_labels() ? PIC_STRENGTH : PIC_VIVID;
    } else if (state == LABELS_VIVID) {
        rear = PIC_COLOR;
        front = PIC_VIVID;
    } else if (state == LABELS_CURVE) {
        int sm = drv_look_curve_labels();

        rear = sm ? PIC_HI_SM : PIC_HI;
        front = sm ? PIC_SH_SM : PIC_SH;
    } else if (state == LABELS_CURVE_MID) {
        int sm = drv_look_curve_labels();

        rear = sm ? PIC_MID_SM : PIC_MID;
        front = sm ? PIC_MID_SM : PIC_MID;
    }
    word_swap(LABEL_REAR_DIAL, PIC_COLOR, rear, look_on);
    word_swap(LABEL_FRONT_DIAL, PIC_VIVID, front, look_on);
    for (i = 0; i < SAMPLE_COUNT; i++)
        word_swap(SAMPLE_BASE + 16 * i, sample_stock[i], PIC_BLANK, look_on);
    for (i = 0; i < VIVID_SIGN_COUNT; i++)
        word_swap(VIVID_SIGN_BASE + 16 * i, vivid_sign_stock[i], PIC_BLANK, look_on);
    for (i = 0; i < VIVID_DIGIT_COUNT; i++)
        word_swap(VIVID_DIGIT_BASE + 16 * i, vivid_digit_stock[i], PIC_BLANK, look_on);
    hint_footer(state, hint_pic);
}

/* OpenVG 1.1 direct entries (identical to om5m2 fw 1.1) and E144 eglSwapBuffers wrapper */
static const struct {
    u32 addr;
    u8 bytes[8];
} fingerprint[] = {
    {0x613dab09, {0x93, 0x87, 0x82, 0x96, 0xcd, 0x55, 0xf6, 0x00}},   /* vgCreatePath */
    {0x613dab37, {0x87, 0x82, 0xcd, 0x29, 0xf6, 0x00, 0x04, 0xb0}},   /* vgClearPath */
    {0x613dabd5, {0x93, 0x87, 0x82, 0x96, 0xcd, 0x89, 0xf5, 0x00}},   /* vgAppendPathData */
    {0x613dacf8, {0x46, 0x0c, 0x83, 0xcd, 0x67, 0xf4, 0x00, 0x04}},   /* vgDrawPath */
    {0x613dab53, {0x82, 0xcd, 0x0e, 0xf6, 0x00, 0x04, 0xb0, 0x00}},   /* vgDestroyPath */
    {0x613dad41, {0xcd, 0x21, 0xf4, 0x00, 0x04, 0x00, 0xb0, 0x00}},   /* vgCreatePaint */
    {0x613dadc0, {0x87, 0x82, 0xcd, 0xa0, 0xf3, 0x00, 0x04, 0xb0}},   /* vgSetColor */
    {0x613dad89, {0x87, 0x82, 0xcd, 0xd7, 0xf3, 0x00, 0x04, 0xb0}},   /* vgSetPaint */
    {0x613dad5a, {0x82, 0xcd, 0x07, 0xf4, 0x00, 0x04, 0xb0, 0x00}},   /* vgDestroyPaint */
    {0x613da315, {0x87, 0x82, 0xcd, 0x4b, 0xfe, 0x00, 0x04, 0xb0}},   /* vgSeti */
    {0x613da331, {0x92, 0x87, 0x82, 0xcd, 0x2e, 0xfe, 0x00, 0x04}},   /* vgSetfv */
    {0x613da235, {0xcd, 0x2d, 0xff, 0x00, 0x04, 0xb0, 0x00, 0xc8}},   /* vgLoadIdentity */
    {0x613daad8, {0x93, 0x46, 0x08, 0x83, 0xf1, 0xd6, 0xcd, 0x84}},   /* vgClear */
    {0x613da2f9, {0x87, 0x82, 0xcd, 0x67, 0xfe, 0x00, 0x04, 0xb0}},   /* vgSetf */
    {C3D_SWAP,   {0xfc, 0xa0, 0x20, 0x5c, 0x56, 0x62, 0xfc, 0xa1}},   /* E144 eglSwapBuffers wrapper */
};

static u8 edp_installed;

int drv_edp_install(void)
{
    static const u8 c3d_stock[5] = {0x3c, 0x20, 0x18, 0x85, 0xf0};
    void *work;
    u32 i, k;
    int rc;

    if (edp_installed)
        return 0;
    for (i = 0; i < sizeof(fingerprint) / sizeof(fingerprint[0]); i++)
        for (k = 0; k < sizeof(fingerprint[0].bytes); k++)
            if (((const volatile u8 *)fingerprint[i].addr)[k] != fingerprint[i].bytes[k]) {
                log_printf(OMK_LOG_WARN, "look: editor: firmware code at %08x differs", fingerprint[i].addr);
                return 1;
            }
    work = mem_alloc(EDP_WORK_SIZE);
    if (!work)
        return 2;
    edp()[EDP_WORK] = (u32)work;
    rc = drv_code_jump(C3D_SITE, c3d_stock, (void *)drv_tramp_c3d);
    if (rc) {
        log_printf(OMK_LOG_WARN, "look: editor: C3D_SITE jump failed (%d)", rc);
        edp()[EDP_WORK] = 0;
        mem_free(work);
        return 3;
    }
    edp_installed = 1;
    return 0;
}

void drv_edp_look(u32 names, u32 index, u32 count)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_SEQ]++;
    e[EDP_NAMES] = names;
    e[EDP_INDEX] = (index & 0xffffu) | (count << 16);
    e[EDP_SEQ]++;
    drv_unlock(st);
}

void drv_edp_look_arts(u32 table)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_SEQ]++;
    e[EDP_ARTS] = table;
    e[EDP_SEQ]++;
    drv_unlock(st);
}

/* GUI task: entering 0x0202 or stepping a preset while inside 0x0202 */
void drv_edp_look_enter(u32 index, u32 count, u32 fav_heart, u32 hint_pic)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    e[EDP_INDEX] = (index & 0xffffu) | (count << 16);
    e[EDP_FAV] = (fav_heart & 3u) << 24;
    e[EDP_MODE] = EDP_LOOK;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(LABELS_LOOK, hint_pic);
}

void drv_edp_fav_enter(u32 entry, u32 count, u32 slot, u32 slots, const char *sum, u32 hint_pic)
{
    volatile u32 *e = edp();
    u8 b[4 * 6];
    u32 i, st;

    for (i = 0; i < sizeof(b); i++)
        b[i] = 0;
    if (sum) {
        for (i = 0; i < OMK_FAV_SUM - 1 && sum[i]; i++)
            b[i] = (u8)sum[i];
    }
    st = drv_lock();
    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    e[EDP_INDEX] = (e[EDP_INDEX] & 0xffffu) | (count << 16);
    e[EDP_FAV] = (entry & 0xffu) | ((slot & 0xffu) << 8) | ((slots & 0xffu) << 16);
    for (i = 0; i < 6; i++)
        e[EDP_FSUM + i] = b[4 * i] | ((u32)b[4 * i + 1] << 8) | ((u32)b[4 * i + 2] << 16) | ((u32)b[4 * i + 3] << 24);
    e[EDP_MODE] = EDP_LOOK_FAV;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(LABELS_FAV, hint_pic);
}

void drv_edp_level_enter(u32 filter, u32 level)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    e[EDP_VALUE] = (filter & 0xffu) | ((level & 0xffu) << 8);
    e[EDP_MODE] = EDP_LOOK_LEVEL;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(LABELS_LEVEL, 0);
}

void drv_edp_vivid_enter(const signed char *sat, u32 cur, u32 all, u32 mask, const u8 *angle, const u32 *rgba)
{
    volatile u32 *e = edp(), *l = edl();
    u32 i, w[3] = {0, 0, 0}, a[3] = {0, 0, 0}, st;

    for (i = 0; i < HUES; i++) {
        w[i / 4] |= (u32)(sat[i] + 5) << (8 * (i % 4));
        a[i / 4] |= (u32)angle[i] << (8 * (i % 4));
    }
    st = drv_lock();
    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    for (i = 0; i < 3; i++) {
        e[EDP_SAT + i] = w[i];
        l[EDL_ANGLE + i] = a[i];
    }
    for (i = 0; i < HUES; i++)
        l[EDL_RGBA + i] = rgba[i];
    l[EDL_MASK] = mask;
    e[EDP_CUR] = (cur & 0xffu) | ((all & 1u) << 8);
    e[EDP_MODE] = EDP_LOOK_VIVID;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(LABELS_VIVID, 0);
}

void drv_edp_curve_enter(const signed char *tone, u32 mid, const u8 *curve)
{
    volatile u32 *e = edp(), *l = edl();
    u32 i, st;

    st = drv_lock();
    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    e[EDP_VALUE] = (u32)(tone[2] + 7) | ((u32)(tone[1] + 7) << 8) | ((u32)(tone[0] + 7) << 16) | ((mid & 1u) << 24);
    for (i = 0; i < 16; i++)
        l[EDL_CURVE + i] = curve[4 * i] | ((u32)curve[4 * i + 1] << 8) |
                           ((u32)curve[4 * i + 2] << 16) | ((u32)curve[4 * i + 3] << 24);
    e[EDP_MODE] = EDP_LOOK_CURVE;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(mid ? LABELS_CURVE_MID : LABELS_CURVE, 0);
}

void drv_edp_grain_names(u32 names)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_SEQ]++;
    e[EDP_GNAMES] = names;
    e[EDP_SEQ]++;
    drv_unlock(st);
}

void drv_edp_grain_enter(u32 tile, u32 count, u32 level)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_ITEMS]++;
    e[EDP_SEQ]++;
    e[EDP_GVALUE] = (tile & 0xffu) | ((count & 0xffu) << 8) | ((level & 0xffu) << 16);
    e[EDP_MODE] = EDP_LOOK_GRAIN;
    e[EDP_SEQ]++;
    drv_unlock(st);
    labels(LABELS_GRAIN, 0);
}

void drv_edp_pages(u32 mask)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    e[EDP_SEQ]++;
    e[EDP_PAGES] = mask & 0x3fu;
    e[EDP_SEQ]++;
    drv_unlock(st);
}

/* GUI task: leaving 0x0202 via OK (RA_CC_EXIT_WRITE) */
void drv_edp_look_leave(void)
{
    volatile u32 *e = edp();
    u32 st = drv_lock();

    if (e[EDP_MODE] != EDP_OFF) {
        e[EDP_SEQ]++;
        e[EDP_MODE] = EDP_OFF;
        e[EDP_PAGES] = 0;
        e[EDP_SEQ]++;
    }
    drv_unlock(st);
    labels(LABELS_STOCK, 0);
}

#define DROP_TOLD_MS 5000u

void drv_edp_service(void)
{
    static u32 drop_seen, drop_ms, out_ticks;
    volatile u32 *e = edp();
    u32 mode = e[EDP_MODE], dropped = e[EDP_DROPPED], now;

    if (dropped != drop_seen) {
        now = omk_ms();
        if (!drop_ms || now - drop_ms >= DROP_TOLD_MS) {
            log_printf(OMK_LOG_WARN, "editor: %u points did not fit their paths since the last report (mode %u): "
                       "the drawing is incomplete", dropped - drop_seen, mode);
            drop_seen = dropped;
            drop_ms = now | 1;
        }
    }
    if (mode != EDP_OFF) {
        if (drv_gui_state() == GUI_CC_EDITOR) {
            out_ticks = 0;
        } else if (++out_ticks >= 3) {
            u32 st = drv_lock();

            if (e[EDP_MODE] != EDP_OFF) {
                e[EDP_SEQ]++;
                e[EDP_MODE] = EDP_OFF;
                e[EDP_PAGES] = 0;
                e[EDP_SEQ]++;
            }
            drv_unlock(st);
            mode = EDP_OFF;
            out_ticks = 0;
        }
    } else {
        out_ticks = 0;
    }
    if (mode == EDP_OFF)
        labels(LABELS_STOCK, 0);
}

void drv_edp_stats(u32 *items, u32 *renders, u32 *cpu, u32 *drawn, u32 *failed)
{
    volatile u32 *e = edp();

    if (items) *items = e[EDP_ITEMS];
    if (renders) *renders = e[EDP_RENDERS];
    if (cpu) *cpu = e[EDP_CPU];
    if (drawn) *drawn = e[EDP_DRAWN];
    if (failed) *failed = e[EDP_FAILED];
}

#ifdef OMK_DEBUG
void drv_edp_gaps(u32 *min, u32 *last, u32 *count)
{
    if (min) *min = 0;
    if (last) *last = 0;
    if (count) *count = 0;
}
#endif

/* ------------------------------------------------------------------------------------------------------------------
 * CPU 1 OpenVG 1.1 renderer (called from _drv_tramp_c3d in C3D_MAIN) */
u32 drv_vg_create_path(u32 format, u32 type, u32 scale, u32 bias, u32 seg_hint, u32 coord_hint, u32 caps);
void drv_vg_clear_path(u32 path, u32 caps);
void drv_vg_append(u32 path, u32 nseg, const u8 *seg, const void *data);
void drv_vg_draw_path(u32 path, u32 modes);
void drv_vg_destroy_path(u32 path);
u32 drv_vg_create_paint(void);
void drv_vg_set_color(u32 paint, u32 rgba);
void drv_vg_set_paint(u32 paint, u32 modes);
void drv_vg_destroy_paint(u32 paint);
void drv_vg_seti(u32 type, u32 value);
void drv_vg_setfv(u32 type, u32 count, const u32 *values);
void drv_vg_setf(u32 type, u32 value);
void drv_vg_load_identity(void);
void drv_vg_clear(u32 x, u32 y, u32 w, u32 h);
void drv_c3d_swap(void);

#define VG_MATRIX_MODE 0x1100
#define VG_MATRIX_PATH_USER_TO_SURFACE 0x1400
#define VG_FILL_RULE 0x1101
#define VG_EVEN_ODD 0x1900
#define VG_NON_ZERO 0x1901
#define VG_BLEND_MODE 0x1104
#define VG_BLEND_SRC_OVER 0x2001
#define VG_MASKING 0x1130
#define VG_SCISSORING 0x1131
#define VG_CLEAR_COLOR 0x1121
#define VG_PATH_DATATYPE_S_16 1
#define VG_PATH_CAPABILITY_ALL 0xfff
#define VG_STROKE_PATH 1
#define VG_FILL_PATH 2
#define VG_STROKE_LINE_WIDTH 0x1110
#define VG_STROKE_CAP_STYLE 0x1111
#define VG_CAP_BUTT 0x1700
#define VG_STROKE_JOIN_STYLE 0x1112
#define VG_JOIN_ROUND 0x1801
#define F_1     0x3f800000u
#define F_1_5   0x3fc00000u
#define F_2     0x40000000u
#define F_2_5   0x40200000u
#define F_3     0x40400000u
#define F_QUARTER 0x3e800000u
#define VG_MOVE_TO_ABS 2
#define VG_LINE_TO_ABS 4
#define VG_CLOSE_PATH 0

#define STEPS   EDP_STEPS
#define Q       4                           /* quarter pixels */
#define R_OUT   (112 * Q)
#define R_RING  (104 * Q)
#define R_IN    (95 * Q)
#define SECTORS 48
#define V_R0    (22 * Q)
#define V_STEP  32
#define V_FRAME_IN (104 * Q)
#define V_FRAME_OUT (112 * Q)
#define C_HALF  (100 * Q)
#define C_BACK  (C_HALF + 10 * Q)
#define CURVE_HALF (96 * Q)
#define CURVE_BACK (104 * Q)
#define NAV_LIFT   (12 * Q)
#define CANI_HEAD 64
#define ART_SURFACE (256 * Q)
#define ART_TOP 84
#define ART_LIFT (ART_TOP * Q - (ART_SURFACE / 2 - C_BACK))
#define LOOK_LINE_ART (-58 * Q + ART_LIFT)
#define LOOK_NONE 0x7fffffff
#define LOOK_HALF_W (112 * Q)
#define LOOK_HALF_H (46 * Q)
#define LOOK_TEXT_W 208
#define LOOK_CAP_S  2
#define LOOK_CAP_RGBA 0xb4b4b4ffu
#define LOOK_HEART_RGBA 0xe8505affu

typedef char look_line_is_cap_top[ART_SURFACE / 2 - LOOK_LINE_ART == CAP_TOP * Q ? 1 : -1];

static const u32 ring_tab[SECTORS] = {
    0xbfc640ffu, 0xc6c63fffu, 0xcdc73effu, 0xd4c73dffu, 0xdac83dffu, 0xe0c63cffu, 0xe0bd3cffu, 0xe0b33cffu,
    0xe0a93cffu, 0xe09f3cffu, 0xe0963cffu, 0xde883effu, 0xda7a42ffu, 0xd86c44ffu, 0xd45d48ffu, 0xd24f4affu,
    0xce4854ffu, 0xca4965ffu, 0xc74a75ffu, 0xc34b86ffu, 0xbf4b96ffu, 0xba4ca5ffu, 0xaa50aeffu, 0x9c52b6ffu,
    0x8c56beffu, 0x7e58c6ffu, 0x6e5ccfffu, 0x6467d0ffu, 0x5c75d0ffu, 0x5282d0ffu, 0x4a90d0ffu, 0x409dd0ffu,
    0x3da5c6ffu, 0x3ea7b2ffu, 0x40aa9dffu, 0x41ac89ffu, 0x43ae75ffu, 0x46b063ffu, 0x56b45dffu, 0x64b657ffu,
    0x74ba51ffu, 0x82bc4bffu, 0x92c045ffu, 0x9ac143ffu, 0xa2c243ffu, 0xa9c342ffu, 0xb1c441ffu, 0xb8c540ffu,
};
static const u8 filter_pos[9] = {0, 1, 2, 3, 7, 8, 4, 5, 6};
static const u16 level_r[4] = {0, 34 * Q, 67 * Q, 99 * Q};
static const u8 seg7[7][4] = {{1, 14, 7, 14}, {7, 14, 7, 7}, {7, 7, 7, 0}, {1, 0, 7, 0}, {1, 0, 1, 7}, {1, 7, 1, 14}, {1, 7, 7, 7}};
static const u8 digit7[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};

typedef struct {
    u32 path, paint, color;
    u8 *seg;
    s16 *xy;
    u32 ns, np, start;
    u32 dropped;
    s32 cx, cy;
    const volatile u32 *ring;
    s16 sin[EDP_SIN_N];
} pen;

static s32 sin_at(const pen *p, u32 a) { return edp_sin(p->sin, a); }
static s32 cos_at(const pen *p, u32 a) { return edp_cos(p->sin, a); }

static void put(pen *p, s32 x, s32 y)
{
    if (p->np >= MAX_PTS || p->ns >= MAX_SEG - 1) {
        p->dropped++;
        return;
    }
    p->seg[p->ns++] = p->start ? VG_MOVE_TO_ABS : VG_LINE_TO_ABS;
    p->start = 0;
    p->xy[2 * p->np] = (s16)x;
    p->xy[2 * p->np + 1] = (s16)y;
    p->np++;
}

static void end_sub(pen *p)
{
    if (!p->start && p->ns < MAX_SEG)
        p->seg[p->ns++] = VG_CLOSE_PATH;
    p->start = 1;
}

static void fill(pen *p, u32 rgba)
{
    end_sub(p);
    if (p->np >= 3) {
        drv_vg_clear_path(p->path, VG_PATH_CAPABILITY_ALL);
        drv_vg_append(p->path, p->ns, p->seg, p->xy);
        if (rgba != p->color)
            drv_vg_set_color(p->paint, rgba);
        p->color = rgba;
        drv_vg_draw_path(p->path, VG_FILL_PATH);
    }
    p->ns = p->np = 0;
}

static void stroke(pen *p, u32 rgba, u32 width)
{
    end_sub(p);
    if (p->np >= 2) {
        drv_vg_clear_path(p->path, VG_PATH_CAPABILITY_ALL);
        drv_vg_append(p->path, p->ns, p->seg, p->xy);
        if (rgba != p->color)
            drv_vg_set_color(p->paint, rgba);
        p->color = rgba;
        drv_vg_setf(VG_STROKE_LINE_WIDTH, width);
        drv_vg_draw_path(p->path, VG_STROKE_PATH);
    }
    p->ns = p->np = 0;
}

static void stroke_open(pen *p, u32 rgba, u32 width)
{
    p->start = 1;
    if (p->np >= 2) {
        drv_vg_clear_path(p->path, VG_PATH_CAPABILITY_ALL);
        drv_vg_append(p->path, p->ns, p->seg, p->xy);
        if (rgba != p->color)
            drv_vg_set_color(p->paint, rgba);
        p->color = rgba;
        drv_vg_setf(VG_STROKE_LINE_WIDTH, width);
        drv_vg_draw_path(p->path, VG_STROKE_PATH);
    }
    p->ns = p->np = 0;
}

static void polar(pen *p, s32 r, u32 a)
{
    put(p, p->cx + ((r * sin_at(p, a)) >> 14), p->cy + ((r * cos_at(p, a)) >> 14));
}

static void sector(pen *p, s32 r_in, s32 r_out, u32 a0, u32 a1)
{
    u32 a;

    for (a = a0; a <= a1; a++)
        polar(p, r_out, a);
    if (!r_in)
        put(p, p->cx, p->cy);
    else
        for (a = a1 + 1; a-- > a0;)
            polar(p, r_in, a);
    end_sub(p);
}

static void disc(pen *p, s32 r)
{
    u32 a;

    for (a = 0; a < STEPS; a += 3)
        polar(p, r, a);
    end_sub(p);
}

static void bar(pen *p, s32 r0, s32 r1, u32 a, s32 hw)
{
    s32 sx = sin_at(p, a), cy = cos_at(p, a);
    s32 x0 = p->cx + ((r0 * sx) >> 14), y0 = p->cy + ((r0 * cy) >> 14);
    s32 x1 = p->cx + ((r1 * sx) >> 14), y1 = p->cy + ((r1 * cy) >> 14);
    s32 nx = (hw * cy) >> 14, ny = -((hw * sx) >> 14);

    put(p, x0 + nx, y0 + ny);
    put(p, x1 + nx, y1 + ny);
    put(p, x1 - nx, y1 - ny);
    put(p, x0 - nx, y0 - ny);
    end_sub(p);
}

static s32 at_x(const pen *p, s32 r, u32 a) { return p->cx + ((r * sin_at(p, a)) >> 14); }
static s32 at_y(const pen *p, s32 r, u32 a) { return p->cy + ((r * cos_at(p, a)) >> 14); }

static void dot(pen *p, s32 x, s32 y, s32 r)
{
    u32 a;

    for (a = 0; a < STEPS; a += 12)
        put(p, x + ((r * sin_at(p, a)) >> 14), y + ((r * cos_at(p, a)) >> 14));
    end_sub(p);
}

static void line(pen *p, s32 x0, s32 y0, s32 x1, s32 y1)
{
    put(p, x0, y0);
    put(p, x1, y1);
    end_sub(p);
}

static void cross(pen *p, s32 x, s32 y, s32 r)
{
    line(p, x - r, y, x + r, y);
    line(p, x, y - r, x, y + r);
}

static void number(pen *p, s32 x, s32 y, s32 v)
{
    const volatile u8 *sg = (const volatile u8 *)((u32)seg7 + UNCACHED);
    const volatile u8 *dg = (const volatile u8 *)((u32)digit7 + UNCACHED);
    u32 m, i;

    if (v >= 0) {
        s32 dy = v ? 7 * Q : 9 * Q;

        line(p, x + Q, y + dy, x + 7 * Q, y + dy);
        line(p, x + 4 * Q, y + dy - 3 * Q, x + 4 * Q, y + dy + 3 * Q);
    }
    if (v <= 0)
        line(p, x + Q, y + (v ? 7 : 3) * Q, x + 7 * Q, y + (v ? 7 : 3) * Q);
    m = dg[v < 0 ? -v : v];
    x += 10 * Q;
    for (i = 0; i < 7; i++)
        if (m & (1u << i))
            line(p, x + sg[4 * i] * Q, y + sg[4 * i + 1] * Q, x + sg[4 * i + 2] * Q, y + sg[4 * i + 3] * Q);
}

static u32 dim(u32 rgba, u32 k)
{
    return (((rgba >> 24) * k >> 8) << 24) | ((((rgba >> 16) & 0xffu) * k >> 8) << 16) |
           ((((rgba >> 8) & 0xffu) * k >> 8) << 8) | (rgba & 0xffu);
}

static void rect(pen *p, s32 x, s32 y, s32 hw, s32 hh)
{
    put(p, x - hw, y - hh);
    put(p, x + hw, y - hh);
    put(p, x + hw, y + hh);
    put(p, x - hw, y + hh);
    end_sub(p);
}

/* font5: Glyphs 0x20..0x7E of the classic 5x7 font of the Adafruit GFX Library (glcdfont.c),
 * BSD 2-Clause, Copyright (c) 2012 Adafruit Industries; see NOTICE (OMKit/NOTICE). */
static const u8 font5[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5f, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7f, 0x14, 0x7f, 0x14},
    {0x24, 0x2a, 0x7f, 0x2a, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x36, 0x49, 0x56, 0x20, 0x50}, {0x00, 0x08, 0x07, 0x03, 0x00},
    {0x00, 0x1c, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1c, 0x00}, {0x2a, 0x1c, 0x7f, 0x1c, 0x2a}, {0x08, 0x08, 0x3e, 0x08, 0x08},
    {0x00, 0x80, 0x70, 0x30, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x00, 0x60, 0x60, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00}, {0x72, 0x49, 0x49, 0x49, 0x46}, {0x21, 0x41, 0x49, 0x4d, 0x33},
    {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3c, 0x4a, 0x49, 0x49, 0x31}, {0x41, 0x21, 0x11, 0x09, 0x07},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x46, 0x49, 0x49, 0x29, 0x1e}, {0x00, 0x00, 0x14, 0x00, 0x00}, {0x00, 0x40, 0x34, 0x00, 0x00},
    {0x00, 0x08, 0x14, 0x22, 0x41}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x59, 0x09, 0x06},
    {0x3e, 0x41, 0x5d, 0x59, 0x4e}, {0x7c, 0x12, 0x11, 0x12, 0x7c}, {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
    {0x7f, 0x41, 0x41, 0x41, 0x3e}, {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x09, 0x09, 0x09, 0x01}, {0x3e, 0x41, 0x41, 0x51, 0x73},
    {0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41},
    {0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x1c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
    {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e}, {0x7f, 0x09, 0x19, 0x29, 0x46}, {0x26, 0x49, 0x49, 0x49, 0x32},
    {0x03, 0x01, 0x7f, 0x01, 0x03}, {0x3f, 0x40, 0x40, 0x40, 0x3f}, {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f},
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x03, 0x04, 0x78, 0x04, 0x03}, {0x61, 0x59, 0x49, 0x4d, 0x43}, {0x00, 0x7f, 0x41, 0x41, 0x41},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x41, 0x7f}, {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},
    {0x00, 0x03, 0x07, 0x08, 0x00}, {0x20, 0x54, 0x54, 0x78, 0x40}, {0x7f, 0x28, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x28},
    {0x38, 0x44, 0x44, 0x28, 0x7f}, {0x38, 0x54, 0x54, 0x54, 0x18}, {0x00, 0x08, 0x7e, 0x09, 0x02}, {0x18, 0xa4, 0xa4, 0x9c, 0x78},
    {0x7f, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7d, 0x40, 0x00}, {0x20, 0x40, 0x40, 0x3d, 0x00}, {0x7f, 0x10, 0x28, 0x44, 0x00},
    {0x00, 0x41, 0x7f, 0x40, 0x00}, {0x7c, 0x04, 0x78, 0x04, 0x78}, {0x7c, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},
    {0xfc, 0x18, 0x24, 0x24, 0x18}, {0x18, 0x24, 0x24, 0x18, 0xfc}, {0x7c, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x24},
    {0x04, 0x04, 0x3f, 0x44, 0x24}, {0x3c, 0x40, 0x40, 0x20, 0x7c}, {0x1c, 0x20, 0x40, 0x20, 0x1c}, {0x3c, 0x40, 0x30, 0x40, 0x3c},
    {0x44, 0x28, 0x10, 0x28, 0x44}, {0x4c, 0x90, 0x90, 0x90, 0x7c}, {0x44, 0x64, 0x54, 0x4c, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00},
    {0x00, 0x00, 0x77, 0x00, 0x00}, {0x00, 0x41, 0x36, 0x08, 0x00}, {0x02, 0x01, 0x02, 0x04, 0x02},
};
static const u8 no_presets[] = "no presets";

static u32 text_len(const volatile u8 *t, u32 max)
{
    u32 n = 0;

    while (n < max && t[n])
        n++;
    return n;
}

static void glyph(pen *p, const volatile u8 *cols, u32 n, s32 x, s32 y, s32 s, u32 rgba)
{
    s32 x0, top, bottom;
    u32 col, bits, row, r0;

    for (col = 0; col < n; col++) {
        bits = cols[col];
        x0 = x + (s32)col * s * Q;
        for (row = 0; row < 8;) {
            if (!(bits >> row & 1)) {
                row++;
                continue;
            }
            for (r0 = row; row < 8 && bits >> row & 1; row++)
                ;
            if (p->np + 4 > MAX_PTS || p->ns + 5 > MAX_SEG)
                fill(p, rgba);
            top = y - (s32)r0 * s * Q;
            bottom = y - (s32)row * s * Q;
            put(p, x0, top);
            put(p, x0 + s * Q, top);
            put(p, x0 + s * Q, bottom);
            put(p, x0, bottom);
            end_sub(p);
        }
    }
}

static void text(pen *p, const volatile u8 *t, u32 n, s32 cx, s32 y, s32 s, u32 rgba)
{
    const volatile u8 *f = (const volatile u8 *)((u32)font5 + UNCACHED);
    s32 x = cx - ((s32)(6 * n) - 1) * s * Q / 2;
    u32 i, c;

    for (i = 0; i < n; i++, x += 6 * s * Q) {
        c = t[i];
        if (c < 32 || c > 126)
            c = '?';
        glyph(p, f + (c - 32) * 5, 5, x, y, s, rgba);
    }
    fill(p, rgba);
}

static void draw_art(pen *p, u32 art, s32 lift)
{
    const volatile u8 *b = (const volatile u8 *)art;
    u32 count = b[8] | b[9] << 8, r, o = CANI_HEAD, op, caps, rgba, width, nseg, npts, i;
    s32 dx = p->cx - (s32)(b[4] | b[5] << 8) * Q / 2, dy = p->cy - (s32)(b[6] | b[7] << 8) * Q / 2 + lift;
    const volatile u8 *seg;
    const volatile u8 *xy;

    for (r = 0; r < count; r++, o += 16 + ((nseg + 3) & ~3u) + 4 * npts) {
        op = b[o];
        caps = b[o + 1];
        rgba = (u32)b[o + 4] | (u32)b[o + 5] << 8 | (u32)b[o + 6] << 16 | (u32)b[o + 7] << 24;
        width = (u32)b[o + 8] | (u32)b[o + 9] << 8 | (u32)b[o + 10] << 16 | (u32)b[o + 11] << 24;
        nseg = b[o + 12] | b[o + 13] << 8;
        npts = b[o + 14] | b[o + 15] << 8;
        if (nseg > MAX_SEG || npts > MAX_PTS)
            return;
        seg = b + o + 16;
        xy = seg + ((nseg + 3) & ~3u);
        for (i = 0; i < nseg; i++)
            p->seg[i] = seg[i];
        for (i = 0; i < npts; i++) {
            p->xy[2 * i] = (s16)((s32)(s16)(xy[4 * i] | xy[4 * i + 1] << 8) + dx);
            p->xy[2 * i + 1] = (s16)((s32)(s16)(xy[4 * i + 2] | xy[4 * i + 3] << 8) + dy);
        }
        p->ns = nseg;
        p->np = npts;
        p->start = 1;
        if (op == 3) {
            drv_vg_seti(VG_STROKE_CAP_STYLE, VG_CAP_BUTT + (caps < 3 ? caps : 0));
            stroke(p, rgba, width);
            drv_vg_seti(VG_STROKE_CAP_STYLE, VG_CAP_BUTT);
        } else if (op == 2) {
            drv_vg_seti(VG_FILL_RULE, VG_EVEN_ODD);
            fill(p, rgba);
            drv_vg_seti(VG_FILL_RULE, VG_NON_ZERO);
        } else {
            fill(p, rgba);
        }
    }
}

static s32 look_card(pen *p, u32 names, u32 index, u32 count, u32 arts)
{
    const volatile u8 *t;
    u32 n, art = 0;
    s32 s, cy = p->cy + C_BACK - LOOK_HALF_H;

    if (arts && names && index < count)
        art = ((const volatile u32 *)arts)[index];
    if (art) {
        draw_art(p, art, ART_LIFT);
        return p->cy + LOOK_LINE_ART;
    }
    rect(p, p->cx, cy, LOOK_HALF_W, LOOK_HALF_H);
    fill(p, 0x5a5a5ae8u);
    put(p, p->cx - LOOK_HALF_W, cy - LOOK_HALF_H);
    put(p, p->cx + LOOK_HALF_W, cy - LOOK_HALF_H);
    put(p, p->cx + LOOK_HALF_W, cy + LOOK_HALF_H);
    put(p, p->cx - LOOK_HALF_W, cy + LOOK_HALF_H);
    end_sub(p);
    stroke(p, 0x9a9a9aff, F_1_5);
    if (!names || !count || index >= count) {
        text(p, (const volatile u8 *)((u32)no_presets + UNCACHED), sizeof(no_presets) - 1, p->cx, cy + 8 * Q, 2,
             0xf0f0f0ffu);
        return LOOK_NONE;
    }
    t = (const volatile u8 *)(names + LOOK_NAME * index);
    n = text_len(t, LOOK_NAME - 1);
    s = 12 * (s32)n - 2 <= LOOK_TEXT_W ? 2 : 1;
    text(p, t, n, p->cx, cy + (s == 2 ? 7 : 4) * Q, s, 0xf8f8f8ffu);
    return p->cy + LOOK_LINE_ART;
}

static void sign10(pen *p, const volatile u16 *cols, u32 n, s32 x, s32 y, u32 rgba)
{
    u32 col, bits, row, r0;

    for (col = 0; col < n; col++) {
        bits = cols[col];
        for (row = 0; row < CAP_H;) {
            if (!(bits >> row & 1)) {
                row++;
                continue;
            }
            for (r0 = row; row < CAP_H && bits >> row & 1; row++)
                ;
            if (p->np + 4 > MAX_PTS || p->ns + 5 > MAX_SEG)
                fill(p, rgba);
            put(p, x + (s32)col * Q, y - (s32)r0 * Q);
            put(p, x + (s32)(col + 1) * Q, y - (s32)r0 * Q);
            put(p, x + (s32)(col + 1) * Q, y - (s32)row * Q);
            put(p, x + (s32)col * Q, y - (s32)row * Q);
            end_sub(p);
        }
    }
}

static void counter(pen *p, const u8 *t, u32 n, s32 cx, s32 y, u32 heart)
{
    const volatile u16 *g = (const volatile u16 *)((u32)cap_glyphs + UNCACHED);
    const volatile u16 *h = (const volatile u16 *)((u32)cap_heart + UNCACHED);
    s32 x = (cx / Q - (s32)cap_width(t, n, heart) / 2) * Q;
    u32 i;
    int s;

    if (heart) {
        sign10(p, h + (heart - 1) * CAP_HEART_W, CAP_HEART_W, x, y, heart == 2 ? LOOK_HEART_RGBA : LOOK_CAP_RGBA);
        fill(p, heart == 2 ? LOOK_HEART_RGBA : LOOK_CAP_RGBA);
        x += (CAP_HEART_W + CAP_HEART_GAP) * Q;
    }
    for (i = 0; i < n; i++)
        if ((s = cap_sign(t[i])) >= 0)
            sign10(p, g + s * CAP_W, CAP_W, x + (s32)cap_x(t, n, i, 0) * Q, y, LOOK_CAP_RGBA);
    fill(p, LOOK_CAP_RGBA);
}

static void draw_look(pen *p, u32 names, u32 index, u32 count, u32 arts, u32 heart)
{
    u8 num[24];
    s32 y = look_card(p, names, index, count, arts);

    if (y == LOOK_NONE)
        return;
    counter(p, num, cap_text(num, index + 1, count), p->cx, y, heart);
}

#define FAV_LINE_MAX 40
static void draw_look_fav(pen *p, u32 names, u32 count, u32 arts, u32 fav, const u32 *sumw)
{
    u8 linebuf[FAV_LINE_MAX];
    u32 n = (fav >> 8) & 0xffu, slots = (fav >> 16) & 0xffu, k, i, c, max;
    s32 y = p->cy + LOOK_LINE_ART;

    if (n) {
        y = look_card(p, names, fav & 0xffu, count, arts);
        if (y == LOOK_NONE)
            y = p->cy + LOOK_LINE_ART;
    }
    k = cap_text(linebuf, n, slots);
    counter(p, linebuf, k, p->cx, y, n ? 2 : 1);
    max = (u32)(p->cx * 2 / Q / LOOK_CAP_S + 1) / 6;
    if (max > FAV_LINE_MAX)
        max = FAV_LINE_MAX;
    for (i = 0; n && i < OMK_FAV_SUM - 1 && i < max && (c = (sumw[i / 4] >> (8 * (i % 4))) & 0xffu) != 0; i++)
        linebuf[i] = (u8)c;
    if (i)
        text(p, linebuf, i, p->cx, y - CAP_SUM_PITCH * Q, LOOK_CAP_S, LOOK_CAP_RGBA);
}

static void draw_level(pen *p, u32 filter, u32 level)
{
    u32 k, a;
    s32 r, x, y, saved_cy = p->cy;
    const volatile u8 *pos = (const volatile u8 *)((u32)filter_pos + UNCACHED);
    const volatile u16 *lr = (const volatile u16 *)((u32)level_r + UNCACHED);

    p->cy += NAV_LIFT;
    a = filter <= 8 ? pos[filter] * 16u : 0;
    r = level <= 3 ? lr[level] : lr[3];
    disc(p, R_OUT);
    fill(p, 0x262626f0u);
    if (filter) {
        for (k = 0; k < SECTORS; k += 2) {
            sector(p, 0, R_IN + Q, 3 * k, 3 * k + 7);
            fill(p, dim(p->ring[k], 150));
        }
    } else {
        disc(p, R_IN + Q);
        fill(p, 0x202020ffu);
    }
    for (k = 8; k > 0; k--) {
        disc(p, R_IN / 8 * k);
        fill(p, 0x1a1a1824u);
    }
    for (k = 0; k < SECTORS; k++) {
        sector(p, R_IN, R_RING, 3 * k, 3 * k + 4);
        fill(p, p->ring[k]);
    }
    for (k = 1; k < 9; k++)
        bar(p, R_IN - 5 * Q, R_IN - Q, 16 * k, Q / 2);
    fill(p, 0x00000060u);
    disc(p, lr[1]);
    disc(p, lr[2]);
    stroke(p, 0xffffff28u, F_1);
    if (level == 1 || level == 2) {
        disc(p, r);
        stroke(p, level == 2 ? 0xffffffd0u : 0xb0b0b0d0u, F_1_5);
    }
    bar(p, 0, R_RING, 0, 2 * Q);
    fill(p, 0x9a9a9ac0u);
    bar(p, 0, R_RING, a, 4 * Q);
    fill(p, 0x707070ffu);
    bar(p, 0, R_RING - Q, a, 3 * Q);
    fill(p, 0x181818ffu);
    for (k = 1; k <= 3; k++) {
        x = p->cx + ((lr[k] * sin_at(p, a)) >> 14);
        y = p->cy + ((lr[k] * cos_at(p, a)) >> 14);
        rect(p, x, y, 3 * Q / 2, 3 * Q / 2);
    }
    fill(p, 0xa0a0a0ffu);
    x = p->cx + ((r * sin_at(p, a)) >> 14);
    y = p->cy + ((r * cos_at(p, a)) >> 14);
    rect(p, x, y, 9 * Q, 3 * Q);
    rect(p, x, y, 3 * Q, 9 * Q);
    fill(p, 0x202020ffu);
    rect(p, x, y, 8 * Q, 3 * Q / 2);
    rect(p, x, y, 3 * Q / 2, 8 * Q);
    fill(p, 0xf0f0f0ffu);
    p->cy = saved_cy;
}

static void draw_look_vivid(pen *p, const u8 *sat, u32 cur, u32 all, u32 mask, const u8 *ang, const u32 *rgba)
{
    u8 ord[HUES], s[HUES];
    u32 i, j, k, b;
    s32 r, x0, y0, saved_cy = p->cy;

    p->cy += NAV_LIFT;

    for (i = 0; i < HUES; i++) {
        ord[i] = (u8)i;
        s[i] = (mask >> i & 1u) ? sat[i] : 5;
    }
    for (i = 1; i < HUES; i++)
        for (j = i; j > 0 && ang[ord[j - 1]] > ang[ord[j]]; j--) {
            k = ord[j];
            ord[j] = ord[j - 1];
            ord[j - 1] = (u8)k;
        }
    disc(p, R_OUT);
    fill(p, 0x262626f0u);
    for (k = 0; k < SECTORS; k++) {
        sector(p, V_FRAME_IN, V_FRAME_OUT, 3 * k, 3 * k + 4);
        fill(p, p->ring[k]);
    }
    disc(p, V_FRAME_IN);
    fill(p, 0x202020ffu);
    for (i = 6; i > 0; i--) {
        disc(p, V_FRAME_IN / 6 * i);
        fill(p, 0x1a1a1828u);
    }
    disc(p, V_R0);
    fill(p, 0x6a6a6aff);
    disc(p, V_R0 + 5 * V_STEP);
    disc(p, V_R0 + 10 * V_STEP);
    stroke(p, 0xffffff40u, F_1);
    for (i = 0; i < HUES; i++)
        if (mask >> i & 1u)
            bar(p, V_R0, V_FRAME_IN, ang[i], Q / 2);
    fill(p, 0xffffff20u);
    for (i = 0; i < HUES; i++)
        polar(p, V_R0 + V_STEP * s[ord[i]], ang[ord[i]]);
    end_sub(p);
    fill(p, 0xd8d8d8a0u);
    for (i = 0; i < HUES; i++)
        polar(p, V_R0 + V_STEP * s[ord[i]], ang[ord[i]]);
    stroke(p, all ? 0xf0e020ffu : 0x101010ffu, all ? F_2_5 : F_1_5);
    if (all) {
        cur = HUES;
        for (i = 0; i < HUES; i++)
            if (mask >> i & 1u) {
                r = V_R0 + V_STEP * s[i];
                dot(p, at_x(p, r, ang[i]), at_y(p, r, ang[i]), 6 * Q);
            }
        fill(p, 0xf0e020ffu);
    }
    if (cur < HUES && (mask >> cur & 1u)) {
        for (b = 0; b <= 10; b++)
            dot(p, at_x(p, V_R0 + V_STEP * b, ang[cur]), at_y(p, V_R0 + V_STEP * b, ang[cur]), 3 * Q / 4);
        fill(p, 0xe0e0e0ffu);
    }
    for (i = 0; i < HUES; i++) {
        r = V_R0 + V_STEP * s[i];
        dot(p, at_x(p, r, ang[i]), at_y(p, r, ang[i]), 4 * Q);
    }
    fill(p, 0x101010ffu);
    for (i = 0; i < HUES; i++) {
        r = V_R0 + V_STEP * s[i];
        dot(p, at_x(p, r, ang[i]), at_y(p, r, ang[i]), 3 * Q);
        fill(p, (mask >> i & 1u) ? (rgba[i] | 0xffu) : (dim(rgba[i], 110) | 0xffu));
    }
    if (cur < HUES && (mask >> cur & 1u)) {
        r = V_R0 + V_STEP * s[cur];
        x0 = at_x(p, r, ang[cur]);
        y0 = at_y(p, r, ang[cur]);
        dot(p, x0, y0, 7 * Q);
        fill(p, 0xf0e020ffu);
        dot(p, x0, y0, 6 * Q);
        fill(p, 0x101010ffu);
        dot(p, x0, y0, 5 * Q);
        fill(p, rgba[cur] | 0xffu);
    }
    p->cy = saved_cy;
}

static void draw_look_curve(pen *p, s32 hi, s32 md, s32 sh, u32 mid, const u8 *c)
{
    s32 saved_cy = p->cy;
    s32 x0, y0, x1, y1;
    s32 px[3], py[3], d[3], i, k, q, ny;

    p->cy += NAV_LIFT;
    x0 = p->cx - CURVE_HALF;
    y0 = p->cy - CURVE_HALF;
    x1 = p->cx + CURVE_HALF;
    y1 = p->cy + CURVE_HALF;
    d[0] = sh;
    d[1] = md;
    d[2] = hi;
    rect(p, p->cx, p->cy, CURVE_BACK, CURVE_BACK);
    fill(p, 0x181818e0u);
    put(p, x0, y0);
    put(p, x1, y0);
    put(p, x1, y1);
    put(p, x0, y1);
    end_sub(p);
    stroke(p, 0x9a9a9aff, F_1_5);
    line(p, p->cx, y0, p->cx, y1);
    line(p, x0, p->cy, x1, p->cy);
    stroke(p, 0x6a6a6aff, F_1);
    line(p, x0, y0, x1, y1);
    stroke(p, 0xffffff40u, F_1);
    for (k = 0; k < 64; k++)
        put(p, x0 + 2 * CURVE_HALF * k / 63, y0 + 2 * CURVE_HALF * (s32)c[k] / 255);
    stroke_open(p, 0xf0f0f0ffu, F_2);
    for (i = 0; i < 3; i++) {
        q = 63 * (i + 1);
        k = q / 4;
        px[i] = x0 + CURVE_HALF * (i + 1) / 2;
        py[i] = y0 + 2 * CURVE_HALF * ((s32)c[k] * (4 - q % 4) + (s32)c[k < 63 ? k + 1 : 63] * (q % 4)) / (4 * 255);
    }
    for (i = 0; i < 3; i++)
        if ((i == 1) == !!mid)
            cross(p, px[i], py[i], 7 * Q);
    stroke(p, 0x101010ffu, F_3);
    for (i = 0; i < 3; i++)
        if ((i == 1) == !!mid)
            cross(p, px[i], py[i], 6 * Q);
    stroke(p, 0xf0f0f0ffu, F_1_5);
    for (i = 0; i < 3; i++) {
        ny = py[i] + 8 * Q;
        if (ny > y1 - 18 * Q)
            ny = py[i] - 22 * Q;
        rect(p, px[i] + 4 * Q + 9 * Q, ny + 7 * Q, 11 * Q, 9 * Q);
        fill(p, 0x000000a0u);
        number(p, px[i] + 4 * Q, ny, d[i]);
        stroke(p, (i == 1) == !!mid ? 0xf0f0f0ffu : 0x9a9a9aff, F_1_5);
    }
    p->cy = saved_cy;
}

/* Grain cassette (EDP_LOOK_GRAIN): same position as presets' cassette, split 2/3 : 1/3 with tile name on top and
 * 4 square pictograms Off / Low / Med / High below; "n / N" counter underneath. All .rodata tables read uncached. */
#define GR_X0 20
#define GR_Y0 84
#define GR_X1 236
#define GR_Y1 180
#define GR_SPLIT 148
#define GR_SQ 22
#define GR_SQ_Y 153
#define GR_DOTS 24
static const u8 gr_sq_x[4] = {36, 90, 143, 197};
static const u8 gr_dots[GR_DOTS][2] = {
    {8, 10}, {19, 2}, {17, 18}, {1, 2}, {5, 18}, {17, 9}, {12, 2}, {12, 14}, {6, 4}, {3, 9}, {4, 13}, {11, 6},
    {17, 14}, {2, 16}, {7, 1}, {14, 17}, {14, 5}, {18, 5}, {15, 1}, {8, 18}, {12, 11}, {8, 13}, {8, 7}, {1, 5}};
static const u8 gr_ndots[4] = {0, 6, 13, 24};
static const u8 none_name[] = "NONE";

static void box(pen *p, s32 x0, s32 y0, s32 x1, s32 y1)
{
    s32 dx = p->cx - ART_SURFACE / 2, dy = p->cy - ART_SURFACE / 2 + ART_LIFT;

    put(p, dx + x0 * Q, dy + (256 - y0) * Q);
    put(p, dx + x1 * Q, dy + (256 - y0) * Q);
    put(p, dx + x1 * Q, dy + (256 - y1) * Q);
    put(p, dx + x0 * Q, dy + (256 - y1) * Q);
    end_sub(p);
}

static void text_at(pen *p, const volatile u8 *t, u32 n, s32 x, s32 y, s32 s, u32 rgba)
{
    s32 dx = p->cx - ART_SURFACE / 2, dy = p->cy - ART_SURFACE / 2 + ART_LIFT;

    text(p, t, n, dx + x * Q + ((s32)(6 * n) - 1) * s * Q / 2, dy + (256 - y) * Q, s, rgba);
}

static void draw_look_grain(pen *p, u32 names, u32 tile, u32 count, u32 level)
{
    const volatile u8 *sx = (const volatile u8 *)((u32)gr_sq_x + UNCACHED);
    const volatile u8 *dots = (const volatile u8 *)((u32)gr_dots + UNCACHED);
    const volatile u8 *nd = (const volatile u8 *)((u32)gr_ndots + UNCACHED);
    const volatile u8 *t;
    u8 name[LOOK_NAME], num[24];
    u32 k, i, n, c;
    s32 s, x, y;

    box(p, GR_X0, GR_Y0, GR_X1, GR_Y1);
    fill(p, 0x101418ffu);
    box(p, GR_X0 + 1, GR_Y0 + 1, GR_X1 - 1, GR_SPLIT);
    fill(p, 0x3a3f46ffu);
    box(p, GR_X0 + 1, GR_Y0 + 1, GR_X1 - 1, GR_Y0 + 3);
    fill(p, 0x808287ffu);
    box(p, GR_X0 + 1, GR_SPLIT + 1, GR_X1 - 1, GR_Y1 - 1);
    fill(p, 0x24272bffu);

    if (level < 4)
        box(p, sx[level] - 3, GR_SQ_Y - 3, sx[level] + GR_SQ + 3, GR_SQ_Y + GR_SQ + 3);
    fill(p, 0xf0e020ffu);
    for (k = 0; k < 4; k++)
        box(p, sx[k] - 1, GR_SQ_Y - 1, sx[k] + GR_SQ + 1, GR_SQ_Y + GR_SQ + 1);
    fill(p, 0x6a6e74ffu);
    if (level < 4) {
        box(p, sx[level] - 1, GR_SQ_Y - 1, sx[level] + GR_SQ + 1, GR_SQ_Y + GR_SQ + 1);
        fill(p, 0x101418ffu);
    }
    for (k = 0; k < 4; k++)
        box(p, sx[k], GR_SQ_Y, sx[k] + GR_SQ, GR_SQ_Y + GR_SQ);
    fill(p, 0xd8d6d0ffu);

    for (i = 0; i < 7; i++)
        box(p, sx[0] + 4 + 2 * (s32)i, GR_SQ_Y + 16 - 2 * (s32)i, sx[0] + 6 + 2 * (s32)i, GR_SQ_Y + 18 - 2 * (s32)i);
    for (k = 1; k < 4; k++)
        for (i = 0; i < nd[k]; i++)
            box(p, sx[k] + dots[2 * i], GR_SQ_Y + dots[2 * i + 1], sx[k] + dots[2 * i] + 2, GR_SQ_Y + dots[2 * i + 1] + 2);
    fill(p, 0x2a2a2affu);

    if (names && tile < count) {
        t = (const volatile u8 *)(names + LOOK_NAME * tile);
        for (n = 0; n < LOOK_NAME - 1 && t[n]; n++) {
            c = t[n];
            name[n] = (u8)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
        }
    } else {
        for (n = 0; n < sizeof(none_name) - 1; n++)
            name[n] = ((const volatile u8 *)((u32)none_name + UNCACHED))[n];
    }
    s = 12 * (s32)n - 2 <= GR_X1 - GR_X0 - 26 ? 2 : 1;
    x = 128 - ((s32)(6 * n) - 1) * s / 2;
    y = GR_Y0 + 1 + (GR_SPLIT - GR_Y0 - 1 - 7 * s) / 2;
    text_at(p, name, n, x, y, s, 0xf0f0f0ffu);
    if (count && tile < count)
        counter(p, num, cap_text(num, tile + 1, count), p->cx, p->cy + LOOK_LINE_ART, 0);
}

static const u8 nav_lbl[6][3] = {
    {'F', 'A', 'V'}, {'P', 'R', 'E'}, {'C', 'L', 'R'},
    {'V', 'I', 'V'}, {'C', 'R', 'V'}, {'G', 'R', 'N'},
};

static void draw_nav_bar(pen *p, u32 mode, u32 pages)
{
    const volatile u8 *lbl = (const volatile u8 *)((u32)nav_lbl + UNCACHED);
    u8 tabs[6];
    u32 active = 1, n = 0, active_pos = 0, i;
    s32 bar_cy = 11 * Q, hw = 20 * Q, hh = 8 * Q, step = 44 * Q, x0, tx, cx_l, cx_r;

    if (mode == EDP_LOOK_FAV)
        active = 0;
    else if (mode == EDP_LOOK)
        active = 1;
    else if (mode == EDP_LOOK_LEVEL)
        active = 2;
    else if (mode == EDP_LOOK_VIVID)
        active = 3;
    else if (mode == EDP_LOOK_CURVE)
        active = 4;
    else if (mode == EDP_LOOK_GRAIN)
        active = 5;

    pages = (pages & 0x3fu) | (1u << active);
    for (i = 0; i < 6; i++) {
        if (pages & (1u << i)) {
            if (i == active)
                active_pos = n;
            tabs[n++] = (u8)i;
        }
    }

    x0 = p->cx - (s32)(n - 1) * step / 2;
    for (i = 0; i < n; i++) {
        tx = x0 + (s32)i * step;
        if (i == active_pos) {
            rect(p, tx, bar_cy, hw + Q, hh + Q);
            fill(p, 0x101418e8u);
            rect(p, tx, bar_cy, hw, hh);
            fill(p, 0xf0e020ffu);
            text(p, lbl + tabs[i] * 3, 3, tx, bar_cy + 4 * Q, 1, 0x101418ffu);
        } else {
            rect(p, tx, bar_cy, hw + Q, hh + Q);
            fill(p, 0x606670d8u);
            rect(p, tx, bar_cy, hw, hh);
            fill(p, 0x161a20d8u);
            text(p, lbl + tabs[i] * 3, 3, tx, bar_cy + 4 * Q, 1, 0xd4d8deffu);
        }
    }
    if (n > 1) {
        if (active_pos > 0) {
            cx_l = x0 - hw - 8 * Q;
            put(p, cx_l, bar_cy + 3 * Q);
            put(p, cx_l - 3 * Q, bar_cy - 2 * Q);
            put(p, cx_l + 3 * Q, bar_cy - 2 * Q);
            end_sub(p);
            fill(p, 0xc0c4ccffu);
        }
        if (active_pos + 1 < n) {
            cx_r = x0 + (s32)(n - 1) * step + hw + 8 * Q;
            put(p, cx_r - 3 * Q, bar_cy + 2 * Q);
            put(p, cx_r + 3 * Q, bar_cy + 2 * Q);
            put(p, cx_r, bar_cy - 3 * Q);
            end_sub(p);
            fill(p, 0xc0c4ccffu);
        }
    }
}

/* From _drv_tramp_c3d on CPU 1. Returns 1 when our frame was drawn and swapped, 0 to run stock Color Creator. */
int drv_edp_draw(void)
{
    volatile u32 *e = edp();
    volatile u32 *l = edl();
    u32 s, mode = EDP_OFF, names = 0, index = 0, arts = 0, gnames = 0, gvalue = 0, work = 0;
    u32 val = 0, cur = 0, fav = 0, pages = 0, mask = 0, w, h, paint, k, i;
    u32 satw[3], angw[3], rgba[HUES], sumw[6], curvew[16];
    u8 sat[HUES], ang[HUES], curve[64];
    u32 zero[4];
    pen p;

    mode = e[EDP_MODE];
    if (mode != EDP_LOOK && mode != EDP_LOOK_GRAIN && mode != EDP_LOOK_FAV &&
        mode != EDP_LOOK_LEVEL && mode != EDP_LOOK_VIVID && mode != EDP_LOOK_CURVE)
        return 0;
    for (k = 0; k < SEQ_TRIES; k++) {
        s = e[EDP_SEQ];
        if (s & 1u)
            continue;
        mode = e[EDP_MODE];
        names = e[EDP_NAMES];
        index = e[EDP_INDEX];
        arts = e[EDP_ARTS];
        gnames = e[EDP_GNAMES];
        gvalue = e[EDP_GVALUE];
        work = e[EDP_WORK];
        val = e[EDP_VALUE];
        cur = e[EDP_CUR];
        fav = e[EDP_FAV];
        pages = e[EDP_PAGES];
        for (i = 0; i < 3; i++) {
            satw[i] = e[EDP_SAT + i];
            angw[i] = l[EDL_ANGLE + i];
        }
        for (i = 0; i < HUES; i++)
            rgba[i] = l[EDL_RGBA + i];
        mask = l[EDL_MASK];
        for (i = 0; i < 6; i++)
            sumw[i] = e[EDP_FSUM + i];
        for (i = 0; i < 16; i++)
            curvew[i] = l[EDL_CURVE + i];
        if (e[EDP_SEQ] == s)
            break;
    }
    w = *(volatile u32 *)SURFACE_W;
    h = *(volatile u32 *)SURFACE_H;
    if (k == SEQ_TRIES || !work || w < 256 || h < 256 || w > 1024 || h > 1024 ||
        (mode != EDP_LOOK && mode != EDP_LOOK_GRAIN && mode != EDP_LOOK_FAV &&
         mode != EDP_LOOK_LEVEL && mode != EDP_LOOK_VIVID && mode != EDP_LOOK_CURVE)) {
        e[EDP_FAILED]++;
        return 0;
    }
    for (i = 0; i < HUES; i++) {
        sat[i] = (u8)((satw[i / 4] >> (8 * (i % 4))) & 0xffu);
        ang[i] = (u8)((angw[i / 4] >> (8 * (i % 4))) & 0xffu);
    }
    for (i = 0; i < 64; i++)
        curve[i] = (u8)((curvew[i / 4] >> (8 * (i % 4))) & 0xffu);
    p.seg = (u8 *)work;
    p.xy = (s16 *)(work + EDP_SEG_SIZE);
    p.ns = p.np = 0;
    p.dropped = 0;
    p.start = 1;
    p.color = 0;
    p.cx = (s32)(w * Q / 2);
    p.cy = (s32)(h * Q / 2);
    p.ring = (const volatile u32 *)((u32)ring_tab + UNCACHED);
    {
        const volatile s16 *sq = (const volatile s16 *)((u32)edp_sin_q + UNCACHED);

        for (i = 0; i < EDP_SIN_N; i++)
            p.sin[i] = sq[i];
    }
    p.path = drv_vg_create_path(0, VG_PATH_DATATYPE_S_16, F_QUARTER, 0, MAX_SEG, 2 * MAX_PTS, VG_PATH_CAPABILITY_ALL);
    if (!p.path) {
        e[EDP_FAILED]++;
        return 0;
    }
    p.paint = paint = drv_vg_create_paint();
    if (!paint) {
        drv_vg_destroy_path(p.path);
        e[EDP_FAILED]++;
        return 0;
    }
    for (k = 0; k < 4; k++)
        zero[k] = 0;
    drv_vg_setfv(VG_CLEAR_COLOR, 4, zero);
    drv_vg_clear(0, 0, w, h);
    drv_vg_seti(VG_MATRIX_MODE, VG_MATRIX_PATH_USER_TO_SURFACE);
    drv_vg_load_identity();
    drv_vg_seti(VG_FILL_RULE, VG_NON_ZERO);
    drv_vg_seti(VG_BLEND_MODE, VG_BLEND_SRC_OVER);
    drv_vg_seti(VG_MASKING, 0);
    drv_vg_seti(VG_SCISSORING, 0);
    drv_vg_seti(VG_STROKE_CAP_STYLE, VG_CAP_BUTT);
    drv_vg_seti(VG_STROKE_JOIN_STYLE, VG_JOIN_ROUND);
    drv_vg_set_paint(paint, VG_FILL_PATH | VG_STROKE_PATH);
    if (mode == EDP_LOOK_GRAIN)
        draw_look_grain(&p, gnames, gvalue & 0xffu, (gvalue >> 8) & 0xffu, (gvalue >> 16) & 0xffu);
    else if (mode == EDP_LOOK_FAV)
        draw_look_fav(&p, names, index >> 16, arts, fav, sumw);
    else if (mode == EDP_LOOK_LEVEL)
        draw_level(&p, val & 0xffu, (val >> 8) & 0xffu);
    else if (mode == EDP_LOOK_VIVID)
        draw_look_vivid(&p, sat, cur & 0xffu, (cur >> 8) & 1u, mask, ang, rgba);
    else if (mode == EDP_LOOK_CURVE)
        draw_look_curve(&p, (s32)(val & 0xffu) - 7, (s32)((val >> 8) & 0xffu) - 7,
                        (s32)((val >> 16) & 0xffu) - 7, (val >> 24) & 1u, curve);
    else
        draw_look(&p, names, index & 0xffffu, index >> 16, arts, (fav >> 24) & 3u);
    draw_nav_bar(&p, mode, pages);
    drv_vg_destroy_paint(paint);
    drv_vg_destroy_path(p.path);
    drv_c3d_swap();
    e[EDP_SURF] = w | (h << 16);
    e[EDP_DRAWN]++;
    if (p.dropped)
        e[EDP_DROPPED] += p.dropped;
    return 1;
}
