/* DRAWX: OMKit's sample user of core.draw (omk_draw.h, docs/sdk.md 4.14c), as HELLOX is of an extension's entry. INFO on
 * the strip of the picture mode screen puts a drawing there - a panel and a bar - and INFO again takes it off.
 * It shows what an owner needs: the screen's keys (one hook, declared in res/claims.txt), the panel drawn again after its
 * own key, the drawing taken down when the screen is left, and the keys and the screen's timeout held while a whole-screen
 * drawing is up or comes down.
 * Settings: [DRAWX] screen = strip (default) | full - the strip's 256 x 256 or the whole 720 x 480; keys = off - a
 * whole-screen drawing keeps no key from the screen (to see core take the drawing down when the strip loses the cursor) */
#include "omk_ext.h"
#include "omk_draw.h"

#define PM_ACTION 0x60ed5c18                /* the picture mode screen's action (GUI task): d0 the event */
#define PM_SCREEN 0x61e588f4                /* the screen's object, +4 its panel; the panel's method 0 draws it again */
#define PM_ITEM_NOW 2148                    /* setting: the item under the cursor */
#define PM_ITEM_STRIP 111
#define PM_APP 0x5704                       /* the application's state while the screen is open */
#define KEY_INFO 0x9014                     /* the events: a press is even, its release the next odd number */
#define KEY_TIMEOUT 0x972b                  /* 8 s without a key: the screen closes itself */
#define RAM_LO 0x61000000
#define RAM_HI 0x64000000
#define CODE_LO 0x60000000
#define CODE_HI 0x61600000
#define WATCH_MS 100

static const omk_api *api;
static omk_mod *self;
static const omk_ext_api *x;
static const omk_draw *draw;
static int full, keep;                      /* the settings */
static volatile u8 up, repaint;
static u8 info_kept;                       /* INFO's press was ours: its release is too */
static u32 kept;                            /* key events kept since the drawing went up */

#define REC 36                              /* a filled rectangle: 16 bytes, 4 segments, 4 points */
static u8 cani[64 + 2 * REC];

void drawx_tramp(void);                     /* drawx.s */
u32 drawx_setting(u32 id);
void drawx_method(u32 fn, u32 obj);

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
    put16(p, v & 0xffff);
    put16(p + 2, v >> 16);
}

/* A rectangle of the drawing, y up, in pixels (the points are quarters of one): docs/formats/isp.md, 5a */
static void rect(u8 *r, u32 x0, u32 y0, u32 x1, u32 y1, u32 rgba)
{
    u32 k;

    r[0] = 1;                               /* a fill */
    put32(r + 4, rgba);
    put16(r + 12, 4);                       /* segments */
    put16(r + 14, 4);                       /* points */
    for (k = 0; k < 4; k++) {
        r[16 + k] = k ? 4 : 2;              /* LINE_TO : MOVE_TO */
        put16(r + 20 + 4 * k, 4 * (k == 1 || k == 2 ? x1 : x0));
        put16(r + 22 + 4 * k, 4 * (k >= 2 ? y1 : y0));
    }
}

static void picture(void)
{
    u32 w = full ? 720 : 256, h = full ? 480 : 256;

    put16(cani, 1);                         /* version, frames */
    put16(cani + 2, 1);
    put16(cani + 4, w);
    put16(cani + 6, h);
    put16(cani + 8, 2);                     /* records, their bytes */
    put32(cani + 12, 2 * REC);
    rect(cani + 64, full ? 0 : 8, full ? 0 : 96, full ? w : w - 8, full ? h : 176, 0x202020ffu);
    rect(cani + 64 + REC, w / 4, h / 2 - 8, w - w / 4, h / 2 + 8, 0xe0a030ffu);
}

/* core's: the drawing changed, in the task of our own draw or off. Only a note: the key hook draws the panel again */
static void want_repaint(void)
{
    repaint = 1;
}

static int ram(u32 p)
{
    return p >= RAM_LO && p < RAM_HI && !(p & 3);
}

/* The screen's panel drawn again, as the screen does after a key that changed something (GUI task) */
static void panel_draw(void)
{
    u32 screen = *(volatile u32 *)PM_SCREEN, panel, methods, fn;

    if (!ram(screen) || !ram(panel = *(volatile u32 *)(screen + 4)) || !ram(methods = *(volatile u32 *)panel))
        return;
    fn = *(volatile u32 *)methods;
    if (fn >= CODE_LO && fn < CODE_HI)
        drawx_method(fn, panel);
}

static void toggle(void)
{
    int rc;

    repaint = 0;
    if (up) {
        up = 0;
        draw->off(self, OMK_SCREEN_PICTMODE);
        api->log(self, OMK_LOG_INFO, "drawing off, %u key events kept", kept);
    } else {
        rc = draw->draw(self, OMK_SCREEN_PICTMODE, cani, sizeof(cani));
        up = !rc;
        kept = 0;
        api->log(self, rc ? OMK_LOG_WARN : OMK_LOG_INFO, "%s drawing: %d", full ? "whole-screen" : "strip", rc);
    }
    if (repaint)
        panel_draw();
}

/* The keys a whole-screen drawing keeps from the screen, up or ending: the ones that move the strip, change the item, choose or open
 * something. Never the others - a half-press must always reach the camera */
static int screen_key(u32 event)
{
    static const u16 keys[] = {0x9004, 0x9006, 0x9008, 0x900a, 0x900c, 0x900e, 0x9016};     /* arrows, OK, MENU, trash */
    u32 k;

    if (event == 0x9031 || event == 0x9032 || event == 0xf802)      /* the dials, OK held */
        return 1;
    for (k = 0; k < sizeof(keys) / sizeof(keys[0]); k++)
        if (keys[k] == (event & ~1u))
            return 1;
    return 0;
}

/* From drawx.s, before the screen's action (GUI task, CPU 0): 1 - the key is ours, the screen never sees it */
int drawx_key(u32 event)
{
    u32 st;

    if (x->cpu() != 0)
        return 0;
    event &= 0xffff;
    if (event == KEY_INFO + 1) {            /* a release goes where its press went */
        st = info_kept;
        info_kept = 0;
        return (int)st;
    }
    st = draw->state(OMK_SCREEN_PICTMODE);
    if ((st & OMK_DRAW_FULL_ENDING) && (event == KEY_INFO || screen_key(event))) {
        draw->settle(self, OMK_SCREEN_PICTMODE);    /* the display back now if it can be: then the key is the screen's again,
                                                       not only once core stops reporting the ending */
        st = draw->state(OMK_SCREEN_PICTMODE);
    }
    if (st & OMK_DRAW_FULL_ENDING) {        /* the camera's own display is not back yet: the screen's keys and INFO wait, */
        if (event == KEY_INFO)              /* a half-press and the rest go through */
            info_kept = 1;
        if (event == KEY_INFO || screen_key(event))
            return 1;
        if (event == KEY_TIMEOUT)           /* where the display can be put back */
            draw->settle(self, OMK_SCREEN_PICTMODE);
        return 0;
    }
    if (up && full && !(st & OMK_DRAW_FULL_UP))
        up = 0;                             /* core took it down: the strip lost the cursor */
    if (event == KEY_INFO && (up || (drawx_setting(PM_ITEM_NOW) & 0xffff) == PM_ITEM_STRIP)) {
        toggle();
        info_kept = 1;
        return 1;
    }
    if (event == KEY_TIMEOUT && up) {       /* the screen closes: the drawing goes first */
        toggle();
        return 0;
    }
    if (up && full && keep && screen_key(event)) {
        kept++;
        return 1;
    }
    return 0;
}

/* Core task: the screen left another way (a half-press, sleep) with the drawing still up */
static void watch(void *ctx)
{
    u32 app, keys;

    (void)ctx;
    if (up && (x->ui_state(&app, &keys) || app != PM_APP)) {
        up = 0;
        draw->off(self, OMK_SCREEN_PICTMODE);
        api->log(self, OMK_LOG_INFO, "the screen was left: drawing off");
    }
}

int ext_init(const omk_api *a, omk_mod *m, const omk_ext_api *t)
{
    static const u8 stock[5] = {0xcf, 0xf0, 0xf8, 0xfe, 0xc8};
    const void *table;
    u32 size;
    int claim;

    if (!a || !t || a->version < OMK_API_VERSION || a->size < sizeof(*a) || t->version < 1 || t->size < sizeof(*t))
        return -1;
    api = a;
    self = m;
    x = t;
    OMK_MODULE_KIND(api, self);
    if (api->svc_find(self, OMK_DRAW_SVC, OMK_DRAW_VERSION, &table, &size) || size < sizeof(*draw)) {
        api->log(self, OMK_LOG_ERROR, "no " OMK_DRAW_SVC " here");
        return -2;
    }
    draw = table;
    full = api->cfg_str(self, "screen", "strip")[0] == 'f';
    keep = api->cfg_bool(self, "keys", 1);
    picture();
    if (draw->begin(self, OMK_SCREEN_PICTMODE, want_repaint, 0))
        return -3;                          /* another owner */
    if (api->every(self, WATCH_MS, watch, 0))
        return -4;
    claim = x->hook_begin(self);
    if (claim < 0 || x->hook_jump(claim, PM_ACTION, stock, sizeof(stock), drawx_tramp) || x->hook_commit(claim))
        return -5;
    api->log(self, OMK_LOG_INFO, "INFO on the picture mode strip: a %s drawing", full ? "whole-screen" : "strip");
    return 0;
}
