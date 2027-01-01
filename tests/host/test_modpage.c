/* MODPAGE (src/platform/om5m2/fw1100/ext/modpage) over a made-up memory of the firmware: its texts, and the page and the
 * list followed through the changed tables as the firmware's readers do, from the Gear tab to the function OK calls.
 *   test_modpage <claims.txt> [<unpacked firmware> <its address>]
 * Without the firmware the tables are noise with our CRCs, which is all the page asks of them, but for the two screens
 * it copies. With it (not in this tree) they are the camera's own. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
typedef unsigned int menu_u32;
static menu_u32 menu_word(menu_u32 a);      /* what the menu reads through its cache */
#define MENU_WORD(a) menu_word(a)
#include "../../src/platform/om5m2/fw1100/ext/modpage/rows.c"
#include "../../src/platform/om5m2/fw1100/ext/modpage/modpage.c"

#define LO 0x60000000u
#define SIZE 0x2000000u
static u8 *mem, *start;
static int failed, checks, real_fw;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* An address of the camera, or one of ours: the test is linked below 4 GB, as the camera's are 32 bits */
static void *at(u32 a) { return a >= LO && a < LO + SIZE ? mem + (a - LO) : (void *)(uptr)a; }
static u32 r32(u32 a) { u32 v; memcpy(&v, at(a), 4); return v; }
static u32 r16(u32 a) { u16 v; memcpy(&v, at(a), 2); return v; }
static void w32(u32 a, u32 v) { memcpy(at(a), &v, 4); }
static u32 old_line, old_value;             /* a word whose cache line is older than the memory */
static menu_u32 menu_word(menu_u32 a) { return a == old_line ? old_value : r32(a); }

/* The service, as modsw.c answers */
static struct { int n; omk_modsw_setting s[SET_MAX + 1]; } st[1 + LIST_MAX];
static omk_modsw_row sw[1 + LIST_MAX];
static u32 nsw, sw_state;
static const char *sw_why;
static int locks, refuse;
static int s_count(void) { CHECK(!locks); return sw_why ? 0 : (int)nsw; }
static int s_why(const char **out) { if (!sw_why) return -1; *out = sw_why; return 0; }
static int s_row(u32 i, omk_modsw_row *o) { CHECK(!locks); if (i >= nsw) return -1; *o = sw[i]; return 0; }
static int s_set(u32 i, int on) { if (i >= nsw || sw[i].fixed || refuse) return -1; sw[i].on = !!on; return 0; }
static int s_state(u32 *out) { *out = sw_state; return 0; }
static int s_sets(u32 i) { CHECK(!locks && !sw_why); return i < nsw ? st[i].n : -1; }
static int s_get(u32 i, u32 j, omk_modsw_setting *o) { if (i >= nsw || (int)j >= st[i].n) return -1; *o = st[i].s[j]; return 0; }
static int s_put(u32 i, u32 j, int on)
{
    CHECK(i < nsw && (int)j < st[i].n && !st[i].s[j].fixed);
    if (refuse)
        return -1;
    st[i].s[j].on = !!on;
    return 0;
}
static const omk_modsw service = {2, sizeof(omk_modsw), s_count, s_why, s_row, s_set, s_state, s_sets, s_get, s_put};

static struct { u32 at, stock, value; } claimed[80];
static struct { u32 at, len; u8 stock[6]; void *to; } jumped[4];
static u32 njumped;
static u32 nclaimed, reg_at, reg_len, posts, old_service, commit_rc;
static int committed;
static void (*tick_fn)(void *);
static char said[4096];

static void f_log(omk_mod *m, int level, const char *fmt, ...)
{
    va_list ap;
    char t[256];

    (void)m, (void)level;
    va_start(ap, fmt);
    vsnprintf(t, sizeof(t), fmt, ap);
    va_end(ap);
    if (strlen(said) + strlen(t) + 2 < sizeof(said))
        strcat(strcat(said, t), "\n");
    if (getenv("VERBOSE"))
        printf("    %s\n", t);
}
static int f_find(omk_mod *m, const char *name, u32 v, const void **t, u32 *size)
{
    (void)m;
    CHECK(!strcmp(name, "core.modules") && v == 2);
    *t = &service, *size = sizeof(service);
    return old_service ? -1 : 0;
}
static int f_every(omk_mod *m, u32 ms, void (*fn)(void *), void *ctx) { (void)m, (void)ctx; CHECK(ms >= 250); tick_fn = fn; return 0; }
static int h_begin(omk_mod *m) { (void)m; return 3; }
static int h_word(int c, u32 a, u32 stock, u32 value)
{
    CHECK(c == 3 && nclaimed < 80 && !(a & 3) && !committed);
    claimed[nclaimed].at = a, claimed[nclaimed].stock = stock, claimed[nclaimed++].value = value;
    return 0;
}
static int h_jump(int c, u32 a, const u8 *stock, u32 n, void *to)
{
    CHECK(c == 3 && njumped < 4 && n == 6 && (a >> 4) == ((a + n - 1) >> 4) && !committed);
    jumped[njumped].at = a, jumped[njumped].to = to, jumped[njumped].len = n;
    memcpy(jumped[njumped++].stock, stock, n);
    return 0;
}
void modpage_kept(void) {}
void modpage_keep(void) {}
void modpage_opens(void) {}
static int h_region(int c, u32 a, u32 n) { CHECK(c == 3); reg_at = a, reg_len = n; return 0; }
static int h_commit(int c)
{
    u32 i;

    CHECK(c == 3 && !committed);
    if (commit_rc)
        return (int)commit_rc;
    for (i = 0; i < nclaimed; i++)
        if (r32(claimed[i].at) != claimed[i].stock)
            return -2;
    for (i = 0; i < njumped; i++)
        if (memcmp(at(jumped[i].at), jumped[i].stock, jumped[i].len))
            return -2;
    for (i = 0; i < nclaimed; i++)
        w32(claimed[i].at, claimed[i].value);
    for (i = 0; i < njumped; i++)
        *(u8 *)at(jumped[i].at) = 0xdc;
    committed = 1;
    return 0;
}
static int no_set;
static int h_set(int c, u32 a, u32 expect, u32 v)
{
    u32 i;

    for (i = 0; i < nclaimed && claimed[i].at != a; i++)
        ;
    if (c != 3 || !committed || no_set || (i == nclaimed && (a < reg_at || a + 4 > reg_at + reg_len)))
        return -1;
    if (r32(a) != expect)
        return -2;
    w32(a, v);
    return 0;
}
static u32 f_lock(void) { CHECK(!locks); locks++; return 0; }
static void f_unlock(u32 s) { (void)s; locks--; }
static int f_read(u32 a, u8 *o, u32 n) { if (a < LO || a + n > LO + SIZE) return -1; memcpy(o, at(a), n); return 0; }
void modpage_post(u32 e, u32 d) { CHECK(e == 0x971d && !d && !locks); posts++; }
/* modpage.s: the functions of the rows, here a number each */
#define PAGE_FN 0x1000u
#define LIST_FN 0x2000u
const u32 modpage_page_ok[PAGE_MAX] = {PAGE_FN, PAGE_FN + 1, PAGE_FN + 2, PAGE_FN + 3, PAGE_FN + 4};
const u32 modpage_list_ok[LIST_MAX] = {LIST_FN, LIST_FN + 1, LIST_FN + 2, LIST_FN + 3, LIST_FN + 4, LIST_FN + 5, LIST_FN + 6,
    LIST_FN + 7, LIST_FN + 8, LIST_FN + 9, LIST_FN + 10, LIST_FN + 11, LIST_FN + 12, LIST_FN + 13, LIST_FN + 14, LIST_FN + 15};
#define MODS_FN 0x3000u
#define SETS_FN 0x4000u
#define FNS(f) f, f + 1, f + 2, f + 3, f + 4, f + 5, f + 6, f + 7
const u32 modpage_mods_ok[LIST_MAX] = {FNS(MODS_FN), FNS(MODS_FN + 8)}, modpage_sets_ok[SET_MAX] = {FNS(SETS_FN)};
static volatile u8 *gui;

static int init(void)
{
    static omk_api a;
    static omk_ext_api e;
    static omk_mod *m;

    a.version = 28, a.size = sizeof(a), a.log = f_log, a.svc_find = f_find, a.every = f_every;
    e.version = 1, e.size = sizeof(e), e.hook_begin = h_begin, e.hook_word = h_word, e.hook_region = h_region, e.hook_jump = h_jump;
    e.hook_commit = h_commit, e.word_set = h_set, e.lock = f_lock, e.unlock = f_unlock, e.code_read = f_read;
    memcpy(mem, start, SIZE);
    njumped = nclaimed = reg_at = reg_len = posts = 0;
    committed = 0;
    said[0] = 0;
    tick_fn = 0;
    ok_state = chosen = renewals = 0;
    memset(&text, 0, sizeof(text));
    memset(page_acts, 0, sizeof(page_acts)), memset(list_acts, 0, sizeof(list_acts));
    return ext_init(&a, (omk_mod *)&m, &e);
}

static void sws(u32 n)                      /* n modules: M01 on and running, M02 off, ... */
{
    u32 i;

    memset(sw, 0, sizeof(sw)), memset(st, 0, sizeof(st));
    nsw = 1 + n;
    strcpy(sw[0].name, "ENABLED");
    sw[0].on = sw[0].start = 1;
    for (i = 1; i <= n; i++) {
        snprintf(sw[i].name, sizeof(sw[i].name), "MODULE%02u", i);
        sw[i].on = sw[i].start = sw[i].runs = i & 1;
    }
    sw_why = 0;
    sw_state = refuse = 0;
}

/* k settings of module i: L0 on, L1 off, ...; of 4 and more the last two cannot be changed */
static void give(u32 i, int k)
{
    int j;

    st[i].n = k;
    for (j = 0; j < k; j++) {
        omk_modsw_setting *s = &st[i].s[j];

        snprintf(s->key, sizeof(s->key), "k%d", j);
        snprintf(s->label, sizeof(s->label), "M%02u label   0%u", i % 100u, (u32)j % 10u);
        s->on = s->start = !(j & 1);
        s->fixed = k < 4 ? 0 : j == k - 1 ? OMK_MODSW_NO_LINE : j == k - 2 ? OMK_MODSW_ODD : 0;
    }
}

/* A made-up firmware: noise, the words described, two screens to copy, the last four bytes of each table so that its CRC
 * is the described one */
static void crc_to(u32 a, u32 len, u32 want)
{
    u32 bit, i, j, base, m[32], id[32], v = 0;

    w32(a + len - 4, 0);
    base = crc32(at(a), len) ^ want;
    for (bit = 0; bit < 32; bit++) {        /* the CRC is linear in these bits */
        w32(a + len - 4, 1u << bit);
        m[bit] = crc32(at(a), len) ^ want ^ base;
        id[bit] = 1u << bit;
    }
    for (i = 0; i < 32; i++) {
        for (j = i; j < 32 && !(m[j] >> i & 1); j++)
            ;
        if (j == 32)
            abort();
        bit = m[i], m[i] = m[j], m[j] = bit;
        bit = id[i], id[i] = id[j], id[j] = bit;
        for (j = 0; j < 32; j++)
            if (j != i && m[j] >> i & 1)
                m[j] ^= m[i], id[j] ^= id[i];
    }
    for (i = 0; i < 32; i++)
        if (base >> i & 1)
            v ^= id[i];
    w32(a + len - 4, v);
    if (crc32(at(a), len) != want)
        abort();
}

static const struct { u32 at, len, crc; } tables[] = {
    {SCREENS, 36 * NSCREENS, CRC_SCREENS}, {ROW_IDS, 8 * NROW_IDS, CRC_ROW_IDS}, {BUILDERS, 8 * NBUILDERS, CRC_BUILDERS},
    {RECORDS, 16 * NRECORDS, CRC_RECORDS}, {GEAR_IDS, 2 * NGEAR, CRC_GEAR_IDS}, {GEAR_ROWS, 2 * NGEAR, CRC_GEAR_ROWS},
    {TRANS, 24 * NTRANS, CRC_TRANS}, {LIST_SCREENS, 4 * NLISTS, CRC_LIST_SCREENS}, {LIST_RECORDS, 20 * NLISTS, CRC_LIST_RECORDS},
};
#define NTABLES (sizeof(tables) / sizeof(tables[0]))

static void make_up(void)
{
    u32 i, k, s = 1;

    for (i = 0; i < NTABLES; i++) {
        for (k = 0; k < tables[i].len; k++)
            *(u8 *)at(tables[i].at + k) = (u8)((s = s * 1103515245 + 12345) >> 16);
        if (tables[i].at == SCREENS) {
            w32(SCREENS + 36 * 7, PAGE_LIKE);
            w32(SCREENS + 36 * 9, LIST_LIKE);
        }
#ifdef SHARED_TRANS
        if (tables[i].at == TRANS)
            for (k = 0; k < 5; k++)
                w32(TRANS + 24 * SHARED_TRANS + 4 * k, k == 0 ? SHARED_ARG : k == 1 ? 0x3f : k == 3 ? 0x58 : SHARED_KEY);
#endif
        crc_to(tables[i].at, tables[i].len, tables[i].crc);
    }
    for (i = 0; i < NCODE; i++)
        w32(code_words[i][0], code_words[i][1]);
    for (i = 0; i < sizeof(jumps) / sizeof(jumps[0]); i++)
        memcpy(at(jumps[i].at), jumps[i].stock, 6);
    w32(GEAR_TAB, NGEAR << 16 | 6), w32(GEAR_TAB + 4, GEAR_IDS), w32(GEAR_TAB + 8, GEAR_ROWS);
    w32(REC_DESC, NRECORDS << 16), w32(REC_DESC + 4, RECORDS);
    w32(TRANS_DESC, 15), w32(TRANS_DESC + 4, TRANS), w32(TRANS_DESC + 8, NTRANS);
    for (i = 0; i < NSUB_LISTS; i++)
        w32(SUB_LISTS + 12 * i, 0x900 + i);
    w32(LIST_AT - 4, LIST_CODE);
    w32(IDS_AT(MODS_ENTRY) - 4, MODS_CODE), w32(IDS_AT(MODS_ENTRY), MODS_IDS_STOCK), w32(IDS_AT(MODS_ENTRY) + 4, MODS_N_STOCK);
    w32(IDS_AT(SETS_ENTRY) - 4, SETS_CODE), w32(IDS_AT(SETS_ENTRY), SETS_IDS_STOCK), w32(IDS_AT(SETS_ENTRY) + 4, SETS_N_STOCK);
#ifdef LIST_REGION
    w32(LIST_AT, 0x60200000), w32(LIST_AT + 4, 2);
#else
    w32(LIST_AT, LIST_IDS_STOCK), w32(LIST_AT + 4, LIST_N_STOCK);
#endif
}

/* The row of a table (n rows of w bytes) with v in the bits of mask at off; the readers take the first one */
static u32 row_of(u32 t, u32 n, u32 w, u32 off, u32 mask, u32 v)
{
    for (; n--; t += w)
        if ((r32(t + off) & mask) == v)
            return t;
    return 0;
}

static u32 by[4];
static u32 u8at(u32 a) { return *(u8 *)at(a); }
static u32 scr_of(u32 id) { return row_of(r32(0x60e1a230), r16(0x60e1a273), 36, 0, ~0u, id); }

/* A list of rows {n, -> rows, -> help, 0, -> 0, 0, -> 0} against the texts */
static void rows_are(u32 l, u32 n, u32 id, char (*t)[ROW_TEXT])
{
    u32 i;

    CHECK(r32(l) == n && !r32(l + 12) && !r32(l + 20) && !r32(r32(l + 16)) && !r32(r32(l + 24)));
    for (i = 0; i < n; i++) {
        u32 r = r32(l + 4) + 12 * i, h = r32(l + 8) + 12 * i;

        CHECK(r32(r) == id + i && r32(r + 4) == 5 && !strcmp(at(r32(r + 8)), t[i]));
        CHECK(r32(h) == id + i && r32(h + 4) == 5 && !strcmp(at(r32(h + 8)), "For the next start"));
    }
}

/* What OK on row id does, on the screen s: the action's address, or 0 */
static u32 act_of(u32 s, u32 id)
{
    u32 a = row_of(r32(s + 28), r32(s + 32), 24, 4, ~0u, id);

    if (a)
        CHECK(r32(a) == 1 && r32(a + 12) == 15 && !r32(a + 20));
    return a;
}

#define SAYS(t) (!strcmp(text.page[ROW_SAY], t))

/* The key that the transition of an action opens by, or 0 */
static u32 opens(u32 a)
{
    u32 t = row_of(r32(TRANS_DESC + 4), r32(TRANS_DESC + 8), 24, 0, ~0u, r32(a + 16));

    if (t)
        CHECK(r32(t + 4) == 0x3f && r32(t + 12) == 0x58 && r32(t + 8) == r32(t + 16) && !r32(t + 20));
    return t ? r32(t + 8) : 0;
}

/* The list of a key: its screen, and its n rows against the texts and the functions */
static u32 list_is(u32 key, u32 entry, const char *name, u32 n, u32 id, char (*t)[ROW_TEXT], u32 fn)
{
    u32 s, e, i, a, r = row_of(r32(0x60e76bff), u8at(0x60e76c12), 4, 0, 0xffff, key);

    CHECK(r);
    s = scr_of(r16(r + 2));
    CHECK(s && !r32(s + 12) && !r32(s + 16) && r32(s + 4) == r32(scr_of(LIST_LIKE) + 4));
    e = row_of(SUB_LISTS, NSUB_LISTS, 12, 0, ~0u, r32(s + 8));
    CHECK(e == SUB_LISTS + 12 * entry && r32(e + 8) == n);
    r = row_of(r32(0x60e76d0d), u8at(0x60e76d20), 20, 0, ~0u, key);
    CHECK(r && r32(r + 4) == 5 && !strcmp(at(r32(r + 8)), name));
    rows_are(r32(r + 16), n, id, t);
    for (i = 0; i < n; i++) {
        CHECK(r16(r32(e + 4) + 2 * i) == id + i);
        a = act_of(s, id + i);
        CHECK(a && r32(a + 8) == fn + i);
    }
    return s;
}

/* From the Gear tab to everything of ours, with the readers' own addresses and lengths */
static void follow(void)
{
    u32 n = r16(GEAR_TAB + 2), id, s, r, i, a, t, reached = 0;
    char want[ROW_TEXT];

    CHECK(r16(GEAR_TAB) == 6 && n == NGEAR + 1);
    CHECK(!memcmp(at(r32(GEAR_TAB + 4)), start + (GEAR_IDS - LO), 2 * NGEAR));
    id = r16(r32(GEAR_TAB + 4) + 2 * (n - 1));
    CHECK(id == PAGE && r16(r32(GEAR_TAB + 8) + 2 * (n - 1)) == r16(r32(GEAR_TAB + 8) + 2 * (n - 2)));
    CHECK(r16(REC_DESC + 2) == NRECORDS + 1);
    r = row_of(r32(REC_DESC + 4), r16(REC_DESC + 2), 16, 0, ~0u, id);
    CHECK(r && r32(r + 4) == 5 && !strcmp(at(r32(r + 8)), "OMKit"));
    rows_are(r32(r + 12), text.npage, ROW_ID, text.page);

    for (i = 0; i < 6; i++) {               /* every reader of the screens has the same table and length */
        static const u32 ptr[] = {0x60e1a230, 0x60e1a2be, 0x60e1c7bb, 0x60e1d594, 0x60e1d682, 0x60e1e604};
        static const u32 len[] = {0x60e1a273, 0x60e1a30b, 0x60e1d5e3, 0x60e1d6d1, 0x60e1e653, 0x60e1c801};

        CHECK(r32(ptr[i]) == PTR(screens));
        CHECK((i == 5 ? u8at(len[i]) : r16(len[i])) == NSCREENS + 4);
    }
    s = scr_of(id);
    CHECK(s && r32(s + 8) == ROW_CODE && r32(s + 4) == r32(scr_of(PAGE_LIKE) + 4));
    t = row_of(r32(0x60e2a3b2), u8at(0x60e2a40f), 8, 0, 0xffff, ROW_CODE);
    CHECK(t && r16(t + 2) == 1 && !r16(r32(t + 4)) && r16(r32(t + 4) + 2) == text.npage);
    for (i = 0; i < text.npage; i++)
        CHECK(r16(r32(r32(t + 4) + 4) + 2 * i) == ROW_ID + i);
    t = row_of(r32(0x60e29caa), u8at(0x60e29cbd), 8, 0, 0xffff, ROW_CODE);
    CHECK(t && r32(t + 4) == ROW_BUILDER);
    for (i = 0; i < text.npage; i++) {      /* OK on each row */
        a = act_of(s, ROW_ID + i);
        CHECK(!!a == (i == ROW_MODS ? text.npage == PAGE_ROWS && !in.why && in.nlist : (u32)rows_page_ok(&in, i)));
        if (a && i == ROW_START)
            CHECK(r32(a + 8) == PAGE_FN + i && r32(a + 16) == ARG_NONE);
        if (a && i == ROW_CHOOSE) {
            CHECK(!r32(a + 8));
            by[reached++] = opens(a);
        }
        if (a && i == ROW_MODS) {
            CHECK(r32(a + 8) == PAGE_FN + i && opens(a) == MODS_KEY);
            CHECK(modpage_ok(ROW_MODS) == (in.nmods ? OPEN : 0));
        }
    }
    CHECK(!row_of(r32(TRANS_DESC + 4), r32(TRANS_DESC + 8), 24, 0, ~0u, ARG_NONE));
#ifdef SHARED_TRANS
    t = r32(TRANS_DESC + 4) + 24 * SHARED_TRANS;
    CHECK(r32(t) == SHARED_ARG && r32(t + 8) == r32(t + 16));
    by[reached++] = r32(t + 8);
#endif
    for (i = 0; i < reached; i++) {         /* the list, by every way to it */
        s = list_is(by[i], LIST_ENTRY, "Choose modules", in.nlist, LIST_ID, text.list, LIST_FN);
        for (n = 0; n < in.nlist; n++) {
            CHECK(r32(act_of(s, LIST_ID + n) + 16) == ARG_NONE);
            snprintf(want, sizeof(want), "%s: ", sw[1 + n].name);
            CHECK(!strncmp(text.list[n], want, strlen(want)));
        }
    }
}

/* The modules with settings and the settings of each, as they are opened from the page */
static void follow_sets(void)
{
    u32 s, q, i, j, k, m, was;

    for (i = 1, m = 0; i < nsw; i++)
        m += st[i].n > 0;
    CHECK(in.nmods == m && !strcmp(text.page[ROW_MODS], m ? "Module settings" : "Module settings: none"));
    CHECK(modpage_ok(ROW_MODS) == (m ? OPEN : 0));
    if (!m)
        return;
    s = list_is(MODS_KEY, MODS_ENTRY, "Module settings", m, MODS_ID, text.mods, MODS_FN);
    CHECK(!modpage_ok(32 + m) || m == LIST_MAX);
    for (i = 1, k = 0; i < nsw; i++) {
        if (st[i].n <= 0)
            continue;
        CHECK(!strcmp(text.mods[k], sw[i].name) && opens(act_of(s, MODS_ID + k)) == SETS_KEY);
        CHECK(modpage_ok(32 + k) == OPEN);
        k++;
        q = list_is(SETS_KEY, SETS_ENTRY, sw[i].name, (u32)st[i].n, SETS_ID, text.sets, SETS_FN);
        for (j = 0; j < (u32)st[i].n; j++) {
            omk_modsw_setting *x = &st[i].s[j];

            CHECK(r32(act_of(q, SETS_ID + j) + 16) == ARG_NONE);
            CHECK(!strncmp(text.sets[j], x->label, strlen(x->label)) && strlen(text.sets[j]) <= ROW_FIT);
            CHECK(!strcmp(text.sets[j] + strlen(x->label), x->fixed == OMK_MODSW_NO_LINE ? ": add on PC" : x->fixed ? ": fix on PC" :
                          x->on ? ": On" : ": Off"));
            was = x->on;
            CHECK(!modpage_ok(48 + j) && x->on == (x->fixed ? was : !was));
            if (!x->fixed)
                CHECK(SAYS("Restart to apply") && !strcmp(text.sets[j] + strlen(x->label), x->on ? ": On" : ": Off"));
            modpage_ok(48 + j);
            CHECK(x->on == was);
        }
        modpage_ok(48 + j);                 /* no such row: nothing */
    }
}

/* Everything outside the claim is as it was, and the copies hold every stock entry */
static void only_ours(void)
{
    u32 i, k;

    for (i = 0; i < NTABLES; i++)
        CHECK(!memcmp(at(tables[i].at), start + (tables[i].at - LO), tables[i].len));
#ifdef SHARED_TRANS
    trans[6 * SHARED_TRANS + 2] = trans[6 * SHARED_TRANS + 4] = SHARED_KEY;
#endif
    CHECK(!memcmp(screens, at(SCREENS), 36 * NSCREENS) && !memcmp(row_ids, at(ROW_IDS), 8 * NROW_IDS) &&
          !memcmp(builders, at(BUILDERS), 8 * NBUILDERS) && !memcmp(records, at(RECORDS), 16 * NRECORDS) &&
          !memcmp(trans, at(TRANS), 24 * NTRANS) && !memcmp(list_screens, at(LIST_SCREENS), 4 * NLISTS) &&
          !memcmp(list_records, at(LIST_RECORDS), 20 * NLISTS));
#ifdef SHARED_TRANS
    trans[6 * SHARED_TRANS + 2] = trans[6 * SHARED_TRANS + 4] = LIST_KEY;
#endif
    for (i = 0; i < nclaimed; i++)
        w32(claimed[i].at, claimed[i].stock);
    CHECK(njumped == 3 && jumped[0].to == (void *)modpage_kept && jumped[1].to == (void *)modpage_keep && modpage_builtin == NGEAR);
    CHECK(jumped[2].to == (void *)modpage_opens);
    for (i = 0; i < njumped; i++)
        memcpy(at(jumped[i].at), jumped[i].stock, jumped[i].len);
    for (k = 0; k < reg_len; k += 4)
        memcpy(at(reg_at + k), start + (reg_at + k - LO), 4);
    CHECK(!memcmp(mem, start, SIZE));
}

static void claims(const char *path)
{
    FILE *f = fopen(path, "r");
    char l[200], kind[8];
    u32 a, v, n = 0, i, k, memory = 0, regions = 0, nj = 0, b[6];
    int got;

    CHECK(f != 0);
    while (f && fgets(l, sizeof(l), f)) {
        got = sscanf(l, "jump %x %x %x %x %x %x %x", &a, b, b + 1, b + 2, b + 3, b + 4, b + 5);
        if (got >= 6) {
            CHECK(nj < njumped && jumped[nj].at == a && jumped[nj].len == (u32)got - 1);
            for (k = 0; k < jumped[nj].len; k++)
                CHECK(jumped[nj].stock[k] == b[k]);
            nj++;
            continue;
        }
        if (sscanf(l, "memory %u", &memory) == 1 || sscanf(l, "%7s %x %x", kind, &a, &v) != 3 || l[0] == '#')
            continue;
        if (!strcmp(kind, "region")) {
            regions++;
            CHECK(a == reg_at && v == reg_len);
            continue;
        }
        CHECK(!strcmp(kind, "word") && r32(a) == v);
        for (i = 0; i < nclaimed && claimed[i].at != a; i++)
            ;
        CHECK(i < nclaimed && claimed[i].stock == v);
        n++;
    }
    CHECK(n == nclaimed && nj == njumped && regions == !!reg_len && memory >= 32768);
    if (f)
        fclose(f);
}

static int fits(void)
{
    u32 i, k;

    if (text.npage < 2 || text.npage > PAGE_MAX)
        return 0;
    for (i = 0; i < text.npage + in.nlist; i++) {
        const char *t = i < text.npage ? text.page[i] : text.list[i - text.npage];

        for (k = 0; t[k]; k++)
            if (t[k] < ' ' || t[k] > '~')
                return 0;
        if (!k || k > ROW_FIT)
            return 0;
    }
    return 1;
}

static void texts(void)
{
    static const char *const whys[] = {
        "a line of [modules] is neither on nor off", "OMKIT.INI has a line core does not understand",
        "[modules] has a name that is no module's", "[modules] has too many names", "averyveryverylongwordwithnoblanksatall", "x"
    };
    u32 n, i, b, on;

    svc = &service;
    chosen = 0;
    for (n = 0; n <= LIST_MAX; n++)
        for (b = 0; b <= OMK_MODSW_CHANGED + 1; b++)
            for (i = 0; i < 64; i++) {
                if ((i & 5) == 4)
                    continue;               /* no line in the file: always on */
                sws(n);
                sw[0].on = i & 1, sw[0].start = i >> 1 & 1, sw[0].fixed = i >> 2 & 1;
                sw_state = b | (i & 8 ? OMK_MODSW_PENDING | OMK_MODSW_FAILED : 0);
                for (on = 1; on <= n; on++)
                    sw[on].on ^= i >> 4 & 1, sw[on].runs ^= i >> 5 & 1;
                renew();
                CHECK(fits() && text.npage == PAGE_ROWS);
            }
    for (i = 0; i < sizeof(whys) / sizeof(whys[0]); i++) {
        sws(3);
        sw_why = whys[i];
        renew();
        CHECK(fits() && !in.nlist && !rows_page_ok(&in, ROW_START) && !rows_page_ok(&in, ROW_CHOOSE) && !rows_list_ok(&in, 0));
        CHECK(!strncmp(text.page[1], "Config:", 7));
    }
    sws(0), renew();
    CHECK(SAYS("Now: no module running") && !strcmp(text.page[2], "Choose modules: none") && !rows_page_ok(&in, ROW_CHOOSE));
    sws(1), renew();
    CHECK(SAYS("Now: MODULE01 running") && !strcmp(text.page[1], "Load at startup: On") && !strcmp(text.page[2], "Choose modules (1/1)"));
    sw[1].runs = 0, renew();
    CHECK(SAYS("Now: MODULE01 not running"));
    sws(5), renew();
    CHECK(SAYS("At start: 3 running") && !strcmp(text.page[2], "Choose modules (3/5)") && !strcmp(text.list[1], "MODULE02: Off"));
    sw[3].runs = 0, renew();
    CHECK(SAYS("At start: 2/3 running"));
    sw[2].on = 1, renew();
    CHECK(SAYS("Restart to apply"));
    sw_state = OMK_MODSW_PENDING | OMK_MODSW_FAILED, renew();
    CHECK(SAYS("Not saved: check card"));
    sw_state = OMK_MODSW_CHANGED, renew();
    CHECK(SAYS("OMKIT.INI changed: restart") && !strcmp(text.list[0], "MODULE01: On, can't save"));
    sws(2), sw[0].on = 0, renew();
    CHECK(SAYS("Restart to apply") && !strcmp(text.page[1], "Load at startup: Off") && !strcmp(text.list[0], "MODULE01: On, startup off"));
    sws(1), sw[0].fixed = 1, renew();
    CHECK(!strcmp(text.page[1], "Load at startup: On (dflt)") && !rows_page_ok(&in, ROW_START));
}

/* The page is known to be in with the counts as the lists were last opened */
static void reopen_ok(void)
{
    modpage_left = 1;
    CHECK(modpage_reopen(NGEAR, 5) == NGEAR);
    modpage_left = 0;
}

static void run(void)
{
    u32 n, i;

    for (n = 0; n <= LIST_MAX; n++) {
        sws(n);
        CHECK(!init() && committed && tick_fn && !strcmp(said + strlen(said) - 1, "\n"));
        follow();
        gui[0] = 9, gui[1] = 4;             /* the menu is open */
        tick_fn(0);
        CHECK(!posts);                      /* nothing new */
        modpage_ok(ROW_START);
        CHECK(!sw[0].on && !strcmp(text.page[ROW_START], "Load at startup: Off"));
        modpage_ok(ROW_START);
        CHECK(sw[0].on);
        for (i = 0; i < n; i++) {
            modpage_ok(16 + i);
            CHECK(sw[1 + i].on != sw[1 + i].start && SAYS("Restart to apply"));
        }
        follow();
        modpage_ok(ROW_SAY), modpage_ok(ROW_CHOOSE), modpage_ok(4), modpage_ok(5), modpage_ok(16 + n);
        if (n < LIST_MAX)
            modpage_ok(31);
        CHECK(sw[0].on && (!n || sw[n].on != sw[n].start));
        tick_fn(0);
        CHECK(!posts);                      /* OK's own redraw is the firmware's */
        sw_state = OMK_MODSW_PENDING | OMK_MODSW_FAILED;
        tick_fn(0);
        CHECK(posts == 1 && SAYS("Not saved: check card"));
        gui[1] = 5;                         /* the menu left: the text is new, no event into another state */
        sw_state = 0;
        tick_fn(0);
        CHECK(posts == 1 && !SAYS("Not saved: check card"));
        for (i = 1; i <= n; i++)            /* the modules load after the page */
            give(i, (int)(i * 3 % 9));
        sw_state = 0;
        tick_fn(0);
        follow_sets();
        follow();
        reopen_ok();
        only_ours();
    }
    sws(2), give(1, 1);                     /* the count does not go in: the list stays shut */
    CHECK(!init() && in.nmods == 1);
    no_set = 1;
    CHECK(!modpage_ok(ROW_MODS) && !modpage_ok(32));
    no_set = 0;
    CHECK(modpage_ok(ROW_MODS) == OPEN && modpage_ok(32) == OPEN);
    w32(IDS_AT(SETS_ENTRY) + 4, 7);         /* another count there than the page knows of */
    CHECK(modpage_ok(32) == OPEN && r32(IDS_AT(SETS_ENTRY) + 4) == 1);
    sw_state = OMK_MODSW_CHANGED, renew();
    CHECK(!strcmp(text.sets[0], "M01 label   00: can't save") && strlen(text.sets[0]) <= ROW_FIT);
    sws(3);
    sw_why = "[modules] has too many names";
    CHECK(!init());
    follow();
    sws(2), sw[0].fixed = 1;
    CHECK(!init());
    follow();
}

#ifdef LIST_REGION
/* The entry of another loader: written after our claim, put back by the firmware, not writable */
static void held(void)
{
    sws(4);
    CHECK(!init() && r32(LIST_AT) == PTR(list_ids[CHOOSE]) && r32(LIST_AT + 4) == 4);
    memcpy(at(LIST_AT), start + (LIST_AT - LO), 8);
    tick_fn(0);
    CHECK(r32(LIST_AT) == PTR(list_ids[CHOOSE]) && r32(LIST_AT + 4) == 4);
    reg_len = 0;
    memcpy(at(LIST_AT), start + (LIST_AT - LO), 8);
    said[0] = 0;
    tick_fn(0), tick_fn(0), tick_fn(0);
    CHECK(strstr(said, "cannot be written") && strlen(said) < 100);     /* said once */
}
#endif

/* The menu closed on our page opens there again, and only then */
static void reopen(void)
{
    u32 tab, page, mark, i;

    sws(3);
    CHECK(!init());
    for (mark = 0; mark < 4; mark++)        /* closed elsewhere; settings reset or recalled since: any other tab or page */
        for (tab = 0; tab < 9; tab++)
            for (page = 0; page < 11; page++) {
                modpage_left = mark;
                CHECK(modpage_reopen(page, tab) == (mark == 1 && tab == 5 && page == NGEAR ? NGEAR : page - 1));
            }
    modpage_left = 1;
    for (i = 0; i < nclaimed; i++) {        /* one word stock again, in the memory or only in the cache */
        if (claimed[i].stock == claimed[i].value)
            continue;
        w32(claimed[i].at, claimed[i].stock);
        CHECK(modpage_reopen(NGEAR, 5) == NGEAR - 1);
        w32(claimed[i].at, claimed[i].value);
        old_line = claimed[i].at, old_value = claimed[i].stock;
        CHECK(modpage_reopen(NGEAR, 5) == NGEAR - 1);
        old_line = 0;
        CHECK(modpage_reopen(NGEAR, 5) == NGEAR);
    }
    for (i = 0; i < nclaimed; i++)          /* a sleep or a language change: the mark is still there, the page is not */
        w32(claimed[i].at, claimed[i].stock);
    CHECK(modpage_left == 1 && modpage_reopen(NGEAR, 5) == NGEAR - 1);
    for (i = 0; i < nclaimed; i++) {        /* core writes it again, one by one */
        if (claimed[i].stock != claimed[i].value)
            CHECK(modpage_reopen(NGEAR, 5) == NGEAR - 1);
        w32(claimed[i].at, claimed[i].value);
    }
    CHECK(modpage_reopen(NGEAR, 5) == NGEAR);
    modpage_left = 0;
}

/* Another firmware, or one with a word changed: no page and nothing written */
static void refused(void)
{
    u32 i, k;

    sws(3);
    for (i = 0; i < NTABLES; i++)
        for (k = 0; k < 3; k++) {
            u8 *b = start + (tables[i].at - LO) + (k == 0 ? 0 : k == 1 ? tables[i].len / 2 : tables[i].len - 1);

            *b ^= 4;
            CHECK(init() && !committed && !nclaimed && !tick_fn && strstr(said, "nothing changed"));
            CHECK(!memcmp(mem, start, SIZE));
            *b ^= 4;
        }
    CHECK(!init());
    k = nclaimed;
    for (i = 0; i < k; i++) {
        u32 a = claimed[i].at;

        start[a - LO] ^= 1;
        CHECK(init() && !committed && !memcmp(mem, start, SIZE));
        start[a - LO] ^= 1;
    }
    for (i = 0; i < njumped; i++) {         /* the closing code is another */
        u32 a = jumped[i].at + jumped[i].len - 1;

        start[a - LO] ^= 1;
        CHECK(init() && !committed && !memcmp(mem, start, SIZE));
        start[a - LO] ^= 1;
    }
    start[LIST_AT - 4 - LO] ^= 1;           /* the entry's code */
    CHECK(init() && !committed && !nclaimed);
    start[LIST_AT - 4 - LO] ^= 1;
    commit_rc = (u32)-3;
    CHECK(init() && !committed && !memcmp(mem, start, SIZE));
    commit_rc = 0;
    old_service = 1;
    CHECK(init() && !committed && !nclaimed);
    old_service = 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    mem = calloc(1, SIZE), start = calloc(1, SIZE);
    gui = mmap((void *)(uptr)0xa234f000, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (argc < 2 || !mem || !start || gui == MAP_FAILED || (uptr)screens >> 32)
        return 2;
    gui += 0x838;
    if (argc == 4) {
        FILE *f = fopen(argv[2], "rb");
        u32 base = (u32)strtoul(argv[3], 0, 16);

        real_fw = f && fread(mem + (base - LO), 1, SIZE - (base - LO), f) > 0;
        CHECK(real_fw);
        if (f)
            fclose(f);
    } else
        make_up();
    memcpy(start, mem, SIZE);
    run();
    texts();
    sws(3);
    CHECK(!init());
    memcpy(mem, start, SIZE);
    claims(argv[1]);
#ifdef LIST_REGION
    held();
#endif
    reopen();
    refused();
    printf("test_modpage: %s tables, %d checks, %d failed\n", real_fw ? "the camera's" : "made-up", checks, failed);
    return failed != 0;
}
