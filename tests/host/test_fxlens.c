/* Host test of the lens on the mosaic (src/core/include/omk_fxlens.h): for each variant and still - the fitted variants of
 * both lens types, every mix of the halo's grids (no level D, no level T, no level at all), black and white, no white
 * balance, the limits' edges - the requests of the stages `lensl` (FXW, then FXD, FXG, FXU) and `lensk` (FXH and FXL by
 * bands) against those the PC's model of the same integer plan computed (test_fxlens_vec.h, generated: the program, the
 * bytes and the CRC-32 of each block), the zeros core writes; each refusal and its code; the height's block; the helpers
 * against a 64-bit host reference; the bands and the places in the working memory. Prints "ok", or what failed. */
#include <stdio.h>
#include "omk_types.h"
#include "omk_fxlens.h"

static int failed;

static void check(int ok, const char *what, const char *name)
{
    if (!ok) {
        fprintf(stderr, "%s: %s\n", name, what);
        failed = 1;
    }
}

typedef struct {
    u32 prog, bytes, crc;
} fxlens_vreq;

enum { V_FXD, V_FXG, V_FXU, V_FXW, V_FXH, V_FXL, V_FXGM, V_FXA, V_FXO };

typedef struct {
    const char *name;
    const u8 *rec;
    u32 rec_bytes, mono;
    fxlens_shot shot;
    u32 nb;
    const fxlens_vreq *req;
    u32 n, nll, m_written, lay_bytes, zeros;
    u32 z[2][2];
} fxlens_vcase;

typedef struct {
    const char *name;
    const u8 *rec;
    u32 rec_bytes, mono;
    fxlens_shot shot;
    int code;
} fxlens_vbad;

typedef struct {
    fxlens_shot shot;
    u32 y, n, x0, w, crc;
} fxlens_vfxb;

#include "test_fxlens_vec.h"

#define A_M0 0x10000000u
#define A_M 0x11000000u
#define A_SCRATCH 0x12000000u
#define A_GEO 0x13000000u
#define A_RAW 0x14000000u
#define A_COPY 0x15000000u
#define A_LAY 0x16000000u

static u32 crc32(const void *p, u32 n)
{
    const u8 *b = (const u8 *)p;
    u32 c = 0xffffffffu, i, k;

    for (i = 0; i < n; i++) {
        c ^= b[i];
        for (k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* The block's bytes as the engine reads them (little-endian words) */
static u32 crc_words(const u32 *w, u32 bytes)
{
    u8 b[2048];
    u32 i;

    for (i = 0; i < bytes; i++)
        b[i] = (u8)(w[i / 4] >> (8 * (i % 4)));
    return crc32(b, bytes);
}

static fxlens_ll ll;
static fxbh_reqs tmp;
static u32 blk[FXLENS_FXL_WORDS];

static void one(const fxlens_vcase *c, u32 at, u32 prog, const u32 *w, u32 bytes, u32 *k)
{
    char what[96];

    if (*k >= c->n) {
        snprintf(what, sizeof(what), "request %u past the model's %u", *k, c->n);
        check(0, what, c->name);
        return;
    }
    if (c->req[*k].prog != prog || c->req[*k].bytes != bytes || c->req[*k].crc != crc_words(w, bytes)) {
        snprintf(what, sizeof(what), "request %u (at %u): prog %u bytes %u crc %08x, the model's %u %u %08x", *k, at, prog,
                 bytes, crc_words(w, bytes), c->req[*k].prog, c->req[*k].bytes, c->req[*k].crc);
        check(0, what, c->name);
    }
    (*k)++;
}

static void test_cases(void)
{
    u32 i, k, j, d0, b, i0, n, kk, rows;
    fxlens_rec r;
    fxlens_tab t;
    fxlens_lk lk;
    char what[96];

    for (i = 0; i < sizeof(fxlens_vcases) / sizeof(fxlens_vcases[0]); i++) {
        const fxlens_vcase *c = &fxlens_vcases[i];

        if (fxlens_parse(c->rec, c->rec_bytes, &r) || fxlens_tables(&r, c->mono, &t)) {
            check(0, "refused", c->name);
            continue;
        }
        if (fxlens_lensl(&t, &c->shot, A_M0, A_M, A_SCRATCH, A_GEO, &ll, &tmp)) {
            check(0, "lensl refused", c->name);
            continue;
        }
        check(ll.lay.bytes == c->lay_bytes, "the working memory's bytes", c->name);
        check(ll.m_written == c->m_written, "M written", c->name);
        check(ll.zeros == c->zeros, "zeros' count", c->name);
        for (j = 0; j < ll.zeros && j < c->zeros; j++)
            check(ll.zoff[j] == c->z[j][0] && ll.zbytes[j] == c->z[j][1], "zeros", c->name);
        check(ll.fxw + ll.n == c->nll, "lensl's requests", c->name);
        k = 0;
        for (j = 0; j < ll.fxw; j++) {
            check(!fxlens_fxw_req(&ll, &t, j, blk, &d0, &n), "FXW refused", c->name);
            one(c, j, V_FXW, blk, FXLENS_FXW_BYTES, &k);
        }
        for (j = 0; j < ll.n; j++)
            if (ll.prog[j] == FXLENS_FXO) {
                fxlens_fxo_words(&t, ll.w[j], blk);
                one(c, j, V_FXO, blk, FXLENS_FXO_BYTES, &k);
            } else {
                one(c, j, ll.prog[j] == FXLENS_FXGM ? V_FXGM : ll.prog[j] == FXLENS_FXA ? V_FXA : ll.prog[j], ll.w[j],
                    ll.bytes[j], &k);
            }
        if (fxlens_kernel(&t, &c->shot, &lk)) {
            check(0, "lensk refused", c->name);
            continue;
        }
        for (b = 0; (n = fxlens_band(c->nb, b, &i0)) != 0; b++) {
            for (kk = 0; kk < n + 2u * FXLENS_LAY_PAD; kk += FXLENS_FXH_ROWS) {
                rows = n + 2u * FXLENS_LAY_PAD - kk < FXLENS_FXH_ROWS ? n + 2u * FXLENS_LAY_PAD - kk : FXLENS_FXH_ROWS;
                fxlens_fxh_words(&lk, A_RAW, A_LAY + kk * FXLENS_LAY_ROW, i0 - FXLENS_LAY_PAD + kk, rows, blk);
                one(c, i0, V_FXH, blk, FXLENS_FXH_BYTES, &k);
            }
            check(!fxlens_fxl_words(&lk, &t, A_LAY, A_COPY + 2u * i0 * FXLENS_RAW_PITCH, i0, n, 0, FXLENS_RIBBONS, A_GEO,
                                    blk), "FXL refused", c->name);
            one(c, i0, V_FXL, blk, FXLENS_FXL_BYTES, &k);
        }
        if (k != c->n) {
            snprintf(what, sizeof(what), "%u requests, the model's %u", k, c->n);
            check(0, what, c->name);
        }
    }
}

static int code_of(const fxlens_vbad *c)
{
    fxlens_rec r;
    fxlens_tab t;
    fxlens_layer lp;
    fxlens_lk lk;
    int rc;

    if ((rc = fxlens_parse(c->rec, c->rec_bytes, &r)) != 0 || (rc = fxlens_tables(&r, c->mono, &t)) != 0 ||
        (rc = fxlens_layer_plan(&t, &c->shot, &lp)) != 0)
        return rc;
    return fxlens_kernel(&t, &c->shot, &lk);
}

static void test_refusals(void)
{
    u32 i;
    int rc;
    char what[64];
    fxlens_rec r;
    fxlens_tab t;
    fxlens_lk lk;
    fxlens_shot s = {{1024, 1024, 1024, 1024}, 4095, 256, 192};

    for (i = 0; i < sizeof(fxlens_vbad_cases) / sizeof(fxlens_vbad_cases[0]); i++) {
        rc = code_of(&fxlens_vbad_cases[i]);
        snprintf(what, sizeof(what), "code %d (%s), the model's %d", rc, fxlens_why(rc), fxlens_vbad_cases[i].code);
        check(rc == fxlens_vbad_cases[i].code, what, fxlens_vbad_cases[i].name);
    }
    if (fxlens_parse(fxlens_vcases[0].rec, fxlens_vcases[0].rec_bytes, &r) || fxlens_tables(&r, 0, &t) ||
        fxlens_kernel(&t, &s, &lk)) {
        check(0, "the first case refused", "fxl");
        return;
    }
    for (i = 0; i < sizeof(fxlens_vfxl_bad) / sizeof(fxlens_vfxl_bad[0]); i++)
        check(fxlens_fxl_words(&lk, &t, A_LAY, A_COPY, fxlens_vfxl_bad[i][0], fxlens_vfxl_bad[i][1], fxlens_vfxl_bad[i][2],
                               fxlens_vfxl_bad[i][3], A_GEO, blk) == FXLENS_E_ADDR, "a bad request taken", "fxl");
    check(fxlens_lensl(&t, &s, A_M0 + 4, A_M, A_SCRATCH, A_GEO, &ll, &tmp) == FXLENS_E_ADDR, "an address not 64-aligned",
          "lensl");
    check(fxlens_fxw_words(&ll, &t, 243, 1, blk) == FXLENS_E_ADDR && fxlens_fxw_words(&ll, &t, 0, 245, blk) ==
          FXLENS_E_ADDR && fxlens_fxw_words(&ll, &t, 0, 0, blk) == FXLENS_E_ADDR, "FXW's rows", "fxw");
}

static void test_helpers(void)
{
    u8 geo[FXLENS_GEO_BYTES];
    u32 i, n, w[FXBH_RMAX + 1], off;
    s32 d;
    long long a, b;
    unsigned long long q;

    for (i = 0; i < FXLENS_GEO_WORDS; i++) {
        geo[2 * i] = (u8)fxlens_geo_word(i);
        geo[2 * i + 1] = (u8)(fxlens_geo_word(i) >> 8);
    }
    check(FXLENS_GEO_BYTES == FXLENS_VGEO_BYTES && crc32(geo, FXLENS_GEO_BYTES) == FXLENS_VGEO_CRC, "the model's block",
          "geometry");
    for (d = -8000; d <= 8000; d++) {
        q = ((((unsigned long long)((long long)d * d)) >> 4) * 3273u + 65536u) >> 17;
        if (fxlens_q2(d) != (q > 65535u ? 65535u : (u32)q)) {
            check(0, "q2 against 64 bits", "helpers");
            break;
        }
    }
    for (a = -70000; a <= 70000; a += 7)
        for (n = 0; n < 20; n += 3)
            if (fxlens_asr((s32)a, n) != (s32)(a >= 0 ? a >> n : -((-a + (1ll << n) - 1) >> n)))
                check(0, "asr", "helpers");
    for (a = 0; a < (1 << 24); a += 9973)
        for (b = (1 << 23) + 1; b < 3 * (1 << 23); b += 1048573) {
            q = ((((unsigned long long)a << 17) / (unsigned long long)b) + 1u) >> 1;
            if (fxlens_div_sh((u32)a, 16, (u32)b) != (u32)q)
                check(0, "div_sh against 64 bits", "helpers");
        }
    for (a = 0; a <= 65536; a += 4099)
        for (b = 0; b <= 65536; b += 4097) {
            q = ((((unsigned long long)a * (unsigned long long)b) >> 1) + 65536u) >> 17;
            if (fxlens_q14of((u32)a, (u32)b) != (u32)q)
                check(0, "q14 against 64 bits", "helpers");
        }
    check(fxlens_q14of(65536, 65536) == 16384 && fxlens_q14of(65536, 1) == 0, "q14's ends", "helpers");
    for (i = 0; i < sizeof(fxlens_vscratch) / sizeof(fxlens_vscratch[0]); i++)
        check(fxlens_lensk_bytes(FXLENS_BANDS + i) == fxlens_vscratch[i], "the bands' working memory", "lensk");
    for (i = 0; i < sizeof(fxlens_vgauss) / sizeof(fxlens_vgauss[0]); i++) {
        u8 wb[64];
        u32 k;

        check(!fxbh_gauss(fxlens_vgauss[i][0], 16, &n, w) && n == fxlens_vgauss[i][1], "passes", "gauss");
        for (k = 0; k < 64; k++)
            wb[k] = (u8)(w[k / 4] >> (8 * (k % 4)));
        check(crc32(wb, 64) == fxlens_vgauss[i][2], "weights", "gauss");
    }
    /* the bands: 5 by default, more when the room is less (one more band costs 8 pairs of FXH and a request) */
    check(fxlens_bands_for(fxlens_lensk_bytes(5)) == 5 && fxlens_bands_for(fxlens_lensk_bytes(5) - 1) == 6 &&
          fxlens_bands_for(5u << 20) == 9 && fxlens_bands_for(1u << 20) == 0, "bands for the room", "lensk");
    for (i = 0, n = 0; i < 16; i++) {
        u32 i0, k = fxlens_band(16, i, &i0);

        check(k && !(k & 3) && i0 == FXLENS_PAIR0 + n, "a band", "lensk");
        n += k;
    }
    check(n == FXLENS_PAIR1 - FXLENS_PAIR0, "the bands' pairs", "lensk");
    /* the room and the place in a range across a bank of 128 MiB: the camera's lease at 0xd7adc000 */
    check(fxlens_room(0xd7adc000u, 10202112u, 0x08000000u, &off) == 0xd8000000u - 0xd7adc000u && off == 0,
          "the room below", "bank");
    check(fxlens_room(0xd7f00000u, 10202112u, 0x08000000u, &off) == 10202112u - 0x100000u && off == 0x100000u,
          "the room above", "bank");
    check(fxlens_room(0xd0000000u, 10202112u, 0x08000000u, &off) == 10202112u && off == 0, "no bank", "bank");
    check(fxlens_place(0xd7adc000u, 10202112u, 0x08000000u, 1800000u) == 0 &&
          fxlens_place(0xd7f00000u, 10202112u, 0x08000000u, 1800000u) == 0x100000u &&
          fxlens_place(0xd7e00000u, 10202112u, 0x08000000u, 9000000u) == 0, "the place", "bank");
}

/* `lensl`'s estimate and a record without a kernel against the model's; FXB's blocks */
static void test_est(void)
{
    u32 i, up, lv, w[FXLENS_FXB_WORDS], k;
    fxlens_rec r;
    fxlens_tab t;
    fxlens_lk lk;

    for (i = 0; i < sizeof(fxlens_vcases) / sizeof(fxlens_vcases[0]); i++) {
        const fxlens_vcase *c = &fxlens_vcases[i];

        if (fxlens_parse(c->rec, c->rec_bytes, &r) || fxlens_tables(&r, c->mono, &t))
            continue;
        up = fxlens_lensl_us(&t, &lv);
        check(up == fxlens_vest[i][0] && lv == fxlens_vest[i][1], "lensl's estimate", c->name);
        check(fxlens_nocore(&t) == fxlens_vest[i][2], "no kernel", c->name);
    }
    for (i = 0; i < sizeof(fxlens_vfxb_cases) / sizeof(fxlens_vfxb_cases[0]); i++) {
        const fxlens_vfxb *c = &fxlens_vfxb_cases[i];

        for (k = 0; k < 4; k++)
            lk.b8[k] = 2u * c->shot.black_q[k];
        lk.white = c->shot.white;
        fxlens_fxb_words(&lk, A_RAW, A_COPY, FXLENS_RAW_PITCH, c->y, c->n, c->x0, c->w, w);
        check(crc32(w, FXLENS_FXB_BYTES) == c->crc, "FXB's block", "fxb");
    }
}

int main(void)
{
    test_cases();
    test_refusals();
    test_helpers();
    test_est();
    if (!failed)
        printf("ok\n");
    return failed;
}
