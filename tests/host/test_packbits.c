/* Host test of CREATPRF's packed pictures (src/modules/creatprf/packbits.h, tools/packpics.py): runs of every length
 * and literal stretches give the bytes back; damaged runs (short, long, cut) are refused, never written past */
#include <stdio.h>
#include <string.h>
#include "../../src/modules/creatprf/packbits.h"

static int failed;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); failed = 1; } } while (0)

/* As tools/packpics.py packs */
static u32 pack(const u8 *d, u32 n, u8 *out)
{
    u32 i = 0, o = 0;
    while (i < n) {
        u32 j = i;
        while (j < n && j - i < 130 && d[j] == d[i])
            j++;
        if (j - i >= 3) {
            out[o++] = (u8)(j - i + 125);
            out[o++] = d[i];
            i = j;
            continue;
        }
        u32 at = o++, len = 0;
        while (i < n && len < 128 && !(i + 2 < n && d[i] == d[i + 1] && d[i] == d[i + 2]))
            out[o++] = d[i++], len++;
        out[at] = (u8)(len - 1);
    }
    return o;
}

int main(void)
{
    static u8 pic[4096], runs[8192], back[4096 + 16];
    u32 seed = 1, n = sizeof(pic), r;

    for (u32 i = 0; i < n;) {               /* runs of 1..300 of a value 0..6 twice a byte, as the pictures are */
        seed = seed * 1103515245u + 12345u;
        u32 len = 1 + (seed >> 16) % 300, v = (seed >> 8) % 7;
        for (u32 k = 0; k < len && i < n; k++, i++)
            pic[i] = (u8)(v << 4 | (len & 1 ? v : (v + k) % 7));
    }
    r = pack(pic, n, runs);
    CHECK(r < n);
    memset(back, 0xEE, sizeof(back));
    CHECK(pb_unpack(runs, r, back, n) == 0 && !memcmp(back, pic, n));
    CHECK(back[n] == 0xEE);                 /* nothing past what was asked */
    CHECK(pb_unpack(runs, r, back, n - 1) == -1 && back[n] == 0xEE);   /* the runs give more than asked */
    CHECK(pb_unpack(runs, r, back, n + 1) == -1);                       /* or fewer */
    CHECK(pb_unpack(runs, r - 1, back, n) == -1);                       /* cut */
    {   static const u8 lone[] = {130};     /* a run with no byte to repeat */
        static const u8 lit[] = {5, 1, 2};  /* six bytes said, two there */
        CHECK(pb_unpack(lone, 1, back, 5) == -1 && pb_unpack(lit, 3, back, 6) == -1);
    }
    {   static const u8 one[] = {0, 9}, two[] = {255, 3};
        CHECK(pb_unpack(one, 2, back, 1) == 0 && back[0] == 9);
        CHECK(pb_unpack(two, 2, back, 130) == 0 && back[0] == 3 && back[129] == 3);
    }
    if (!failed)
        puts("ok");
    return failed;
}
