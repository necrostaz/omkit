/* Vendor operations of the USB picture transfer protocol (PTP) and the memory the debug service keeps across a reset,
 * for OM-5 Mark I (E144) fw 1.2.
 *
 * Registration. The firmware clears its list of operations whenever a USB class is set up and registers the class's own
 * operations (USB class setup 0x614b7ecc, CPU 0); all class branches converge at the common tail 0x614b899b, calling
 * 0x614b9fd2 at 0x614b89a2 (single icache line 0x614b89a0..0x614b89af, zero incoming branch targets). One jump there
 * (thunks.s) calls drv_ptp_reg_all, which registers every operation of the table with
 * 0x614bddde(d0 code, d1 phase, a0 handler, a1 flag) - a code already in the list is replaced, and for non-PTP classes
 * where (0x62368430) == 0, 0x614bddde returns 0 immediately without side effects. Flag 1: no PTP session needed.
 *
 * Dispatch. The firmware's dispatcher 0x614be197 (CPU 0) calls the handler with calls (a2), a0 the request
 * {u16 code; ...; u32 n @12; u32 p1..p5 @16}, a1 the response (the same layout, not filled in before), and reads d2, d3
 * after it. A C operation is entered through _drv_ptp_entry, which keeps every register and calls drv_ptp_call; that
 * finds the operation by its code, gives it a copy of the parameters and writes its answer.
 *
 * A release build keeps the registration core only (no C handlers, no data phases, no kept memory); the debug service
 * operations and persistent RAM ring are compiled only under OMK_DEBUG. */
#include "omk_drv.h"
#ifdef OMK_DEBUG
#include "memread.h"
#endif

#define PTP_OPS 8
#define PTP_FLAG_NO_SESSION 1
#define SITE_REG 0x614b89a2

typedef struct {
    u16 code, phase;
    void *fw;                               /* what the firmware calls */
    drv_ptp_fn fn;                          /* the C handler (fw = _drv_ptp_entry), or 0 */
} ptp_op;

static ptp_op ops[PTP_OPS];
static volatile u32 n_ops;                  /* an entry is whole before the count includes it */
static int hooked;

void drv_tramp_ptp_reg(void);               /* thunks.s */
u32 drv_ptp_reg_fw(u32 code, u32 phase, void *handler, u32 flag);
#ifdef OMK_DEBUG
void drv_ptp_entry(void);
u32 drv_ptp_send_fw(u32 len, u32 total, const void *buf);
u32 drv_ptp_recv_len_fw(void);
u32 drv_ptp_recv_fw(u32 len, void *buf);
#endif

int drv_ptp_add_raw(u32 code, u32 phase, void *handler)
{
    u32 i;

    for (i = 0; i < n_ops; i++)
        if (ops[i].code == code)
            return -1;
    if (n_ops >= PTP_OPS || phase > DRV_PTP_PHASE_IN)
        return -1;
    ops[n_ops].code = code;
    ops[n_ops].phase = phase;
    ops[n_ops].fw = handler;
    ops[n_ops].fn = 0;
    n_ops++;
    return 0;
}

#ifdef OMK_DEBUG
int drv_ptp_add(u32 code, u32 phase, drv_ptp_fn fn)
{
    u32 n = n_ops;

    if (!fn || drv_ptp_add_raw(code, phase, (void *)drv_ptp_entry))
        return -1;
    ops[n].fn = fn;
    return 0;
}
#endif

/* From the hook in the USB class registration tail (0x614b89a2, CPU 0) */
void drv_ptp_reg_all(void)
{
    u32 i;

    if (drv_cpu())                          /* never seen: the table is CPU 0's cached data */
        return;
    for (i = 0; i < n_ops; i++)
        drv_ptp_reg_fw(ops[i].code, ops[i].phase, ops[i].fw, PTP_FLAG_NO_SESSION);
}

#ifdef OMK_DEBUG
/* The request and response the dispatcher hands to a handler */
#define REQ_CODE 0
#define REQ_N 12
#define REQ_P 16

void drv_ptp_call(const u8 *req, u8 *resp)
{
    drv_ptp_msg q, r;
    u32 i, code = *(const u16 *)(req + REQ_CODE);
    drv_ptp_fn fn = 0;

    for (i = 0; i < n_ops; i++)
        if (ops[i].code == code)
            fn = ops[i].fn;
    q.code = code;
    q.n = *(const u32 *)(req + REQ_N);
    for (i = 0; i < 5; i++)
        q.p[i] = i < q.n ? *(const u32 *)(req + REQ_P + 4 * i) : 0;
    r.code = 0x2005;                        /* OperationNotSupported: not ours after all */
    r.n = 0;
    if (fn && !drv_cpu())
        fn(&q, &r);
    if (r.n > 5)
        r.n = 5;
    *(u16 *)(resp + REQ_CODE) = r.code;
    *(u32 *)(resp + REQ_N) = r.n;
    for (i = 0; i < r.n; i++)
        *(u32 *)(resp + REQ_P + 4 * i) = r.p[i];
}
#endif

int drv_ptp_install(void)
{
    static const u8 reg_site[5] = {0xcd, 0x30, 0x16, 0x00, 0x04};    /* call 0x614b9fd2,[],4 */
    static const struct {
        u32 addr;
        u8 bytes[8];
    } fns[] = {                             /* verified E144 v1.2 prologues */
        {0x614bddde, {0x93, 0xfc, 0xa0, 0x30, 0x84, 0x36, 0x62, 0x96}},   /* imp_ptp_reg */
#ifdef OMK_DEBUG
        {0x614bdf5e, {0x93, 0x83, 0xf1, 0xe6, 0xfc, 0xad, 0x86, 0x74}},   /* ptp_send */
        {0x614be021, {0xfc, 0xad, 0x86, 0x74, 0x36, 0x62, 0x08, 0xa5}},   /* ptp_recv_len */
        {0x614be097, {0xfc, 0xa5, 0x80, 0x74, 0x36, 0x62, 0x92, 0x82}},   /* ptp_recv */
        {0x606ab83c, {0x47, 0x04, 0x92, 0xdd, 0x1a, 0xe9, 0x00, 0x00}},   /* f_rename */
#endif
    };
    u32 i, k;
    int rc;

    if (hooked)
        return 0;
    for (i = 0; i < sizeof(fns) / sizeof(fns[0]); i++)
        for (k = 0; k < 8; k++)
            if (((const volatile u8 *)fns[i].addr)[k] != fns[i].bytes[k])
                return 1;
    rc = drv_code_jump(SITE_REG, reg_site, (void *)drv_tramp_ptp_reg);
    if (!rc)
        hooked = 1;
    return rc;
}

#ifdef OMK_DEBUG
/* The firmware's check of a data buffer (0x614be984): an even address with bit 30 clear - not a cached alias. Ours are
 * from the arena (uncached), 128-aligned */
int drv_ptp_buffer_ok(const void *buf)
{
    u32 a = (u32)buf;

    return !(a & 1) && !(a & 0x40000000);
}

/* 0x614bdf5e(d0 piece, d1 total, a0 buffer): the first call sends the container header with the total; it waits until
 * the transfer of the piece is done (no time limit of its own) */
int drv_ptp_send(const void *buf, u32 len, u32 total)
{
    if (!drv_ptp_buffer_ok(buf))
        return 0;
    return (drv_ptp_send_fw(len, total, buf) & 0xffff) != 0;
}

u32 drv_ptp_recv_len(void)
{
    return drv_ptp_recv_len_fw();
}

int drv_ptp_recv(void *buf, u32 len)
{
    if (!drv_ptp_buffer_ok(buf))
        return 0;
    return (drv_ptp_recv_fw(len, buf) & 0xffff) != 0;
}

/* The firmware's history of PTP operations: a pointer at 0xa25f69dc to {u32 index; u16 flags[2]; 20 entries of 24 bytes:
 * u16 code, response, p1..p5}, written by 0x614b072b and 0x614b07fe. Copied as it is */
#define PTP_HIST_PTR 0xa25f69dc
#define PTP_HIST_SIZE (8 + 20 * 24)

u32 drv_ptp_history(void *out, u32 max)
{
    u32 p = *(const volatile u32 *)PTP_HIST_PTR, n = max < PTP_HIST_SIZE ? max : PTP_HIST_SIZE, i;
    const volatile u8 *at = drv_mem_readable(p, n);

    if (!at)
        return 0;
    for (i = 0; i < n; i++)
        ((u8 *)out)[i] = at[i];
    return n;
}

/* The rule is memread.h's */
const volatile u8 *drv_mem_readable(u32 addr, u32 len)
{
    u32 at;

    return mem_read_ok(addr, len, &at) ? 0 : (const volatile u8 *)at;
}

/* The debug service's persistent memory at the tail of the verified silent Resource Record 0 gap
 * (0xa36638ce..0xa3791000, below ARENA_HI = 0xa3780000); ARENA_TAIL = 0x20900 in drv.c keeps it out of the arena. */
#define KEEP_BASE 0xa375ff00
#define KEEP_SIZE 0x20080

int drv_keep_area(void **base, u32 *size)
{
    *base = (void *)KEEP_BASE;
    *size = KEEP_SIZE;
    return 1;
}
#endif
