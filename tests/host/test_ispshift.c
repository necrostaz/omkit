/* Host test of the sector shifts part (src/platform/om5m2/fw1100/ispshift.h, API 25): over 12 synthetic records of the
 * camera's (every byte its own value), the block's hue shifts and luma additions replace the camera's, and nothing else of
 * the records changes - windows, reciprocals and chroma additions stay the camera's. Also the offsets against the
 * format (docs/formats/isp.md section 5: hue shift, chroma addition, luma addition are the record's last three s16).
 * Prints "ok" or the failed checks */
#include <stdio.h>
#include <string.h>

#include "ispshift.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

static u16 get(const u8 *r, u32 off)
{
    u16 v;

    memcpy(&v, r + off, 2);
    return v;
}

int main(void)
{
    static u8 cam[12 * 24] __attribute__((aligned(4))), before[12 * 24], blk[12 * 24] __attribute__((aligned(4)));
    u32 k, i;

    CHECK(OMK_ISPB_REC_SIZE == 24);
    CHECK(OMK_ISPB_REC_HUE == 18 && OMK_ISPB_REC_CHROMA == 20 && OMK_ISPB_REC_LUMA == 22);
    CHECK(OMK_ISPB_SECTORS + 12 * OMK_ISPB_REC_SIZE == OMK_ISPB_PROFILES);
    CHECK((OMK_ISPB_P_SHIFTS & (OMK_ISPB_P_MATRIX | OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE | OMK_ISPB_P_GAINS |
                                OMK_ISPB_P_SECTORS)) == 0);

    for (i = 0; i < sizeof(cam); i++)
        cam[i] = (u8)(i * 7 + 3);
    memcpy(before, cam, sizeof(cam));
    memset(blk, 0xee, sizeof(blk));         /* the block's other fields must not leak in */
    for (k = 0; k < 12; k++) {
        s16 h = (s16)(1000 * (int)k - 7000), l = (s16)(25 * (int)k - 300);

        memcpy(blk + 24 * k + OMK_ISPB_REC_HUE, &h, 2);
        memcpy(blk + 24 * k + OMK_ISPB_REC_LUMA, &l, 2);
    }
    isp_shifts_put(cam, blk);
    for (k = 0; k < 12; k++) {
        const u8 *r = cam + 24 * k, *b = before + 24 * k;

        CHECK((s16)get(r, OMK_ISPB_REC_HUE) == (s16)(1000 * (int)k - 7000));
        CHECK((s16)get(r, OMK_ISPB_REC_LUMA) == (s16)(25 * (int)k - 300));
        CHECK(get(r, OMK_ISPB_REC_CHROMA) == get(b, OMK_ISPB_REC_CHROMA));
        CHECK(memcmp(r, b, OMK_ISPB_REC_HUE) == 0);     /* windows and reciprocals */
    }
    /* a second publication of zeros brings neutral shifts and still nothing else */
    memset(blk, 0, sizeof(blk));
    isp_shifts_put(cam, blk);
    for (k = 0; k < 12; k++) {
        CHECK(get(cam + 24 * k, OMK_ISPB_REC_HUE) == 0 && get(cam + 24 * k, OMK_ISPB_REC_LUMA) == 0);
        CHECK(memcmp(cam + 24 * k, before + 24 * k, OMK_ISPB_REC_HUE) == 0);
        CHECK(get(cam + 24 * k, OMK_ISPB_REC_CHROMA) == get(before + 24 * k, OMK_ISPB_REC_CHROMA));
    }
    if (failed)
        return 1;
    puts("ok");
    return 0;
}
