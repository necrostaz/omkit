/* Host test of the optics step's probe of the image engine (src/platform/om5m2/fw1100/dspprobe.h, the code the step and
 * the worker run): the CPU's sums of a band against the values the PC model of the engine's program gives for the same
 * bytes (rows of vectors of 32 bytes: A += a vector's bytes, B += A, a count; the bytes are the debug bench's pattern),
 * the copy of the band, the band's checks (format, width, rows, the middle, the allocation, a bank of the window), the
 * parameters, and the probe's states: pending, given up, the engine's deadline (stopped for good), match and mismatch.
 * Prints "ok", or what failed. */
#include <stdio.h>
#include <string.h>
#include "omk_types.h"
#include "optprobe.h"
#include "dspprobe.h"

static int failed;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        failed = 1;
    }
}

/* The debug bench's pattern (core's dsp_pattern) */
static u8 pattern(u32 i, u32 seed)
{
    return (u8)((i & 0xff) ^ ((i >> 8) * 0x9d & 0xff) ^ (seed * 0x5b & 0xff));
}

#define BUF_BYTES (16 * DP_ROW)
static u32 buf[BUF_BYTES / 4], copy[BUF_BYTES / 4];

static void fill(u32 seed)
{
    u8 *b = (u8 *)buf;
    u32 i;

    for (i = 0; i < BUF_BYTES; i++)
        b[i] = pattern(i, seed);
}

static dp_sums_t sums(u32 pitch, u32 rows, u32 *cp)
{
    dp_sums_t s = {0, 0, 0};
    u32 i;

    for (i = 0; i < rows; i++)
        dp_row(&s, buf + i * pitch / 4, cp ? cp + i * DP_ROW / 4 : 0);
    return s;
}

static void test_sums(void)
{
    dp_sums_t s;
    u32 i, same = 1;

    /* the values of the PC model for the pattern of seed 41: 3 rows of step 10496 (the image's own check), 16 rows of
     * 10368 one after another (the bench's run of the program), 1 row of seed 0 */
    fill(41);
    s = sums(10496, 3, 0);
    check(s.a == 0x003c2340u && s.b == 0x7285e920u && s.n == 0x3cc, "3 rows, step 10496: the model's sums");
    s = sums(DP_ROW, 16, copy);
    check(s.a == 0x0142bc00u && s.b == 0xc44f8e00u && s.n == 0x1440, "16 rows of 10368: the model's sums");
    for (i = 0; i < 16 * DP_ROW / 4; i++)
        same &= copy[i] == buf[i];
    check(same, "the copy holds the band's words");
    fill(0);
    s = sums(DP_ROW, 1, 0);
    check(s.a == 0x00144bc0u && s.b == 0x0cccd160u && s.n == 0x144, "1 row of seed 0: the model's sums");
    /* all bytes 255: a lane's largest sum, no carry between the lanes */
    memset(buf, 0xff, DP_ROW);
    s = sums(DP_ROW, 1, 0);
    check(s.a == 255u * DP_ROW && s.n == DP_VECTORS, "bytes of 255: no carry between the lanes");
}

static dp_pic_t pic(void)
{
    /* the still as the camera's slot has it (card146): 0xcde18480, 5184 x 3888, format 0x302 */
    dp_pic_t p = {DP_FMT, 5184, 5184, 3888, 0xcde18480u, 0xcde18480u, 40310784u};

    return p;
}

static void test_band(void)
{
    dp_pic_t p = pic();
    u32 y = 7, bus = 7, span = 7, e;

    e = dp_band(&p, DP_Y_MIDDLE, 16, &y, &bus, &span);
    check(e == DPS_NONE && y == 1936 && bus == 0xcde18480u + 1936u * 10368 && span == 16 * 10368,
          "the middle: rows 1936..1951");
    e = dp_band(&p, 0, 256, &y, &bus, &span);
    check(e == DPS_NONE && y == 0 && bus == 0xcde18480u && span == 256 * 10368, "the top, 256 rows");
    e = dp_band(&p, 3888 - 64, 64, &y, &bus, &span);
    check(e == DPS_NONE && bus >= 0xd0000000u, "the bottom, 64 rows: in the next bank (from row ~3429)");
    e = dp_band(&p, 3400, 16, &y, &bus, &span);
    check(e == DPS_NONE, "rows 3400..3415: before the bank's end");
    e = dp_band(&p, 3420, 16, &y, &bus, &span);
    check(e == DPS_BANK, "rows 3420..3435: across it");
    y = bus = span = 7;
    e = dp_band(&p, 3888 - 15, 16, &y, &bus, &span);
    check(e == DPS_ROWS && y == 7 && bus == 7 && span == 7, "past the last row: refused, nothing written");
    check(dp_band(&p, 0, 0, &y, &bus, &span) == DPS_ROWS && dp_band(&p, 0, 257, &y, &bus, &span) == DPS_ROWS,
          "rows 0 and 257");
    p.fmt = 0x304;
    check(dp_band(&p, 0, 16, &y, &bus, &span) == DPS_FORMAT, "format 0x304");
    p = pic();
    p.w = p.pitch = 3200;
    check(dp_band(&p, 0, 16, &y, &bus, &span) == DPS_WIDTH, "3200 wide (the ORF's preview)");
    p = pic();
    p.len = 1936u * 10368;
    check(dp_band(&p, DP_Y_MIDDLE, 16, &y, &bus, &span) == DPS_ALLOC, "the allocation ends before the band");
    p = pic();
    p.bus += 64;                            /* the data past the allocation's start: the band still inside */
    p.len += 64;
    check(dp_band(&p, 0, 16, &y, &bus, &span) == DPS_NONE && bus == p.bus, "the data past the allocation's start");
    p = pic();
    p.pitch = 5248;                         /* a longer row: the step is the row's, 10496 */
    p.len = 3888u * 10496;
    check(dp_band(&p, 10, 4, &y, &bus, &span) == DPS_NONE && bus == p.bus + 10 * 10496 && span == 3 * 10496 + 10368,
          "a pitch longer than the width: the row's step");
    p = pic();
    p.bus = p.alloc = 0xa3500000u;          /* the arena (the emulator's picture): direct, no window */
    p.h = 24;
    p.len = 24 * 10368;
    check(dp_band(&p, DP_Y_MIDDLE, 16, &y, &bus, &span) == DPS_NONE && y == 4 && bus == 0xa3500000u + 4 * 10368,
          "a picture in the arena");
}

static void test_par(void)
{
    u32 p[4] = {1, 2, 3, 0x55};

    dp_par(p, 0xcde18480u, 10368, 16);
    check(p[0] == 0xcde18480u && p[1] == 10368 && p[2] == 15 && p[3] == 0x55, "the parameters: address, step, rows - 1");
}

static void test_states(void)
{
    dp_state_t st = {0};
    dp_sums_t c = {0x0142bc00u, 0xc44f8e00u, 0x1440};
    u32 good[4] = {DP_MARK, 0x0142bc00u, 0xc44f8e00u, 0x1440}, bad[4];

    check(dp_gate(&st, 0) == DPS_NONE, "free: the probe runs");
    check(dp_gate(&st, 1) == DPS_PENDING, "a request pending: skipped");
    check(dp_judge(&st, DP_RUN_OK, good, 4, &c) == DPV_MATCH, "the engine's sums the CPU's: match");
    memcpy(bad, good, sizeof(bad));
    bad[2] ^= 1;
    check(dp_judge(&st, DP_RUN_OK, bad, 4, &c) == DPV_MISMATCH, "B differs: mismatch");
    memcpy(bad, good, sizeof(bad));
    bad[0] = 0;
    check(dp_judge(&st, DP_RUN_OK, bad, 4, &c) == DPV_MISMATCH, "no mark: mismatch");
    check(dp_judge(&st, DP_RUN_OK, good, 3, &c) == DPV_MISMATCH, "3 words of result: mismatch");
    check(dp_judge(&st, DP_RUN_GIVEN_UP, good, 0, &c) == DPV_GIVEN_UP && !st.stopped, "given up: not stopped");
    check(dp_gate(&st, 1) == DPS_PENDING, "given up: the next one waits for its answer");
    check(dp_gate(&st, 0) == DPS_NONE, "its answer came: the next one runs");
    check(dp_judge(&st, DP_RUN_REJECTED, good, 0, &c) == DPV_REJECTED && !st.stopped, "rejected: not stopped");
    check(dp_judge(&st, DP_RUN_REFUSED, good, 0, &c) == DPV_REFUSED && !st.stopped, "refused: not stopped");
    check(dp_judge(&st, DP_RUN_LATE, good, 0, &c) == DPV_LATE && st.stopped, "the engine's deadline: stopped");
    check(dp_gate(&st, 0) == DPS_STOPPED && dp_gate(&st, 1) == DPS_STOPPED, "stopped until a restart");
}

/* The band of a job's RAW (dp_band_raw): the plain still's descriptor (format 0x107, 5240 pixels a row - 8384 bytes -
 * 5208 x 3912 read), the middle, the last row's read inside the RAW, the refusals */
static void test_band_raw(void)
{
    dp_pic_t r = {DP_RAW_FMT, 5240, 5208, 3912, 0xc4000000u, 0, 0};
    u32 y = 0, bus = 0, span = 0, e;

    e = dp_band_raw(&r, DP_Y_MIDDLE, 125, &y, &bus, &span);
    check(e == DPS_NONE && y == (3912 - 125) / 2 && bus == 0xc4000000u + y * 8384 && span == 124 * 8384 + DP_ROW,
          "raw: the middle band");
    e = dp_band_raw(&r, 3912 - 2, 2, &y, &bus, &span);
    check(e == DPS_ALLOC, "raw: the last row's read past the RAW");
    e = dp_band_raw(&r, 3912 - 3, 2, &y, &bus, &span);
    check(e == DPS_NONE && span == 8384 + DP_ROW, "raw: the last band that fits");
    r.fmt = DP_FMT;
    check(dp_band_raw(&r, 0, 16, &y, &bus, &span) == DPS_FORMAT, "raw: a picture's format");
    r.fmt = DP_RAW_FMT;
    r.pitch = 5241;
    check(dp_band_raw(&r, 0, 16, &y, &bus, &span) == DPS_WIDTH, "raw: a row not of whole units");
    r.pitch = 5240;
    r.bus = 0xc4000010u;
    check(dp_band_raw(&r, 0, 16, &y, &bus, &span) == DPS_WIDTH, "raw: an address not 32-aligned");
    r.bus = 0xc0000000u;
    check(dp_band_raw(&r, 0, 16, &y, &bus, &span) == DPS_BANK, "raw: the other processor's region");
    r.bus = 0xc7fe0000u;
    check(dp_band_raw(&r, 0, 16, &y, &bus, &span) == DPS_BANK, "raw: across a bank of the window");
    r.bus = 0xc4000000u;
    check(dp_band_raw(&r, 0, 0, &y, &bus, &span) == DPS_ROWS && dp_band_raw(&r, 0, 257, &y, &bus, &span) == DPS_ROWS,
          "raw: rows out of 1..256");
}

int main(void)
{
    test_sums();
    test_band();
    test_band_raw();
    test_par();
    test_states();
    if (!failed)
        printf("ok\n");
    return failed;
}
