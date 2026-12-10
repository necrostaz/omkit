/* Host test of a picture profile's shot fields (src/platform/om5m2/fw1100/profshot.h): a Natural S becomes the profile's
 * shot - mode 11 or 12, the number, the contrast and sharpness of its cells (negative values as the firmware stores them,
 * u16), gradation Normal 0, overall saturation 0, no effect, the 12 saturations, tone, filter, toning, level, grain and
 * shading - and no byte outside these fields changes. Gradation 1 (High Key) made the firmware's tone choice take a fixed
 * curve, so the contrast of a profile did nothing. Prints "ok" or the failed checks */
#include <stdio.h>
#include <string.h>

#include "profshot.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

#define S_SIZE 29600
#define FILL 0xa5                           /* S's other bytes: the reader's values, which stay */

static u8 s[S_SIZE];

static u32 get16(u32 off)
{
    return s[off] | s[off + 1] << 8;
}

/* The fields shot_fields writes: 1 for each byte of them */
static void mark(u8 *m)
{
    static const u32 one[] = {S_EFFECT, S_MODE, S_FILTER, S_TONING, S_NUMBER, S_LEVEL, S_GRAIN, S_SHADING, S_TONE_L,
                              S_TONE_H, S_TONE_M};
    static const u32 two[] = {S_SHARP, S_CONTRAST, S_GRADATION, S_SATURATION};
    u32 i;

    memset(m, 0, S_SIZE);
    for (i = 0; i < sizeof(one) / sizeof(one[0]); i++)
        m[one[i]] = 1;
    for (i = 0; i < sizeof(two) / sizeof(two[0]); i++)
        m[two[i]] = m[two[i] + 1] = 1;
    for (i = 0; i < 24; i++)
        m[S_SAT12 + i] = 1;
}

/* Natural's S with its own contrast, sharpness, saturation and a gradation the user may have chosen (High Key) */
static void natural(void)
{
    memset(s, FILL, sizeof(s));
    s[S_MODE] = 2;
    put16(s, S_CONTRAST, 1);
    put16(s, S_SHARP, 1);
    put16(s, S_SATURATION, 1);
    put16(s, S_GRADATION, 1);
    s[S_EFFECT] = 2;
}

int main(void)
{
    static u8 m[S_SIZE];
    prof_block b;
    u32 i, other;

    mark(m);

    /* colour profile 2: contrast +2, sharpness -1 (u16 0xffff), the saturations -5..+6, tone 2 / 1 / -2, shading 2 */
    memset(&b, 0, sizeof(b));
    b.contrast = 2;
    b.sharp = 0xffff;
    for (i = 0; i < 12; i++)
        b.sat[i] = (u16)((int)i - 5);
    b.tone_h = 2;
    b.tone_m = 1;
    b.tone_l = 0xfe;
    b.shading = 2;
    natural();
    shot_fields(s, &b, 0, 2);
    CHECK(s[S_MODE] == 11);
    CHECK(s[S_NUMBER] == 2);
    CHECK(get16(S_CONTRAST) == 2);
    CHECK(get16(S_SHARP) == 0xffff);
    CHECK(get16(S_GRADATION) == 0);         /* Normal: the contrast chooses the tone curve */
    CHECK(GRADATION_NORMAL == 0);
    CHECK(get16(S_SATURATION) == 0);
    CHECK(s[S_EFFECT] == 0);
    for (i = 0; i < 12; i++)
        CHECK(get16(S_SAT12 + 2 * i) == (u16)((int)i - 5));
    CHECK(s[S_TONE_H] == 2 && s[S_TONE_M] == 1 && s[S_TONE_L] == 0xfe);
    CHECK(s[S_FILTER] == 0 && s[S_TONING] == 0 && s[S_LEVEL] == 0 && s[S_GRAIN] == 0 && s[S_SHADING] == 2);
    for (i = 0, other = 0; i < S_SIZE; i++)
        other += !m[i] && s[i] != FILL;
    CHECK(other == 0);

    /* monochrome profile 1: contrast -2, sharpness +2, filter 6, toning 2, level 2, grain 3, shading -3 */
    memset(&b, 0, sizeof(b));
    b.contrast = 0xfffe;
    b.sharp = 2;
    b.filter = 6;
    b.toning = 2;
    b.level = 2;
    b.grain = 3;
    b.shading = 0xfd;
    natural();
    shot_fields(s, &b, 1, 1);
    CHECK(s[S_MODE] == 12);
    CHECK(s[S_NUMBER] == 1);
    CHECK(get16(S_CONTRAST) == 0xfffe);
    CHECK(get16(S_SHARP) == 2);
    CHECK(get16(S_GRADATION) == 0);
    for (i = 0; i < 12; i++)
        CHECK(get16(S_SAT12 + 2 * i) == 0);
    CHECK(s[S_FILTER] == 6 && s[S_TONING] == 2 && s[S_LEVEL] == 2 && s[S_GRAIN] == 3 && s[S_SHADING] == 0xfd);
    for (i = 0, other = 0; i < S_SIZE; i++)
        other += !m[i] && s[i] != FILL;
    CHECK(other == 0);

    if (failed)
        return 1;
    puts("ok");
    return 0;
}
