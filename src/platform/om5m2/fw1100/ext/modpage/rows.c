/* MODPAGE's rows (rows.h). Every text fits ROW_FIT: tests/host/test_modpage.c goes through them all */
#include "rows.h"

static char *put_s(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    *p = 0;
    return p;
}

static char *put_u(char *p, u32 v)
{
    if (v > 9)
        p = put_u(p, v / 10);
    *p++ = (char)('0' + v % 10);
    *p = 0;
    return p;
}

/* What is wrong and what to do about it, by OMK_MODSW_* */
static const char *const blocks[] = {
    [OMK_MODSW_NONE] = "No OMKIT.INI: fix on PC",
    [OMK_MODSW_LONG] = "INI too long: fix on PC",
    [OMK_MODSW_SWITCH] = "OMKIT.INI odd: fix on PC",
    [OMK_MODSW_CHANGED] = "OMKIT.INI changed: restart",
};

static const char *block_text(const rows_in *in)
{
    u32 b = OMK_MODSW_BLOCK(in->state);

    return !b ? 0 : b < sizeof(blocks) / sizeof(blocks[0]) ? blocks[b] : "Can't save: check card";
}

void rows_read(const omk_modsw *svc, rows_in *in, u32 chosen)
{
    omk_modsw_setting s;
    int k, sets;
    int c = svc->count();
    u32 i, n = c > 0 ? (u32)c : 0;

    in->why = 0;
    if (!n && (svc->why(&in->why) || !in->why))
        in->why = "no switches";
    in->state = 0;
    svc->state(&in->state);
    in->nlist = n > 1 ? n - 1 : 0;
    if (in->nlist > LIST_MAX)
        in->nlist = LIST_MAX;
    for (i = 0; n && i <= in->nlist; i++)
        svc->row(i, &in->row[i]);
    in->nmods = in->nset = in->changed = 0;
    in->chosen[0] = 0;
    for (i = 1; n && i <= in->nlist; i++) {
        sets = svc->settings(i);
        if (sets <= 0)
            continue;
        in->mods[in->nmods++] = (u8)i;
        if (i == chosen)
            put_s(in->chosen, in->row[i].name);
        for (k = 0; k < sets; k++) {
            if (svc->setting(i, (u32)k, &s))
                continue;
            in->changed |= s.on != s.start;
            if (i == chosen && in->nset < SET_MAX)
                in->set[in->nset++] = s;
        }
    }
}

int rows_page_ok(const rows_in *in, u32 row)
{
    return !in->why && ((row == ROW_START && !in->row[0].fixed) || (row == ROW_CHOOSE && in->nlist) ||
                        (row == ROW_MODS && in->nmods));
}

int rows_list_ok(const rows_in *in, u32 i)
{
    return !in->why && i < in->nlist && !in->row[1 + i].fixed;
}

int rows_set_ok(const rows_in *in, u32 i)
{
    return !in->why && i < in->nset && !in->set[i].fixed;
}

/* The service's reason word by word over the rows under the first */
static void note(const rows_in *in, rows_out *out)
{
    const char *w = in->why;
    u32 row = ROW_SAY + 1, n, len;
    char *p = put_s(out->page[row], "Config:");

    while (*w) {
        for (n = 0; w[n] && w[n] != ' '; n++)
            ;
        len = (u32)(p - out->page[row]);
        if (len + 1 + n > ROW_FIT) {
            if (row + 1 == PAGE_MAX)
                break;                      /* core's log has it whole */
            p = out->page[++row];
        } else
            *p++ = ' ';
        for (len = 0; len < n && len < ROW_FIT; len++)
            *p++ = w[len];
        *p = 0;
        w += n;
        while (*w == ' ')
            w++;
    }
    out->npage = row + 1;
}

/* The next start loads something else than this one did */
static int differs(const rows_in *in)
{
    u32 i;

    if (in->changed)
        return 1;
    for (i = 1; i <= in->nlist; i++)
        if ((in->row[0].on && in->row[i].on) != (in->row[0].start && in->row[i].start))
            return 1;
    return 0;
}

/* What runs now of the modules this start was to load */
static void now(const rows_in *in, char *p)
{
    u32 i, asked = 0, run = 0, one = 0;

    for (i = 1; i <= in->nlist; i++)
        if (in->row[0].start && in->row[i].start) {
            asked++;
            run += in->row[i].runs;
            one = i;
        }
    if (!asked)
        put_s(p, "Now: no module running");
    else if (asked == 1) {
        p = put_s(p, "Now: ");
        p = put_s(p, in->row[one].name);
        put_s(p, run ? " running" : " not running");
    } else {
        p = put_s(p, "At start: ");
        if (run != asked) {
            p = put_u(p, run);
            p = put_s(p, "/");
        }
        p = put_u(p, asked);
        put_s(p, " running");
    }
}

void rows_text(const rows_in *in, rows_out *out)
{
    const char *block = block_text(in);
    u32 i, on = 0;
    char *p;

    out->npage = PAGE_ROWS;
    if (in->why) {
        put_s(out->page[ROW_SAY], "Can't show the modules");
        note(in, out);
        return;
    }
    if (block)
        put_s(out->page[ROW_SAY], block);
    else if (in->state & OMK_MODSW_FAILED)
        put_s(out->page[ROW_SAY], "Not saved: check card");
    else if (differs(in))
        put_s(out->page[ROW_SAY], "Restart to apply");
    else
        now(in, out->page[ROW_SAY]);

    p = put_s(out->page[ROW_START], "Load at startup: ");
    p = put_s(p, in->row[0].on ? "On" : "Off");
    if (in->row[0].fixed)
        put_s(p, " (dflt)");                /* no line in OMKIT.INI: on, nothing to change */

    for (i = 0; i < in->nlist; i++) {
        const omk_modsw_row *r = &in->row[1 + i];

        on += r->on;
        p = put_s(out->list[i], r->name);
        p = put_s(p, r->on ? ": On" : ": Off");
        if (block)
            put_s(p, ", can't save");
        else if (r->on && !in->row[0].on)
            put_s(p, ", startup off");
    }
    if (!in->nlist)
        put_s(out->page[ROW_CHOOSE], "Choose modules: none");
    else {
        p = put_s(out->page[ROW_CHOOSE], "Choose modules (");
        p = put_u(p, on);
        p = put_s(p, "/");
        p = put_u(p, in->nlist);
        put_s(p, ")");
    }

    put_s(out->page[ROW_MODS], in->nmods ? "Module settings" : "Module settings: none");
    for (i = 0; i < in->nmods; i++)
        put_s(out->mods[i], in->row[in->mods[i]].name);
    put_s(out->title, in->chosen);
    for (i = 0; i < in->nset; i++) {
        const omk_modsw_setting *s = &in->set[i];

        p = put_s(out->sets[i], s->label);
        put_s(p, s->fixed == OMK_MODSW_NO_LINE ? ": add on PC" : s->fixed ? ": fix on PC" : block ? ": can't save" :
                 s->on ? ": On" : ": Off");
    }
}
