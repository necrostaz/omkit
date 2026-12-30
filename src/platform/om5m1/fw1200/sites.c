/* Minimal core's hook sites in E144 v1.2 firmware memory (for the hook broker). */
#include "omk_drv.h"

typedef struct {
    u32 addr, len;
} span_t;

static const span_t jumps[] = {
    {0x6031f7c1, 6},                        /* API 0x80001 (OMK_EV_S1_API) */
    {0x602d7481, 6},                        /* default setting availability checker (OMK_EV_PICTMODE_CHECK) */
    {0x60d120c7, 7},                        /* checkPcMode USB choice getter call (USB hold, debug) */
    {0x6089dfb2, 5},                        /* power-off (CameraCommon::shutDown +5) */
    {0x601b1ba7, 6},                        /* card off (msg 53 unmount entry) */
    {0x6089e0a2, 6},                        /* sleep (CameraCommon::startSleep +6) */
    {0x60321d67, 7},                        /* sleep gate (API 0xC0001) */
    {0x60897e7b, 5},                        /* wake (sleepForSystem) */
    {0x603e4160, 5},                        /* ISP H1 colour builder */
    {0x60377ac3, 6},                        /* ISP H2 register writer */
    {0x60238f72, 6},                        /* Live ND slowest frame */
    {0x60239b03, 6},                        /* Live ND step selector */
    {0x60239b75, 6},                        /* Live ND frame -> total clamp */
    {0x60239bf5, 6},                        /* Live ND total -> frame clamp */
    {0x6023afe5, 5},                        /* Live ND shot number read (prop 7761) */
    {0x6067e244, 5},                        /* Live ND ISEQ merge frame */
    {0x6067e865, 5},                        /* Live ND ISEQ merge request */
    {0x6067e721, 5},                        /* Live ND ISEQ light done (debug) */
    {0x6067e7c0, 5},                        /* Live ND ISEQ dark done (debug) */
    {0x6040dc41, 6},                        /* Live ND pool alloc (debug) */
    {0x602c91e3, 7},                        /* shooting parameter reader S (EXIF UserComment) */
    {0x60ccf624, 5},                        /* C3D_MAIN Color Creator renderer (editor.c, CPU 1) */
    {0x60421e81, 6},                        /* allocator setup large-layout hook (pictprof.c) */
    {0x60efaa82, 5},                        /* SS_REC/ID_ST_SETVAL (0x0202) key handler (pictprof.c) */
    {0x60d7da66, 7},                        /* Timer 500 (direct-select 8s auto-exit) handler (pictprof.c) */
    {0x60385a47, 6},                        /* grain W: planner selector */
    {0x60385ae6, 6},                        /* grain H3: job cleanup gate */
    {0x603a0824, 5},                        /* grain H2: tile node builder fill */
    {0x603e7f45, 7},                        /* grain S: blend-case selector */
    {0x6036b230, 6},                        /* grain A: blend register override (shifted +2B) */
    {0x6036b175, 5},                        /* grain D: detail block gate */
    {0x614b89a2, 5},                        /* USB PTP vendor op registration tail (ptp.c) */
};

static const span_t data[] = {
    {0x60511064, 16},                       /* Live ND 1682 range record */
    {0x60bb761c, 12},                       /* UI_VT +0/+4/+8 (virtualize 1682) */
};

#define NJUMPS (sizeof(jumps) / sizeof(jumps[0]))
#define NDATA (sizeof(data) / sizeof(data[0]))

int drv_core_site(u32 i, u32 *addr, u32 *len, u32 *kind)
{
    if (i < NJUMPS) {
        *addr = jumps[i].addr;
        *len = jumps[i].len;
        *kind = DRV_OP_JUMP;
        return 0;
    }
    if (i - NJUMPS < NDATA) {
        *addr = data[i - NJUMPS].addr;
        *len = data[i - NJUMPS].len;
        *kind = DRV_OP_REGION;
        return 0;
    }
    return 1;
}
