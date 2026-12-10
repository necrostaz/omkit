/* Host test of FILMLOOK's colour filter of black-and-white presets (src/modules/filmlook/edits.c: edits_filter_row,
 * edits_apply). The filter in front of the film: one row of luma weights w = y P F (y the BT.601 weights x 256, P the
 * preset's matrix in Q7, F the camera's filter matrix in Q8) written into all three rows. Checked:
 *  - every black-and-white preset of the folder given (TRIX, HP5SC, OLDORTHO, TRIXHC...) and the identity matrix, with
 *    all 8 filters at 3 levels: the three rows equal, the row sums to 128, every weight within 1 step of the real
 *    number's (the remainder given to the largest remainders), the block black and white after it, its other parts
 *    (gains, curves, sectors) untouched;
 *  - the identity matrix (no matrix part): the camera's own Monotone with that filter, y F;
 *  - filter 0: the block untouched; a colour preset: untouched, EDITS_FILTER_COLOUR;
 *  - |P| = 1024 everywhere: no overflow (the same as 64-bit arithmetic), 1025: EDITS_FILTER_RANGE, untouched;
 *  - the worked example of the design: TRIX-like rows (18, 38, 72), Red level 2 -> (123, -15, 20).
 *   test_filter <presets dir>
 * Prints "ok" or the failed checks */
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "edits.h"
#include "ispfile.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #c, what);  \
            failed++;                                                           \
        }                                                                       \
    } while (0)

static const char *what = "";

static s32 rd(const u8 *b, u32 off)
{
    return (s16)(b[off] | b[off + 1] << 8);
}

static void wr(u8 *b, u32 off, s32 v)
{
    b[off] = (u8)v;
    b[off + 1] = (u8)(v >> 8);
}

/* A block with the matrix m (0: no matrix part), the gains, a few curve bytes */
static void block(u8 *b, const s32 *m, u32 cb, u32 cr)
{
    u32 i;

    memset(b, 0, OMK_ISPB_SIZE);
    for (i = 0; i < OMK_ISPB_SIZE; i++)
        b[i] = (u8)(i * 7 + 3);             /* everything the filter must not touch */
    wr(b, OMK_ISPB_LAYOUT, 1);
    wr(b, OMK_ISPB_PRESENT, (m ? OMK_ISPB_P_MATRIX : 0) | OMK_ISPB_P_GAMMA | OMK_ISPB_P_TONE | OMK_ISPB_P_GAINS);
    for (i = 0; i < 9; i++)
        wr(b, OMK_ISPB_MATRIX + 2 * i, m ? m[i] : 0x5555);
    wr(b, OMK_ISPB_CB, cb);
    wr(b, OMK_ISPB_CR, cr);
}

/* The filter on block b: every check above that holds for any black-and-white block */
static void check_filtered(const u8 *b)
{
    static const double y[3] = {77, 150, 29};
    u8 w[OMK_ISPB_SIZE];
    edits_t e;
    double p[9], real[3], a[3];
    s32 fq[9], row[3];
    u32 f, l, i, k, c;

    for (i = 0; i < 9; i++)
        p[i] = rd(b, OMK_ISPB_PRESENT) & OMK_ISPB_P_MATRIX ? rd(b, OMK_ISPB_MATRIX + 2 * i) : i % 4 ? 0 : 128;
    for (f = 1; f <= 8; f++)
        for (l = 1; l <= 3; l++) {
            memcpy(w, b, OMK_ISPB_SIZE);
            memset(&e, 0, sizeof(e));
            e.filter = (u8)f;
            e.level = (u8)l;
            CHECK(edits_apply(w, &e) == EDITS_FILTER_ON);
            CHECK(omk_ispb_mono(w));
            CHECK(rd(w, OMK_ISPB_PRESENT) & OMK_ISPB_P_MATRIX);
            CHECK(!memcmp(w + OMK_ISPB_CB, b + OMK_ISPB_CB, OMK_ISPB_SIZE - OMK_ISPB_CB));
            edits_filter_q8(f, l, fq);
            for (k = 0; k < 3; k++)
                for (i = 0, a[k] = 0; i < 3; i++)
                    a[k] += y[i] * p[i * 3 + k];
            for (c = 0; c < 3; c++) {
                for (k = 0, real[c] = 0; k < 3; k++)
                    real[c] += a[k] * fq[k * 3 + c];
                real[c] /= 65536.0;
            }
            for (c = 0, i = 0; c < 3; c++) {
                row[c] = rd(w, OMK_ISPB_MATRIX + 2 * c);
                CHECK(row[c] == rd(w, OMK_ISPB_MATRIX + 6 + 2 * c) && row[c] == rd(w, OMK_ISPB_MATRIX + 12 + 2 * c));
                i += (u32)row[c];
            }
            CHECK(i == 128);
            if (fabs(real[0] + real[1] + real[2] - 128) < 1.5)   /* a file whose rows sum to 128: within a step */
                for (c = 0; c < 3; c++)
                    CHECK(fabs(row[c] - real[c]) < 1.0 + 1e-9);
        }
}

static int load(const char *path, u8 *out)
{
    static u8 buf[16384];
    const u8 *ispb;
    u32 ispb_n;
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (n >= sizeof(buf) || isp_check(buf, (u32)n, &ispb, &ispb_n, 0, 0) || ispb_n != OMK_ISPB_SIZE)
        return 0;
    memcpy(out, ispb, OMK_ISPB_SIZE);
    return 1;
}

int main(int argc, char **argv)
{
    static const s32 trix[9] = {18, 38, 72, 18, 38, 72, 18, 38, 72};
    static const s32 colour[9] = {80, 41, 7, 5, 101, 22, 7, 13, 108};
    u8 b[OMK_ISPB_SIZE], w[OMK_ISPB_SIZE];
    s32 big[9], fq[9], c;
    s16 row[3];
    long long a[3], v;
    edits_t e;
    DIR *d;
    struct dirent *de;
    char path[1024];
    u32 mono = 0, i, k, f, l;

    if (argc < 2)
        return 2;
    /* the identity (no matrix part): the camera's own Monotone, y F, within a step */
    what = "identity";
    block(b, 0, 0, 0);
    check_filtered(b);
    for (f = 1; f <= 8; f++) {
        edits_filter_q8(f, 2, fq);
        memcpy(w, b, OMK_ISPB_SIZE);
        memset(&e, 0, sizeof(e));
        e.filter = (u8)f;
        e.level = 2;
        edits_apply(w, &e);
        for (c = 0; c < 3; c++)
            CHECK(fabs(rd(w, OMK_ISPB_MATRIX + 2 * c) - (77.0 * fq[c] + 150.0 * fq[3 + c] + 29.0 * fq[6 + c]) / 512) < 1.0);
    }
    /* the worked example */
    what = "example";
    block(b, trix, 0, 0);
    CHECK(edits_filter_row(b, 3, 2, row, 0) == EDITS_FILTER_ON && row[0] == 123 && row[1] == -15 && row[2] == 20);
    check_filtered(b);
    /* filter 0, a colour preset */
    what = "none";
    memcpy(w, b, OMK_ISPB_SIZE);
    memset(&e, 0, sizeof(e));
    CHECK(edits_apply(w, &e) == EDITS_FILTER_NONE && !memcmp(w, b, OMK_ISPB_SIZE));
    what = "colour";
    block(b, colour, 136, 172);
    memcpy(w, b, OMK_ISPB_SIZE);
    e.filter = 3;
    e.level = 2;
    CHECK(edits_apply(w, &e) == EDITS_FILTER_COLOUR && !memcmp(w, b, OMK_ISPB_SIZE));
    /* the bounds: |P| = 1024 as 64-bit arithmetic has it, 1025 refused */
    what = "bounds";
    for (k = 0; k < 4; k++) {
        for (i = 0; i < 9; i++)
            big[i] = (k >> (i % 3 == 1)) & 1 ? -1024 : 1024;
        block(b, big, 0, 0);
        for (f = 1; f <= 8; f++)
            for (l = 1; l <= 3; l++) {
                s32 d = 0;

                CHECK(edits_filter_row(b, f, l, row, &d) == EDITS_FILTER_ON);
                edits_filter_q8(f, l, fq);
                for (c = 0; c < 3; c++)
                    a[c] = 256LL * big[c];
                for (c = 0, v = 0; c < 3; c++) {
                    long long wc = a[0] * fq[c] + a[1] * fq[3 + c] + a[2] * fq[6 + c];
                    long long q = wc >= 0 ? wc / 65536 : -((-wc + 65535) / 65536);

                    CHECK(wc > -(1LL << 31) && wc < (1LL << 31));
                    CHECK(llabs(row[c] - q - d / 3) <= 2);   /* the floor and its share of what it left */
                    v += row[c];
                }
                CHECK(v == 128);
            }
    }
    big[4] = 1025;
    block(b, big, 0, 0);
    memcpy(w, b, OMK_ISPB_SIZE);
    CHECK(edits_apply(w, &e) == EDITS_FILTER_RANGE && !memcmp(w, b, OMK_ISPB_SIZE));
    /* the bundled presets: every black-and-white one */
    d = opendir(argv[1]);
    if (!d)
        return 2;
    while ((de = readdir(d)) != 0) {
        size_t n = strlen(de->d_name);

        if (n < 5 || strcmp(de->d_name + n - 4, ".ISP"))
            continue;
        snprintf(path, sizeof(path), "%s/%s", argv[1], de->d_name);
        what = de->d_name;
        CHECK(load(path, b));
        if (!omk_ispb_mono(b))
            continue;
        mono++;
        check_filtered(b);
    }
    closedir(d);
    what = "presets";
    CHECK(mono >= 4);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
