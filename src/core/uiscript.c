/* The test scenario's ui scripts (a step ui:<NAME> of core/shoot.c; debug build only): the keys and dials of the picture
 * mode screen pressed by a script from the card, OMKIT\UI\<NAME>.TXT, so that a session without hands can walk the
 * screen's items as a user. As a test bench's input script: the whole file is read and parsed when the scenario starts
 * (core task, CPU 0), into a bounded table of actions; a state machine runs one action at a time, each with its own time,
 * and every way out (an action failed, the scenario stopped, a power-off) releases the key it holds. An expectation not
 * met (the item under the cursor, the entry, a setting) ends the scenario as failed - it does not press on into a screen
 * it does not know.
 *
 * One action a line, ';' starts a comment, words separated by spaces, numbers decimal or 0x hex:
 *   press KEY [ms]             KEY pressed for 150 ms and released, then ms (1500); ok info menu up down left right play
 *   hold KEY ms [ms2]          held ms, released, then ms2 (2000)
 *   dial main|sub N [ms]       N detents (-8..8) one by one, 400 ms apart, then ms (1500); main the front dial, sub the rear
 *   wait ms
 *   expect item ID             the item under the cursor (2148, the driver's item of ours in its place) is ID
 *   expect entry N             the look's entry (from 1) is N
 *   expect set ID V            the setting's working value is V
 *   expect gui V               the GUI's screen (drv_gui_state: group << 8 | state) is V
 *   await gui V ms             the GUI's screen checked every 100 ms until it is V, at most ms (up to 60000): the end of
 *                              something the camera does at its own pace (a RAW development and its file)
 *   find item ID KEY most      KEY pressed (1500 ms apart) until the item is ID, at most `most` presses
 *   find set ID V DIAL most    one detent of DIAL at a time (most < 0: back) until the setting is V, at most |most|
 *   peek ADDR                  a word of RAM into the log (0x60000000..0x63ffffff cached, 0xa0000000..0xa3ffffff not)
 *   log TAG                    a line with the item, the entry, setting 111 and the GUI's screen
 *   shot                       a picture, as the scenario's (then the next action after `shot`'s 1500 ms) */
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"
#include "omk_shoot.h"

#define UI_FILE_MAX 6144                    /* bytes of one script */
#define UI_LINE_MAX 64                      /* characters of one line */
#define UI_ACTS 192                         /* actions of all scripts of a scenario */
#define UI_TAGS 512                         /* characters of all `log` tags */
#define UI_TAG_MAX 15
#define KEY_HOLD 150                        /* ms a press holds its key: the key task sees both changes */
#define DIAL_GAP 400                        /* ms between two detents: one redraw of the screen each */
#define WAIT_PRESS 1500
#define WAIT_HOLD 2000
#define WAIT_MAX 60000
#define AWAIT_POLL 100                      /* ms between two reads of the GUI's screen by `await gui` */
#define SETTING_111 111                     /* the picture mode, for `log` */

enum { A_PRESS, A_HOLD, A_DIAL, A_WAIT, A_ITEM, A_ENTRY, A_SET, A_FIND_ITEM, A_FIND_SET, A_PEEK, A_LOG, A_SHOT, A_GUI,
       A_AWAIT };
static const char *const op_names[] = {"press", "hold", "dial", "wait", "expect item", "expect entry", "expect set",
                                       "find item", "find set", "peek", "log", "shot", "expect gui", "await gui"};
typedef struct {
    u8 op, key;                             /* A_*; a key's index in keys[] or a dial (0 main, 1 sub) */
    u16 line;
    s16 n;                                  /* detents, most presses; the tag's offset */
    u16 ms;                                 /* the key held (hold) */
    u32 a, b;                               /* an id or address; a value */
    u32 wait;                               /* ms after the action */
} act_t;

static const struct {
    const char *name;
    u32 code;
} keys[] = {{"ok", DRV_KEY_OK}, {"info", DRV_KEY_INFO}, {"menu", DRV_KEY_MENU}, {"up", DRV_KEY_UP},
            {"down", DRV_KEY_DOWN}, {"left", DRV_KEY_LEFT}, {"right", DRV_KEY_RIGHT}, {"play", DRV_KEY_PLAY}};
#define KEYS (sizeof(keys) / sizeof(keys[0]))

static struct {
    act_t acts[UI_ACTS];
    u32 nacts;
    char tags[UI_TAGS];
    u32 ntags;
    struct {
        char name[9];
        u16 first, count, shots;
    } scripts[SHOOT_STEPS];
    u32 nscripts;
    /* the run: the script, its action, the phase in it (0 not begun), the presses or detents done, when the next thing is
     * due, the key held (0 - none), when an `await` began */
    u32 script, pc, phase, done, due, held, since;
} u;

static int word_eq(const char *w, const char *s)
{
    return str_ieq(w, s);
}

/* a number: decimal with a sign, or 0x hex */
static int num(const char *t, s32 *out)
{
    u32 v = 0, neg = 0, hex = 0, digits = 0;

    if (!t)
        return 0;
    if (*t == '-' || *t == '+')
        neg = *t++ == '-';
    if (t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        hex = 1;
        t += 2;
    }
    for (; *t; t++, digits++) {
        u32 d = *t >= '0' && *t <= '9' ? (u32)(*t - '0') : hex && (*t | 32) >= 'a' && (*t | 32) <= 'f' ?
                (u32)((*t | 32) - 'a' + 10) : 99;

        if (d == 99 || digits >= (hex ? 8u : 9u))
            return 0;
        v = v * (hex ? 16 : 10) + d;
    }
    if (!digits)
        return 0;
    *out = neg ? -(s32)v : (s32)v;
    return 1;
}

static int key_of(const char *w)
{
    u32 i;

    for (i = 0; w && i < KEYS; i++)
        if (word_eq(w, keys[i].name))
            return (int)i;
    return -1;
}

static int dial_of(const char *w)
{
    return !w ? -1 : word_eq(w, "main") ? 0 : word_eq(w, "sub") ? 1 : -1;
}

static int ms_of(const char *w, u32 dflt, u32 *out)
{
    s32 v;

    if (!w) {
        *out = dflt;
        return 1;
    }
    if (!num(w, &v) || v < 0 || v > WAIT_MAX)
        return 0;
    *out = (u32)v;
    return 1;
}

/* One line's words (at most 6) into an action: 1 - an action, 0 - an empty line, -1 not understood */
static int parse_line(char **w, u32 n, act_t *a)
{
    s32 v, x;
    int k;

    if (!n)
        return 0;
    a->wait = 0;
    a->n = 0;
    a->a = a->b = 0;
    a->key = 0;
    a->ms = 0;
    if (word_eq(w[0], "press") && n <= 3 && (k = key_of(w[1])) >= 0 && ms_of(n > 2 ? w[2] : 0, WAIT_PRESS, &a->wait)) {
        a->op = A_PRESS;
        a->key = (u8)k;
        return 1;
    }
    if (word_eq(w[0], "hold") && n >= 3 && n <= 4 && (k = key_of(w[1])) >= 0 && num(w[2], &v) && v >= KEY_HOLD &&
        v <= 10000 && ms_of(n > 3 ? w[3] : 0, WAIT_HOLD, &a->wait)) {
        a->op = A_HOLD;
        a->key = (u8)k;
        a->ms = (u16)v;
        return 1;
    }
    if (word_eq(w[0], "dial") && n >= 3 && n <= 4 && (k = dial_of(w[1])) >= 0 && num(w[2], &v) && v && v >= -8 &&
        v <= 8 && ms_of(n > 3 ? w[3] : 0, WAIT_PRESS, &a->wait)) {
        a->op = A_DIAL;
        a->key = (u8)k;
        a->n = (s16)v;
        return 1;
    }
    if (word_eq(w[0], "wait") && n == 2 && ms_of(w[1], 0, &a->wait)) {
        a->op = A_WAIT;
        return 1;
    }
    if (word_eq(w[0], "expect") && n >= 3 && num(w[2], &v) && v >= 0) {
        a->a = (u32)v;
        if (word_eq(w[1], "item") && n == 3) {
            a->op = A_ITEM;
            return 1;
        }
        if (word_eq(w[1], "entry") && n == 3 && v >= 1) {
            a->op = A_ENTRY;
            return 1;
        }
        if (word_eq(w[1], "set") && n == 4 && num(w[3], &x)) {
            a->op = A_SET;
            a->b = (u32)x;
            return 1;
        }
        if (word_eq(w[1], "gui") && n == 3 && v <= 0xffff) {
            a->op = A_GUI;
            return 1;
        }
        return -1;
    }
    if (word_eq(w[0], "await") && n == 4 && word_eq(w[1], "gui") && num(w[2], &v) && v >= 0 && v <= 0xffff &&
        num(w[3], &x) && x >= AWAIT_POLL && x <= WAIT_MAX) {
        a->op = A_AWAIT;
        a->a = (u32)v;
        a->b = (u32)x;
        return 1;
    }
    if (word_eq(w[0], "find") && n >= 5 && num(w[2], &v) && v >= 0) {
        a->a = (u32)v;
        a->wait = WAIT_PRESS;
        if (word_eq(w[1], "item") && n == 5 && (k = key_of(w[3])) >= 0 && num(w[4], &x) && x >= 1 && x <= 50) {
            a->op = A_FIND_ITEM;
            a->key = (u8)k;
            a->n = (s16)x;
            return 1;
        }
        if (word_eq(w[1], "set") && n == 6 && num(w[3], &v) && (k = dial_of(w[4])) >= 0 && num(w[5], &x) && x &&
            x >= -50 && x <= 50) {
            a->op = A_FIND_SET;
            a->b = (u32)v;
            a->key = (u8)k;
            a->n = (s16)x;
            return 1;
        }
        return -1;
    }
    if (word_eq(w[0], "peek") && n == 2 && num(w[1], &v) && !((u32)v & 3) &&
        (((u32)v >= 0x60000000u && (u32)v < 0x64000000u) || ((u32)v >= 0xa0000000u && (u32)v < 0xa4000000u))) {
        a->op = A_PEEK;
        a->a = (u32)v;
        return 1;
    }
    if (word_eq(w[0], "log") && n == 2) {
        u32 len = str_len(w[1]);

        if (len > UI_TAG_MAX || u.ntags + len + 1 > UI_TAGS)
            return -1;
        a->op = A_LOG;
        a->n = (s16)u.ntags;
        mem_copy(u.tags + u.ntags, w[1], len + 1);
        u.ntags += len + 1;
        return 1;
    }
    if (word_eq(w[0], "shot") && n == 1) {
        a->op = A_SHOT;
        a->wait = WAIT_PRESS;
        return 1;
    }
    return -1;
}

void shoot_ui_clear(void)
{
    u.nacts = u.ntags = u.nscripts = 0;
    u.held = 0;
}

/* A script's text (changed in place) into the table: 0 and its number; -1 (the log says which line) */
int shoot_ui_parse(const char *name, char *text, u32 len, u32 *script)
{
    u32 line = 0, i = 0, first = u.nacts, shots = 0, k;

    if (u.nscripts == SHOOT_STEPS || str_len(name) > 8) {
        log_printf(OMK_LOG_ERROR, "shoot: ui %s: too many scripts or the name too long", name);
        return -1;
    }
    while (i < len) {
        char *b = text + i, *w[7];
        u32 n = 0, end = i;
        int r;

        while (end < len && text[end] != '\n')
            end++;
        line++;
        if (end - i > UI_LINE_MAX + 1) {
            log_printf(OMK_LOG_ERROR, "shoot: ui %s:%u: longer than %u characters", name, line, UI_LINE_MAX);
            return -1;
        }
        text[end] = 0;
        i = end + 1;
        for (k = 0; b[k]; k++)
            if (b[k] == ';' || b[k] == '\r') {
                b[k] = 0;
                break;
            }
        while (*b && n < 7) {
            while (*b == ' ' || *b == '\t')
                *b++ = 0;
            if (!*b)
                break;
            w[n++] = b;
            while (*b && *b != ' ' && *b != '\t')
                b++;
        }
        if (n && u.nacts == UI_ACTS) {
            log_printf(OMK_LOG_ERROR, "shoot: ui %s:%u: more than %u actions in the scenario", name, line, UI_ACTS);
            return -1;
        }
        r = n == 7 ? -1 : parse_line(w, n, &u.acts[u.nacts]);
        if (r < 0) {
            log_printf(OMK_LOG_ERROR, "shoot: ui %s:%u: '%s' not understood", name, line, n ? w[0] : "");
            return -1;
        }
        if (r) {
            u.acts[u.nacts].line = (u16)line;
            shots += u.acts[u.nacts].op == A_SHOT;
            u.nacts++;
        }
    }
    if (u.nacts == first) {
        log_printf(OMK_LOG_ERROR, "shoot: ui %s: no actions", name);
        return -1;
    }
    mem_copy(u.scripts[u.nscripts].name, name, str_len(name) + 1);
    u.scripts[u.nscripts].first = (u16)first;
    u.scripts[u.nscripts].count = (u16)(u.nacts - first);
    u.scripts[u.nscripts].shots = (u16)shots;
    *script = u.nscripts++;
    log_printf(OMK_LOG_INFO, "shoot: ui %s: %u actions, %u pictures", name, u.nacts - first, shots);
    return 0;
}

/* OMKIT\UI\<name>.TXT read whole and parsed. Core task (CPU 0: the firmware's file functions) */
int shoot_ui_load(const char *name, u32 *script)
{
    char path[OMK_PATH_MAX], file[13];
    char *text;
    void *fp;
    u32 len, i;
    int r;

    for (i = 0; name[i]; i++)
        if (i == 8 || !((name[i] >= 'A' && name[i] <= 'Z') || (name[i] >= 'a' && name[i] <= 'z') ||
                        (name[i] >= '0' && name[i] <= '9') || name[i] == '_')) {
            log_printf(OMK_LOG_ERROR, "shoot: ui '%s': a name of 1..8 letters, digits or _", name);
            return -1;
        }
    mem_copy(file, name, i);
    mem_copy(file + i, ".TXT", 5);
    if (!i || omk_path(path, "UI", file) || !(fp = drv_fopen(path, "r"))) {
        log_printf(OMK_LOG_ERROR, "shoot: ui %s: OMKIT\\UI\\%s not there", name, file);
        return -1;
    }
    text = mem_alloc(UI_FILE_MAX + 1);
    if (!text) {
        drv_fclose(fp);
        return -1;
    }
    len = drv_fread(text, 1, UI_FILE_MAX + 1, fp);  /* one byte more: to tell a full file from a longer one */
    drv_fclose(fp);
    if (len > UI_FILE_MAX) {
        log_printf(OMK_LOG_ERROR, "shoot: ui %s: longer than %u bytes", name, UI_FILE_MAX);
        r = -1;
    } else
        r = shoot_ui_parse(name, text, len, script);
    mem_free(text);
    return r;
}

u32 shoot_ui_shots(u32 script)
{
    return script < u.nscripts ? u.scripts[script].shots : 0;
}

const char *shoot_ui_name(u32 script)
{
    return script < u.nscripts ? u.scripts[script].name : "?";
}

void shoot_ui_begin(u32 script, u32 now)
{
    u.script = script;
    u.pc = 0;
    u.phase = u.done = 0;
    u.due = now;
}

/* Every way out: the key held released */
void shoot_ui_release(void)
{
    if (u.held) {
        drv_key(u.held, 0);
        u.held = 0;
    }
}

/* after the picture of a `shot`: its wait, then the next action */
void shoot_ui_shot_done(u32 now)
{
    u.due = now + u.acts[u.scripts[u.script].first + u.pc].wait;
    u.pc++;
    u.phase = u.done = 0;
}

static u32 entry_now(void)
{
    drv_look_info l;

    drv_look_stats(&l);
    return l.index + 1;
}

static int fail(const act_t *a, const char *what, u32 want, u32 got)
{
    log_printf(OMK_LOG_ERROR, "shoot: ui %s:%u %s: %s %u (0x%x), wanted %u (0x%x)", u.scripts[u.script].name, a->line,
               op_names[a->op], what, got, got, want, want);
    shoot_ui_release();
    return SHOOT_UI_FAILED;
}

static int key_rc(const act_t *a, int down)
{
    int rc = drv_key(keys[a->key].code, down);

    u.held = down && rc >= 0 ? keys[a->key].code : 0;
    if (down || rc)
        log_printf(rc ? OMK_LOG_ERROR : OMK_LOG_INFO, "shoot: ui %s:%u %s %s %s (%d)", u.scripts[u.script].name, a->line,
                   op_names[a->op], keys[a->key].name, down ? "down" : "up", rc);
    return rc;
}

/* The next action of the script, or its part. *again - ms to the next call; SHOOT_UI_SHOT - a picture now (then
 * shoot_ui_shot_done), SHOOT_UI_DONE, SHOOT_UI_FAILED (the log says why) */
int shoot_ui_service(u32 now, u32 *again)
{
    const act_t *a;
    u32 v;
    s32 left = (s32)(u.due - now);

    *again = 20;
    if (left > 0) {
        *again = (u32)left;
        return SHOOT_UI_WAIT;
    }
    if (u.pc >= u.scripts[u.script].count) {
        log_printf(OMK_LOG_INFO, "shoot: ui %s: done", u.scripts[u.script].name);
        return SHOOT_UI_DONE;
    }
    a = &u.acts[u.scripts[u.script].first + u.pc];
    switch (a->op) {
    case A_PRESS:
    case A_HOLD:
        if (u.phase == 0) {                 /* down */
            if (key_rc(a, 1))
                return fail(a, "the key not taken, answer", 0, 0);
            u.phase = 1;
            u.due = now + (a->op == A_HOLD ? a->ms : KEY_HOLD);
            return SHOOT_UI_WAIT;
        }
        key_rc(a, 0);                       /* up */
        break;
    case A_FIND_ITEM:
        if (u.phase == 1) {                 /* a press of the search: up */
            key_rc(a, 0);
            u.phase = 0;
            u.due = now + a->wait;
            return SHOOT_UI_WAIT;
        }
        v = drv_look_item_now();
        if (v == a->a) {
            log_printf(OMK_LOG_INFO, "shoot: ui %s:%u find item %u: after %u presses", u.scripts[u.script].name, a->line,
                       a->a, u.done);
            u.due = now;
            goto next;
        }
        if (u.done++ >= (u32)a->n)
            return fail(a, "not found in the presses asked for, item", a->a, v);
        if (key_rc(a, 1))
            return fail(a, "the key not taken", 0, 0);
        u.phase = 1;
        u.due = now + KEY_HOLD;
        return SHOOT_UI_WAIT;
    case A_DIAL:
        if (drv_dial(a->key, a->n > 0 ? 1 : -1))
            return fail(a, "the dial not there", 0, 0);
        if (++u.done < (u32)(a->n > 0 ? a->n : -a->n)) {
            u.due = now + DIAL_GAP;
            return SHOOT_UI_WAIT;
        }
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u dial %s %d", u.scripts[u.script].name, a->line, a->key ? "sub" : "main",
                   a->n);
        break;
    case A_FIND_SET:
        v = drv_setting_read(a->a);
        if (v == a->b) {
            log_printf(OMK_LOG_INFO, "shoot: ui %s:%u find set %u = %u: after %u detents", u.scripts[u.script].name,
                       a->line, a->a, a->b, u.done);
            u.due = now;
            goto next;
        }
        if (u.done++ >= (u32)(a->n > 0 ? a->n : -a->n))
            return fail(a, "not found in the detents asked for, value", a->b, v);
        if (drv_dial(a->key, a->n > 0 ? 1 : -1))
            return fail(a, "the dial not there", 0, 0);
        u.due = now + WAIT_PRESS;
        return SHOOT_UI_WAIT;
    case A_WAIT:
        break;
    case A_ITEM:
        if ((v = drv_look_item_now()) != a->a)
            return fail(a, "item", a->a, v);
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u expect item %u: ok", u.scripts[u.script].name, a->line, a->a);
        break;
    case A_ENTRY:
        if ((v = entry_now()) != a->a)
            return fail(a, "entry", a->a, v);
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u expect entry %u: ok", u.scripts[u.script].name, a->line, a->a);
        break;
    case A_SET:
        if ((v = drv_setting_read(a->a)) != a->b)
            return fail(a, "value", a->b, v);
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u expect set %u = %u: ok", u.scripts[u.script].name, a->line, a->a, a->b);
        break;
    case A_GUI:
        if ((v = drv_gui_state()) != a->a)
            return fail(a, "gui", a->a, v);
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u expect gui 0x%04x: ok", u.scripts[u.script].name, a->line, a->a);
        break;
    case A_AWAIT:
        if (u.phase == 0) {
            u.phase = 1;
            u.since = now;
        }
        v = drv_gui_state();
        if (v != a->a) {
            if (now - u.since >= a->b)      /* unsigned: the ms counter's wrap is harmless */
                return fail(a, "not in the time asked for, gui", a->a, v);
            u.due = now + AWAIT_POLL;
            *again = AWAIT_POLL;
            return SHOOT_UI_WAIT;
        }
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u await gui 0x%04x: after %u ms", u.scripts[u.script].name, a->line, a->a,
                   now - u.since);
        break;
    case A_PEEK:
        v = *(volatile const u32 *)(uptr)a->a;  /* the core task on CPU 0, as the GUI that writes the words read */
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u peek 0x%08x = %u (0x%x)", u.scripts[u.script].name, a->line, a->a, v, v);
        break;
    case A_LOG:
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u %s: item %u, entry %u, 111 = %u, gui 0x%04x", u.scripts[u.script].name,
                   a->line, u.tags + a->n, drv_look_item_now(), entry_now(), drv_setting_read(SETTING_111),
                   drv_gui_state());
        break;
    case A_SHOT:
        log_printf(OMK_LOG_INFO, "shoot: ui %s:%u shot", u.scripts[u.script].name, a->line);
        return SHOOT_UI_SHOT;               /* the next action after shoot_ui_shot_done */
    }
    u.due = now + a->wait;
next:
    u.pc++;
    u.phase = u.done = 0;
    *again = u.due - now > 20 ? u.due - now : 20;
    return SHOOT_UI_WAIT;
}
