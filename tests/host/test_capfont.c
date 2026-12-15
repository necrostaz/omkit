/* Host test of the counters' font of the editor screen (src/platform/om5m2/fw1100/capfont.h): every sign and both hearts
 * against their drawings (10 rows, upright strokes 2 px, cross strokes 1 px), the widths of the counters ("64 / 64" 44 px,
 * "heart 20 / 20" 58 px, "- / 7" with the heart outline), the texts "a / b" and "- / b", and the rows of the favourites
 * row: the cassette, 7 rows, the counter's 10, 7 rows, the summary. Prints "ok" or the failed checks */
#include <stdio.h>
#include <string.h>

#include "capfont.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* The approved drawings, rows from the top ('#' ink) */
static const char *const want[12][CAP_H] = {
    {".####.", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", ".####."},
    {"..##..", ".###..", "####..", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "######"},
    {".####.", "##..##", "....##", "....##", "...##.", "..##..", ".##...", "##....", "##....", "######"},
    {".####.", "##..##", "....##", "....##", "..###.", "....##", "....##", "....##", "##..##", ".####."},
    {"...##.", "..###.", ".####.", "##.##.", "##.##.", "######", "...##.", "...##.", "...##.", "...##."},
    {"######", "##....", "##....", "#####.", "....##", "....##", "....##", "....##", "##..##", ".####."},
    {"..###.", ".##...", "##....", "#####.", "##..##", "##..##", "##..##", "##..##", "##..##", ".####."},
    {"######", "....##", "....##", "...##.", "...##.", "..##..", "..##..", "..##..", "..##..", "..##.."},
    {".####.", "##..##", "##..##", "##..##", ".####.", "##..##", "##..##", "##..##", "##..##", ".####."},
    {".####.", "##..##", "##..##", "##..##", "##..##", ".#####", "....##", "....##", "...##.", ".###.."},
    {"....##", "....##", "...##.", "...##.", "..##..", "..##..", ".##...", ".##...", "##....", "##...."},
    {"......", "......", "......", "......", ".####.", ".####.", "......", "......", "......", "......"},
};
static const char *const want_heart[2][CAP_H] = {
    {"..##...##..", ".#..#.#..#.", "#....#....#", "#.........#", "#.........#", ".#.......#.", "..#.....#..",
     "...#...#...", "....#.#....", ".....#....."},
    {"..##...##..", ".####.####.", "###########", "###########", "###########", ".#########.", "..#######..",
     "...#####...", "....###....", ".....#....."},
};

static int same(const u16 *cols, u32 n, const char *const *rows)
{
    u32 r, c;

    for (r = 0; r < CAP_H; r++)
        for (c = 0; c < n; c++)
            if (((cols[c] >> r & 1) != 0) != (rows[r][c] == '#') || strlen(rows[r]) != n)
                return 0;
    for (c = 0; c < n; c++)
        if (cols[c] >> CAP_H)
            return 0;                       /* nothing under the tenth row */
    return 1;
}

static u32 width(const char *t, u32 heart)
{
    return cap_width((const u8 *)t, (u32)strlen(t), heart);
}

int main(void)
{
    static const char signs[] = "0123456789/-";
    u8 t[32];
    u32 i, n, w;

    for (i = 0; i < 12; i++) {
        CHECK(cap_sign((u8)signs[i]) == (int)i);
        CHECK(same(cap_glyphs[i], CAP_W, want[i]));
    }
    CHECK(cap_sign(' ') < 0 && cap_sign('A') < 0 && cap_sign(0) < 0);
    CHECK(same(cap_heart[0], CAP_HEART_W, want_heart[0]) && same(cap_heart[1], CAP_HEART_W, want_heart[1]));

    /* widths: the signs 6 px, 2 between two signs, a space 5; the heart 11 and 3 */
    CHECK(width("64 / 64", 0) == 44);
    CHECK(width("12 / 12", 0) == 44);
    CHECK(width("20 / 20", 1) == 58);
    CHECK(width("- / 7", 1) == 11 + 3 + 6 + 5 + 6 + 5 + 6);
    CHECK(width("1 / 3", 0) == 28 && width("", 0) == 0);
    CHECK(cap_x((const u8 *)"12 / 12", 7, 1, &w) == 8 && w == 44);
    CHECK(cap_x((const u8 *)"12 / 12", 7, 3, 0) == 19 && cap_x((const u8 *)"12 / 12", 7, 5, 0) == 30);

    /* the texts */
    n = cap_text(t, 3, 64);
    CHECK(n == 6 && !memcmp(t, "3 / 64", 6));
    n = cap_text(t, 0, 7);
    CHECK(n == 5 && !memcmp(t, "- / 7", 5));
    n = cap_text(t, 20, 20);
    CHECK(n == 7 && !memcmp(t, "20 / 20", 7));
    n = cap_text(t, 4294967295u, 4294967295u);
    CHECK(n == 23 && !memcmp(t, "4294967295 / 4294967295", 23));

    /* the favourites row: cassette (to row 112), 7 rows, the counter (120..129), 7 rows, the summary (137..150) */
    CHECK(CAP_TOP - CAP_ART_END - 1 == 7);
    CHECK(CAP_SUM_PITCH - CAP_H == 7);
    CHECK(CAP_TOP + CAP_H - 1 == 129 && CAP_TOP + CAP_SUM_PITCH == 137 && CAP_TOP + CAP_SUM_PITCH + CAP_SUM_H - 1 == 150);
    CHECK(width("20 / 20", 1) <= 256 && width("64 / 64", 0) <= 256);

    if (failed)
        return 1;
    puts("ok");
    return 0;
}
