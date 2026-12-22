/* cani_check_lim (look.c): the drawings core.draw takes - 256 x 256, and 720 x 480 only when full; the limits given.
 * Built with look.c alone; its other functions are dropped by the linker (--gc-sections) */
#include <stdio.h>
#include <string.h>
#include "omk_types.h"
#include "omk_look.h"

static int failed;
#define CHECK(c) do { if (!(c)) { failed++; fprintf(stderr, "line %d: %s\n", __LINE__, #c); } } while (0)

static void w16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void w32(u8 *p, u32 v) { w16(p, v & 0xffff); w16(p + 2, v >> 16); }

/* One fill record: a move and a line to (x, y) in quarter pixels, as filmlook's cassettes are */
static u32 drawing(u8 *b, u32 w, u32 h, u32 x, u32 y)
{
    u32 o = 64, size;

    memset(b, 0, 256);
    w16(b, 1);                              /* version */
    w16(b + 2, 1);                          /* a drawing */
    w16(b + 4, w);
    w16(b + 6, h);
    w16(b + 8, 1);                          /* records */
    /* the record: op 1 (fill), caps 0, rgba, width 0, 2 segments, 2 points; the segments padded to 4 bytes */
    b[o] = 1;
    w32(b + o + 4, 0xff0000ffu);
    w16(b + o + 12, 2);
    w16(b + o + 14, 2);
    b[o + 16] = 2;                          /* VG_MOVE_TO */
    b[o + 17] = 4;                          /* VG_LINE_TO */
    o += 16 + 4;
    w16(b + o, 0); w16(b + o + 2, 0); w16(b + o + 4, x); w16(b + o + 6, y);
    o += 8;
    size = o - 64;
    w32(b + 12, size);
    return o;
}

int main(void)
{
    u8 b[256];
    u32 n;
    const char *why;

    n = drawing(b, 256, 256, 1024, 1024);
    why = cani_check(b, n);
    if (why)
        fprintf(stderr, "256: %s\n", why);
    CHECK(!why);
    CHECK(!cani_check_lim(b, n, 512, 98304, 1));
    n = drawing(b, 720, 480, 2880, 1920);
    CHECK(cani_check(b, n) != 0);           /* a whole-screen drawing only where full is asked */
    CHECK(!cani_check_lim(b, n, 512, 98304, 1));
    n = drawing(b, 720, 480, 2884, 1920);
    CHECK(cani_check_lim(b, n, 512, 98304, 1) != 0);   /* a point outside the surface */
    n = drawing(b, 720, 480, 100, 100);
    CHECK(cani_check_lim(b, n, 512, 8, 1) != 0);       /* more bytes than allowed */
    n = drawing(b, 640, 480, 100, 100);
    CHECK(cani_check_lim(b, n, 512, 98304, 1) != 0);   /* another size */
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
