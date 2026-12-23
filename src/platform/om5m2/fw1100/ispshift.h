/* The sector shifts part of an ISP block (OMK_ISPB_P_SHIFTS, API 25): the hue shift and the luma addition of each of the 12
 * sector records replace the camera's own in S; the windows, reciprocals, chroma additions, the enable mask and the weight
 * tables stay what the camera's colour builder made. Shared by ispdrv.c (the writer hook) and the host test. The records
 * are S+688.. on fw1100 (ispdrv.c S_RECORDS); src is the block's records as published (desc_t.rec). */
#ifndef ISPSHIFT_H
#define ISPSHIFT_H

#include "omk_types.h"
#include "omk_ispb.h"

static inline void isp_shifts_put(u8 *recs, const volatile u8 *src)
{
    u32 k;

    for (k = 0; k < 12; k++) {
        u8 *r = recs + OMK_ISPB_REC_SIZE * k;
        const volatile u8 *q = src + OMK_ISPB_REC_SIZE * k;

        *(u16 *)(r + OMK_ISPB_REC_HUE) = *(const volatile u16 *)(q + OMK_ISPB_REC_HUE);
        *(u16 *)(r + OMK_ISPB_REC_LUMA) = *(const volatile u16 *)(q + OMK_ISPB_REC_LUMA);
    }
}

#endif
