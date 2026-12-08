/* Host test of Halation II's requests (src/core/include/omk_fxh2.h): the words of the source's and the addition's
 * requests for a set of settings - the defaults at strengths 1, 3 and 5 and other stills, black and white, no weight,
 * another ring, a larger weight, no depth, a hot red - against the words the PC's model of the same integer plan
 * computed (tests/host/test_fxh2_vec.h, generated); each refusal and its code; the black-and-white tables; the rounded
 * division against a 64-bit host reference; the addresses' checks. Prints "ok", or what failed. */
#include <stdio.h>
#include "omk_types.h"
#include "omk_fxh2.h"
#include "test_fxh2_vec.h"

static int failed;

static void check(int ok, const char *what, const char *name)
{
    if (!ok) {
        fprintf(stderr, "%s: %s\n", name, what);
        failed = 1;
    }
}

static u32 bytes_of(u32 prog)
{
    static const u32 b[4] = {136u, 104u, 116u, 4u * FXH2_FXP_WORDS};

    return prog < 4u ? b[prog] : 0u;
}

static void cases(void)
{
    u32 i, r, k, n;

    for (i = 0; i < H2V_CASES; i++) {
        const struct h2v_case *c = &h2v_cases[i];
        fxh2_plan_t pl;
        fxbh_reqs src, add;
        int e1 = fxh2_source(&c->set, c->strength, &c->shot, H2V_M0, H2V_HSRC, &pl, &src);
        int e2 = fxh2_add(&c->set, c->strength, &c->shot, H2V_M0, H2V_M, H2V_HSRC, &pl, &add);

        check(e1 == FXBH_OK && e2 == FXBH_OK, "refused", c->name);
        if (e1 != FXBH_OK || e2 != FXBH_OK)
            continue;
        n = src.n + add.n;
        check(n == c->n && add.n == 1u, "the requests' count", c->name);
        for (r = 0; r < n && r < c->n; r++) {
            const fxbh_reqs *q = r < src.n ? &src : &add;
            u32 j = r < src.n ? r : r - src.n;

            check(q->prog[j] == c->prog[r], "a request's program", c->name);
            check(q->bytes[j] == bytes_of(c->prog[r]), "a request's size", c->name);
            for (k = 0; k < FXBH_WORDS; k++)
                if (q->w[j][k] != c->w[r][k]) {
                    fprintf(stderr, "%s: request %u word %u: 0x%08x, expected 0x%08x\n", c->name, (unsigned)r,
                            (unsigned)k, (unsigned)q->w[j][k], (unsigned)c->w[r][k]);
                    failed = 1;
                }
        }
    }
}

static void refusals(void)
{
    u32 i;

    for (i = 0; i < H2V_REFUSALS; i++) {
        const struct h2v_ref *c = &h2v_refusals[i];
        fxh2_plan_t pl;
        fxbh_reqs out;
        int e = fxh2_source(&c->set, c->strength, &c->shot, H2V_M0, H2V_HSRC, &pl, &out);

        if (e != c->code) {
            fprintf(stderr, "%s: code %d (%s), expected %d\n", c->name, e, fxh2_why(e), c->code);
            failed = 1;
        }
        check(out.n == 0, "requests with a refusal", c->name);
        e = fxh2_add(&c->set, c->strength, &c->shot, H2V_M0, H2V_M, H2V_HSRC, &pl, &out);
        check(e == c->code && out.n == 0, "the addition's refusal", c->name);
    }
}

/* The black-and-white tables: the case mono4_b holds the model's own */
static void mono(void)
{
    fxh2_set s = H2V_DEF;
    u32 i, k;

    fxh2_mono(&s);
    for (i = 0; i < H2V_CASES; i++)
        if (h2v_cases[i].name[0] == 'm')
            for (k = 0; k < 3; k++)
                check(s.colr[k] == h2v_cases[i].set.colr[k] && s.colc[k] == h2v_cases[i].set.colc[k] &&
                      s.cap[k] == h2v_cases[i].set.cap[k], "the black-and-white tables", "mono");
}

/* fxh2_div against round(num 2^sh / den) half up in 64 bits */
static void division(void)
{
    u32 x = 12345u, i, sh, q;
    int r;

    for (i = 0; i < 200000u; i++) {
        u32 num, den;
        unsigned long long q2;

        x = x * 1103515245u + 12345u;
        num = x >> (i % 13u);
        x = x * 1103515245u + 12345u;
        den = (x >> 1) >> (i % 29u);
        if (!den)
            den = 1u;
        sh = i % 17u;
        q2 = ((unsigned long long)num << (sh + 1u)) / den;
        r = fxh2_div(num, sh, den, &q);
        if (q2 >= (1ull << 32)) {
            check(r == 1, "a division past 32 bits accepted", "div");
        } else {
            check(r == 0 && q == (u32)((q2 + 1u) >> 1), "a division", "div");
        }
        if (failed)
            return;
    }
}

static void addresses(void)
{
    const fxh2_set s = H2V_DEF;
    const fxbh_shot shot = {{1024u, 1024u, 1024u, 1024u}, 4095u, 256u, 192u};
    fxh2_plan_t pl;
    fxbh_reqs out;

    check(fxh2_source(&s, 3, &shot, H2V_M0, H2V_M0 + 64u, &pl, &out) == FXBH_E_ADDR, "hsrc in M0", "addr");
    check(fxh2_source(&s, 3, &shot, H2V_M0, H2V_HSRC + 4u, &pl, &out) == FXBH_E_ADDR, "hsrc not aligned", "addr");
    check(fxh2_add(&s, 3, &shot, H2V_M0, H2V_M, H2V_M + 4u * FXBH_M_STRIDE - 64u, &pl, &out) == FXBH_E_ADDR,
          "hsrc in M", "addr");
    check(fxh2_add(&s, 3, &shot, H2V_M0, H2V_M0, H2V_M0 - FXH2_HSRC, &pl, &out) == FXBH_OK, "hsrc just below M",
          "addr");
    check(FXH2_HSRC == 562176u && FXBH_REQS >= 6u, "the sizes", "addr");
}

int main(void)
{
    cases();
    refusals();
    mono();
    division();
    addresses();
    if (failed)
        return 1;
    puts("ok");
    return 0;
}
