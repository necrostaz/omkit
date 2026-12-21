/* Host test of CREATPRF's packed pictures (src/modules/creatprf/packbits.h, tools/packpics.py): runs of every length
 * and literal stretches give the bytes back; damaged runs (short, long, cut) are refused, never written past.
 * With two folders (run.sh): the module's own pictures (SRC) and what tools/packpics.py made of them (DST) - each packed
 * file unpacked here as CREATPRF does gives the source's bytes, each file not packed is the source as it is */
#include <stdio.h>
#include <string.h>
#include <dirent.h>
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

static u32 load(const char *dir, const char *name, u8 *buf, u32 cap)
{
    char path[512];
    FILE *f;
    u32 n;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "rb");
    if (!f)
        return 0;
    n = (u32)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* The joint of the tool and the C: every picture of SRC through packpics.py (DST) and pb_unpack */
static void pictures(const char *src, const char *dst)
{
    static u8 a[65536], b[65536], back[65536];
    struct dirent *e;
    DIR *d = opendir(src);
    u32 files = 0, packed = 0;

    CHECK(d != 0);
    while (d && (e = readdir(d))) {
        u32 na, nb, w, h, want;

        if (e->d_name[0] == '.')
            continue;
        na = load(src, e->d_name, a, sizeof(a));
        nb = load(dst, e->d_name, b, sizeof(b));
        files++;
        CHECK(na >= 4 && nb >= 4);
        if (na < 4 || nb < 4)
            continue;
        w = b[0] | b[1] << 8;
        h = b[2] | b[3] << 8;
        if (!(w & PB_PACKED)) {
            CHECK(na == nb && !memcmp(a, b, na));
            continue;
        }
        packed++;
        w &= ~PB_PACKED;
        want = (w + 1) / 2 * h;
        CHECK(nb < na && want == na - 4);
        CHECK((u32)(a[0] | a[1] << 8) == w && (u32)(a[2] | a[3] << 8) == h);
        CHECK(want <= sizeof(back) && pb_unpack(b + 4, nb - 4, back, want) == 0 && !memcmp(back, a + 4, want));
    }
    if (d)
        closedir(d);
    CHECK(files >= 40 && packed >= 40);     /* CREATPRF: 40 pictures, all smaller packed */
}

int main(int argc, char **argv)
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
    if (argc == 3)
        pictures(argv[1], argv[2]);
    if (!failed)
        puts("ok");
    return failed;
}
