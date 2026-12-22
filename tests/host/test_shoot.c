/* The test scenario's state machine (src/core/shoot.c) against a simulated camera: the order of the key presses, every
 * press released on every way out (done, pictures not made, stop, power-off), the watchdog of a stuck half-press, the
 * steps' parsing and presets. Run by tests/host/run.sh: test_shoot <empty dir> [keys|wifi] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "omk_core.h"
#include "omk_log.h"
#include "omk_shoot.h"
#include "omk_handsfree.h"
#include "omk_power.h"
#include "host_drv.h"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* The simulated camera: the key image, the application state, the picture counter. The key image K4 (drv_ui_probe's
 * keys: 0x14 with Trg1 pressed, 0x16 released, as the camera's logs show them) follows the half-press of the keys path; the
 * firmware may rewrite it (blip_ms: Trg1 dropped from it while it is held, as seen on a camera after the USB choice). The
 * application leaves the half-press state when Trg1 goes out of the image; a full press without Trg1 in the image (or
 * Trg1 dropped while the full press is held) leaves it in 0x5101 (latched) until a release of Trg1 that is a change of the
 * image - a release of a Trg1 already released there is none */
static struct {
    int down[2];                            /* the keys as the camera sees them */
    u32 half_since, release_ms;             /* when the half-press went down; when the full press went up (0 - not yet) */
    int no_half;                            /* never shows the half-press state */
    int makes;                              /* a full press makes a picture */
    u32 stuck_ms;                           /* the half-press state stays this long after the release (until a release of
                                               Trg1 that changes the image) */
    u32 path, presses, releases, extra_releases;
    char trace[512];
    u32 looks[8], nlooks, profs[8], nprofs, look_count;
    int look_on;
    int usb;                                /* in a mode of USB (MTP): the application state is not readable */
    int img;                                /* Trg1 pressed in the key image (keys path) */
    int latched;                            /* 0x5101 that only a release of Trg1 in the image ends */
    u32 blip_ms, blips, blips_max;          /* Trg1 dropped from the image blip_ms after it went down, blips_max times */
    u32 transient_until;                    /* the application in a transition (0x0002) until then */
} cam;

void modules_power(u32 event);              /* power.c's call to the modules (module.c is not in this program) */

void modules_power(u32 event)
{
    (void)event;
}

static u32 now_ms(void)
{
    return omk_ms();
}

static u32 stuck_until;                     /* K2: the half-press state for stuck_ms after the picture (camera_step) */

int drv_shutter(u32 key, int down, u32 path)
{
    char *t = cam.trace + strlen(cam.trace);

    if (key > 1)
        return -1;
    cam.path = path;
    if (strlen(cam.trace) + 4 < sizeof(cam.trace))
        sprintf(t, "%c%d ", key ? 'F' : 'H', down ? 1 : 0);
    if (down) {
        cam.presses++;
        if (key == 0 && !cam.img)           /* a change of the image (the Wi-Fi events leave it alone) */
            cam.half_since = now_ms();
        if (key == 1 && !cam.img && path == DRV_SHUTTER_KEYS && !cam.no_half)
            cam.latched = 1;                /* a lone full press: the key task's own Trg1, never released */
    } else {
        cam.releases++;
        if (!cam.down[key])
            cam.extra_releases++;
        if (key == 1 && cam.down[1])
            cam.release_ms = now_ms();
    }
    if (key == 0 && path == DRV_SHUTTER_KEYS) {
        if (!down && cam.img)
            cam.latched = 0, stuck_until = 0;   /* a change of the image: the application takes the release */
        cam.img = down != 0;
    }
    cam.down[key] = down != 0;
    return 0;
}

/* K2: half-press state 100 ms after the half-press went down (in the image); and for stuck_ms after its release */
int drv_ui_probe(u32 *app, u32 *keys)
{
    u32 now = now_ms();
    int half = cam.path == DRV_SHUTTER_KEYS ? cam.img : cam.down[0];

    *keys = cam.img ? 0x14 : 0x16;
    if (cam.usb)
        return -1;
    if (!cam.no_half && ((half && now - cam.half_since >= 100) || cam.latched || (stuck_until && now < stuck_until))) {
        *app = 0x5101;
        return DRV_UI_HALF;
    }
    if (cam.transient_until && (s32)(now - cam.transient_until) < 0) {
        *app = 0x0002;
        return DRV_UI_TRANSIENT;
    }
    *app = 0x5100;
    return 0;
}

static u32 ui_entry(void);

void drv_look_stats(drv_look_info *st)
{
    memset(st, 0, sizeof(*st));
    st->count = cam.look_count;
    st->active = cam.look_on;
    st->index = ui_entry();
}

int drv_look_choose(int on, u32 index)
{
    if (!cam.look_count)
        return -1;
    if (on && index >= cam.look_count)
        return -1;
    cam.look_on = on;
    if (cam.nlooks < 8)
        cam.looks[cam.nlooks++] = on ? index : 0xff;
    return 0;
}

int drv_look_find(const char *name)
{
    return !strcmp(name, "Tri-X") ? 1 : -1;
}

void drv_prof_choose(u32 prof)
{
    if (cam.nprofs < 8)
        cam.profs[cam.nprofs++] = prof;
}

/* The ui scripts' screen: a column of items the up and down keys walk (on the release), the rear dial steps the entry
 * on the look's item, INFO counted; every call in ui.trace. The GUI's screen: 0x0101 shooting, PLAY (released) to the
 * playback 0x0601 and back; OK in the playback a development 0x0602 for `busy` reads of the screen, then 0x0601 again */
static const u32 ui_col[] = {111, 5029, 5356, 5375};
static struct {
    u32 at, entry, infos, held, set111, gui, busy;
    char trace[1024];
} ui;

u32 drv_gui_state(void)
{
    if (!ui.gui)
        ui.gui = 0x0101;
    if (ui.gui == 0x0602 && ui.busy && !--ui.busy)
        ui.gui = 0x0601;
    return ui.gui;
}

int drv_key(u32 code, int down)
{
    char *t = ui.trace + strlen(ui.trace);

    if (code != DRV_KEY_OK && code != DRV_KEY_UP && code != DRV_KEY_DOWN && code != DRV_KEY_INFO && code != DRV_KEY_PLAY)
        return -1;
    if (strlen(ui.trace) + 12 < sizeof(ui.trace))
        sprintf(t, "K%x%c ", code, down ? 'd' : 'u');
    ui.held += down ? 1 : -1;
    if (!down && code == DRV_KEY_DOWN && ui.at + 1 < 4)
        ui.at++;
    if (!down && code == DRV_KEY_UP && ui.at)
        ui.at--;
    if (!down && code == DRV_KEY_INFO)
        ui.infos++;
    if (!down && code == DRV_KEY_PLAY)
        ui.gui = drv_gui_state() == 0x0101 ? 0x0601 : 0x0101;
    if (!down && code == DRV_KEY_OK && drv_gui_state() == 0x0601) {
        ui.gui = 0x0602;
        ui.busy = 20;
    }
    return 0;
}

int drv_dial(int rear, int detents)
{
    char *t = ui.trace + strlen(ui.trace);

    if (strlen(ui.trace) + 12 < sizeof(ui.trace))
        sprintf(t, "D%c%+d ", rear ? 's' : 'm', detents);
    if (rear && ui_col[ui.at] == 5029)
        ui.entry = (ui.entry + (detents > 0 ? 1 : 2)) % 3;
    if (rear && ui_col[ui.at] == 111)
        ui.set111 += detents;
    return 0;
}

static u32 ui_entry(void)
{
    return ui.entry;
}

u32 drv_look_item_now(void)
{
    return ui_col[ui.at];
}

u32 drv_setting_read(u32 id)
{
    return id == 111 ? ui.set111 : 0;
}

/* The camera between two passes of the core loop: the picture made 400 ms after the full press's release */
static void camera_step(void)
{
    u32 now = now_ms();

    if (cam.release_ms && now - cam.release_ms >= 400) {
        if (cam.makes)
            host_prof_takes++;
        cam.release_ms = 0;
        if (cam.stuck_ms)
            stuck_until = now + cam.stuck_ms;
    }
    if (stuck_until && cam.path == DRV_SHUTTER_WIFI && !cam.down[0] && cam.releases >= 2 && cam.extra_releases)
        stuck_until = 0;                    /* the Wi-Fi events: a second release clears it */
    if (cam.blip_ms && cam.blips < cam.blips_max && cam.img && now - cam.half_since >= cam.blip_ms) {
        cam.img = 0;                        /* the firmware rewrites the image from the real inputs: Trg1 is gone */
        cam.blips++;
        if (cam.down[1])
            cam.latched = 1;
    }
}

/* Runs the core loop's calls for up to ms; stops early when the scenario is not running and stop_idle */
static void run(u32 ms, int stop_idle)
{
    u32 end = now_ms() + ms, next = now_ms();
    shoot_info si;

    while ((s32)(now_ms() - end) < 0) {
        camera_step();
        if ((s32)(now_ms() - next) >= 0) {
            u32 d = shoot_service(now_ms(), 250);

            CHECK(d >= 20 && d <= 250);
            next = now_ms() + d;
        }
        shoot_status(&si);
        if (stop_idle && si.state != SHOOT_RUNNING)
            return;
        drv_sleep(10);
    }
}

static void reset_cam(void)
{
    memset(&cam, 0, sizeof(cam));
    cam.makes = 1;
    cam.look_count = 3;
    stuck_until = 0;
}

static int all_released(void)
{
    return !cam.down[0] && !cam.down[1];
}

static void test_parse(void)
{
    CHECK(shoot_parse("look:1, look:Tri-X , prof:c3, prof:m1, stock, keep") == 0);
    CHECK(shoot_parse("") == 0);
    CHECK(shoot_parse(0) == 0);
    CHECK(shoot_parse("look:0") == -1);
    CHECK(shoot_parse("look:") == -1);
    CHECK(shoot_parse("prof:x1") == -1);
    CHECK(shoot_parse("prof:c16") == -1);
    CHECK(shoot_parse("nothing") == -1);
    CHECK(shoot_parse("look:a-name-much-longer-than-the-buffer-of-a-step") == -1);
    /* a look's name takes up to 31 characters, as look_list: the 27 of 'Kodak Ektachrome E100 Night' too */
    CHECK(shoot_parse("look:Kodak Gold 200, keep, look:Kodak Ektachrome E100 Night, keep") == 0);
    CHECK(shoot_parse(" look:abcdefghijklmnopqrstuvwxyz01234 , keep") == 0);
    CHECK(shoot_parse("look:abcdefghijklmnopqrstuvwxyz012345") == -1);
    CHECK(shoot_parse("look:Kodak Ektar 100, keep, look:Kodak Gold 200, keep, look:Fujifilm Eterna 500, keep, "
                      "look:Kodak Ektachrome E100 Night, keep, look:Ilford HP5 Plus 400, keep, look:Kodak Tri-X 400 SHC, "
                      "keep, look:Kodak Gold 200, keep") == 0);
    CHECK(shoot_parse("keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep") == 0);
    CHECK(shoot_parse("keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep,keep") == -1);
}

static void write_ui(const char *name, const char *text)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/UI", host_dir);
    mkdir(p, 0777);
    snprintf(p, sizeof(p), "%s/UI/%s.TXT", host_dir, name);
    f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

static int ui_parse(const char *name, const char *text, u32 *n)
{
    char t[256];

    strcpy(t, text);
    return shoot_ui_parse(name, t, (u32)strlen(t), n);
}

/* The ui scripts: the parse (its refusals), a script walked to its end with a picture inside it after a look step,
 * an expectation not met (the scenario fails, no key left held), a stop during a hold (the key released) */
static void test_ui(void)
{
    u32 n;
    shoot_info si;

    shoot_ui_clear();
    CHECK(ui_parse("A", "press ok\r\n; a comment\r\n\r\ndial sub -2 2500 ; two back\nexpect item 5029\nshot\nshot\nlog tag\n",
                   &n) == 0 && n == 0 && shoot_ui_shots(0) == 2);
    CHECK(ui_parse("B", "press shutter\n", &n) == -1);
    CHECK(ui_parse("B", "dial sub 9\n", &n) == -1);
    CHECK(ui_parse("B", "peek 0x10000000\n", &n) == -1);
    CHECK(ui_parse("C", "peek 0x610c1868\nshot", &n) == 0 && n == 1 && shoot_ui_shots(1) == 1);
    CHECK(ui_parse("B", "find item 5029 down\n", &n) == -1);
    CHECK(ui_parse("B", "; nothing\n", &n) == -1);
    CHECK(ui_parse("D", "press play\nexpect gui 0x0601\nawait gui 0x0601 30000\n", &n) == 0 && n == 2);
    CHECK(ui_parse("B", "expect gui 0x10000\n", &n) == -1);
    CHECK(ui_parse("B", "await gui 0x0601\n", &n) == -1);
    CHECK(ui_parse("B", "await gui 0x0601 50\n", &n) == -1);      /* less than one read's period */
    CHECK(ui_parse("B", "await gui 0x0601 60001\n", &n) == -1);
    CHECK(ui_parse("B", "await item 5029 1000\n", &n) == -1);
    CHECK(shoot_parse("ui:NOFILE") == -1);
    CHECK(shoot_parse("ui:TOO-LONG-NAME") == -1);

    reset_cam();
    memset(&ui, 0, sizeof(ui));
    write_ui("WALK", "press ok 500\npress ok\nfind item 5029 down 3\nexpect entry 1\ndial sub -2 800\nexpect entry 2\n"
                     "press down\nexpect item 5356\nhold ok 2500 1000\npress up\npress info\nshot\n"
                     "press up\nfind set 111 2 sub 4\nlog end\n");
    CHECK(shoot_start("look:1, ui:WALK", 0) == 0);
    shoot_status(&si);
    CHECK(si.total == 2);                   /* the look step's 1 (shots = 1 of SHOOT.RUN, test_once) and the script's 1 */
    run(120000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 2 && si.failed == 0);
    CHECK(!strcmp(ui.trace, "K4d K4u K4d K4u K6d K6u Ds-1 Ds-1 K6d K6u K4d K4u K5d K5u K1205d K1205u K5d K5u Ds+1 Ds+1 "));
    CHECK(ui.infos == 1 && ui.held == 0 && ui.entry == 1 && ui.set111 == 2);
    CHECK(!strcmp(cam.trace, "H1 F1 F0 H0 H1 F1 F0 H0 "));

    reset_cam();
    memset(&ui, 0, sizeof(ui));
    write_ui("MISS", "press down\nexpect item 5356\npress down\n");
    CHECK(shoot_start("ui:MISS", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && ui.held == 0 && !strcmp(ui.trace, "K6d K6u "));

    /* the development walk: the playback, a development awaited (2 s of reads), its screen expected, back to shooting;
     * then an await that times out - the scenario fails with nothing held */
    reset_cam();
    memset(&ui, 0, sizeof(ui));
    write_ui("DEV", "press play 500\nexpect gui 0x0601\nlog play\npress ok 200\nexpect gui 0x0602\n"
                    "await gui 0x0601 5000\npress play\nexpect gui 0x0101\n");
    CHECK(shoot_start("ui:DEV", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && ui.held == 0 && !strcmp(ui.trace, "K87d K87u K4d K4u K87d K87u "));
    reset_cam();
    memset(&ui, 0, sizeof(ui));
    write_ui("SLOW", "press play 500\npress ok 200\nawait gui 0x0601 1000\npress play\n");
    CHECK(shoot_start("ui:SLOW", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && ui.held == 0 && !strcmp(ui.trace, "K87d K87u K4d K4u "));

    reset_cam();
    memset(&ui, 0, sizeof(ui));
    write_ui("HOLD", "hold ok 9000\n");
    CHECK(shoot_start("ui:HOLD", 0) == 0);
    run(6000, 0);
    CHECK(ui.held == 1);
    shoot_stop();
    shoot_status(&si);
    CHECK(si.state == SHOOT_STOPPED && ui.held == 0 && !strcmp(ui.trace, "K4d K4u "));
}

/* Two steps of two pictures: the presets in order, each picture H1 F1 F0 H0 */
static void test_done(int wifi)
{
    shoot_info si;

    reset_cam();
    CHECK(shoot_start("look:1, look:Tri-X", 1000) == 0);
    CHECK(shoot_start(0, 0) == -2);         /* one at a time */
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE);
    CHECK(si.taken == 4 && si.failed == 0 && si.total == 4);
    CHECK(!strcmp(cam.trace, "H1 F1 F0 H0 H1 F1 F0 H0 H1 F1 F0 H0 H1 F1 F0 H0 "));
    CHECK(cam.nlooks == 2 && cam.looks[0] == 0 && cam.looks[1] == 1);
    CHECK(cam.path == (u32)(wifi ? DRV_SHUTTER_WIFI : DRV_SHUTTER_KEYS));
    CHECK(all_released() && cam.extra_releases == 0);
}

/* No picture ever: three in a row not made - the scenario stops, nothing stays pressed */
static void test_no_pictures(void)
{
    shoot_info si;

    reset_cam();
    cam.makes = 0;
    CHECK(shoot_start("keep", 0) == 0);
    run(120000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE);          /* shots = 2: both not made (two in a row), then the end of the steps */
    CHECK(si.taken == 0 && si.failed == 2);
    CHECK(all_released());
    reset_cam();
    cam.makes = 0;
    CHECK(shoot_start("keep, keep", 0) == 0);
    run(200000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && si.failed == 3);   /* FAILS_MAX in a row */
    CHECK(all_released());
}

/* A stop while the half-press is down, a power-off while the full press is down: both released, the full one first */
static void test_ways_out(void)
{
    shoot_info si;
    u32 i;

    reset_cam();
    CHECK(shoot_start("keep", 0) == 0);
    for (i = 0; i < 2000 && !cam.down[0]; i++)
        run(10, 0);
    CHECK(cam.down[0]);
    shoot_stop();
    shoot_status(&si);
    CHECK(si.state == SHOOT_STOPPED);
    CHECK(all_released());
    reset_cam();
    CHECK(shoot_start("keep", 0) == 0);
    for (i = 0; i < 3000 && !cam.down[1]; i++)
        run(10, 0);
    CHECK(cam.down[0] && cam.down[1]);
    shoot_power_lost();                     /* a power-off began (the cable out in the PC mode, cancelled by the lever) */
    shoot_status(&si);
    CHECK(si.state == SHOOT_RUNNING && si.waiting);
    CHECK(all_released());
    CHECK(strstr(cam.trace, "F1 F0 H0 ") != 0);
    shoot_power_lost();                     /* again while it lasts: nothing more sent */
    CHECK(cam.releases == 2);
    cam.usb = 1;                            /* not shooting for a while, then shooting again: the picture taken again */
    run(5000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_RUNNING && si.waiting && cam.presses == 2);
    cam.usb = 0;
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 2 && si.failed == 0 && all_released());
    shoot_power_lost();                     /* nothing running: nothing sent */
    CHECK(cam.releases == 6);
}

/* The half-press state stays after the release, Trg1 released in the key image: a release alone would change nothing
 * there - the watchdog sends a press and a release (one change of the image each), once a picture; the picture counts */
static void test_stuck(void)
{
    shoot_info si;

    reset_cam();
    cam.stuck_ms = 60000;
    CHECK(shoot_start("keep", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.taken == 2 && si.state == SHOOT_DONE);
    CHECK(!strcmp(cam.trace, "H1 F1 F0 H0 H1 H0 H1 F1 F0 H0 H1 H0 "));
    CHECK(cam.extra_releases == 0);
    CHECK(all_released() && !cam.latched);
}

/* The firmware drops our half-press from the key image (K4 rewritten, seen on a camera after the USB choice):
 * - while the scenario waits in the half-press: pressed again, the full press only after its state is back - no lone
 *   full press, nothing left latched in 0x5101;
 * - while the full press is held: pressed again before the full press's release, so that the half-press's release is a
 *   change of the image;
 * - every time: at most 2 presses again, then the picture fails without a full press, everything released */
static void test_lost_half(void)
{
    shoot_info si;

    reset_cam();
    cam.blip_ms = 200;                      /* after the half-press state (100 ms), before the full press (+300 ms) */
    cam.blips_max = 1;
    CHECK(shoot_start("keep", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 2 && si.failed == 0);
    CHECK(cam.blips == 1 && !strcmp(cam.trace, "H1 H1 F1 F0 H0 H1 F1 F0 H0 "));
    CHECK(all_released() && !cam.latched && cam.extra_releases == 0);

    reset_cam();
    cam.blip_ms = 470;                      /* the full press at about 400-420 ms, held 150 */
    cam.blips_max = 1;
    CHECK(shoot_start("keep", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 2 && si.failed == 0);
    CHECK(cam.blips == 1 && !strcmp(cam.trace, "H1 F1 H1 F0 H0 H1 F1 F0 H0 "));
    CHECK(all_released() && !cam.latched);

    reset_cam();
    cam.blip_ms = 200;
    cam.blips_max = 100;
    CHECK(shoot_start("keep", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 0 && si.failed == 2);   /* shots = 2: two not made, not three */
    CHECK(!strcmp(cam.trace, "H1 H1 H1 H0 H1 H1 H1 H0 "));
    CHECK(all_released() && !cam.latched);
}

/* A ui script's step does not begin while the application is in a transition or a half-press: it waits until the state
 * ends; a half-press nobody holds (Trg1 released in the image) gets the watchdog's press and release after 3 s; a state
 * that does not end in 10 s fails the scenario with no key of the script pressed */
static void test_calm(void)
{
    shoot_info si;
    u32 i, t;

    write_ui("CALM", "press play\nexpect gui 0x0601\npress play\n");
    reset_cam();
    memset(&ui, 0, sizeof(ui));
    CHECK(shoot_start("ui:CALM", 1000) == 0);
    for (i = 0, si.waiting = 1; i < 1000 && si.waiting; i++) {  /* the camera shoots: the start's delay begins */
        run(10, 0);
        shoot_status(&si);
    }
    cam.transient_until = now_ms() + 3000;
    run(2900, 0);
    CHECK(!ui.trace[0]);                    /* nothing yet */
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && !strcmp(ui.trace, "K87d K87u K87d K87u ") && cam.presses == 0);

    reset_cam();
    memset(&ui, 0, sizeof(ui));
    CHECK(shoot_start("ui:CALM", 1000) == 0);
    for (i = 0, si.waiting = 1; i < 1000 && si.waiting; i++) {
        run(10, 0);
        shoot_status(&si);
    }
    stuck_until = now_ms() + 600000;        /* 0x5101 with Trg1 released in the image */
    t = now_ms();
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && !strcmp(ui.trace, "K87d K87u K87d K87u "));
    CHECK(!strcmp(cam.trace, "H1 H0 ") && !stuck_until && now_ms() - t >= 4000);

    reset_cam();
    memset(&ui, 0, sizeof(ui));
    CHECK(shoot_start("ui:CALM", 1000) == 0);
    for (i = 0, si.waiting = 1; i < 1000 && si.waiting; i++) {
        run(10, 0);
        shoot_status(&si);
    }
    cam.transient_until = now_ms() + 600000;
    t = now_ms();
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && strstr(si.why, "before a ui script") && !ui.trace[0] && ui.held == 0);
    CHECK(now_ms() - t >= 11000 && now_ms() - t < 12500 && cam.presses == 0);
}

/* No half-press state ever (focus not found, say): the full press after `half` anyway */
static void test_no_half(void)
{
    shoot_info si;

    reset_cam();
    cam.no_half = 1;
    CHECK(shoot_start("keep", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.taken == 2 && si.state == SHOOT_DONE);
    CHECK(all_released());
}

/* Presets that are not there: a profile step without the profiles' owner, a look entry out of range - their pictures are
 * not taken, no key is pressed for them */
static void test_bad_presets(void)
{
    shoot_info si;

    reset_cam();
    CHECK(shoot_start("prof:c1, look:9", 0) == 0);
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.taken == 0 && si.failed == 4 && si.state == SHOOT_DONE);
    CHECK(cam.presses == 0 && cam.nprofs == 0);
    reset_cam();
    CHECK(shoot_start("stock", 0) == 0);    /* the look off */
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.taken == 2 && cam.nlooks == 1 && cam.looks[0] == 0xff);
}

/* A start while the camera does not shoot (USB): nothing is pressed until it does, then the scenario runs; and the time
 * limit of that wait (arm_wait = 20000 in the test's OMKIT.INI) */
static void test_armed(void)
{
    shoot_info si;

    reset_cam();
    cam.usb = 1;
    CHECK(shoot_start("keep", 0) == 0);
    run(15000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_RUNNING && si.waiting && cam.presses == 0);
    cam.usb = 0;
    run(1000, 1);
    shoot_status(&si);
    CHECK(si.waiting && cam.presses == 0);  /* ARM_SETTLE: two seconds of shooting first */
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && !si.waiting && si.taken == 2 && all_released());
    reset_cam();
    cam.usb = 1;
    CHECK(shoot_start("keep", 0) == 0);
    run(30000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && cam.presses == 0);
}

static int exists(const char *name)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/%s", host_dir, name);
    f = fopen(p, "rb");
    if (f)
        fclose(f);
    return f != 0;
}

/* SHOOT.RUN of the OMKit folder: its keys over those of OMKIT.INI, removed before the scenario starts; a header of another
 * section is a line not understood and its keys are not used */
static void test_once(void)
{
    shoot_info si;
    char p[512];
    FILE *f;

    reset_cam();
    snprintf(p, sizeof(p), "%s/SHOOT.RUN", host_dir);
    f = fopen(p, "wb");
    fprintf(f, "; one picture\r\n[shoot]\r\nsteps = keep\r\nshots = 1\r\nstart_delay = 0\r\n[core]\r\nlog = off\r\n");
    fclose(f);
    shoot_setup(now_ms());
    CHECK(!exists("SHOOT.RUN"));
    CHECK(!str_ieq(cfg_str("core", "log", "none"), "off") && !cfg_str("shoot", "log", 0));
    CHECK(str_ieq(cfg_str("shoot", "shots", ""), "1"));
    run(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 1 && si.total == 1);
    shoot_setup(now_ms());                  /* once per start: nothing more */
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 1);
}

/* ---- the scenario without hands (core/handsfree.c) ---- */
static void write_once(const char *text)
{
    char p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/SHOOT.RUN", host_dir);
    f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

static int read_end(char *b, u32 max)
{
    char p[512];
    FILE *f;
    size_t n;

    snprintf(p, sizeof(p), "%s/SHOOT.END", host_dir);
    f = fopen(p, "rb");
    if (!f)
        return -1;
    n = fread(b, 1, max - 1, f);
    fclose(f);
    b[n] = 0;
    return (int)n;
}

/* The core loop with the hands-free part: the scenario, then hf_service; the camera's USB as the firmware would apply it.
 * Stops early at a power-off job posted, with stop_on_post. end_transient: the application in a transition for this long
 * from the scenario's end (at end_t) */
static u32 end_transient, end_t;

static void run_hands(u32 ms, int stop_on_post)
{
    u32 end = now_ms() + ms, next = now_ms(), posts = host_hfw_posts;
    shoot_info si;

    while ((s32)(now_ms() - end) < 0 && !(stop_on_post && host_hfw_posts != posts)) {
        camera_step();
        if ((s32)(now_ms() - next) >= 0) {
            next = now_ms() + shoot_service(now_ms(), 250);
            shoot_status(&si);
            if (end_transient && si.state != SHOOT_RUNNING && si.state != SHOOT_IDLE) {
                cam.transient_until = now_ms() + end_transient;
                end_t = now_ms();
                end_transient = 0;
            }
            hf_service(now_ms());
        }
        if (cam.usb && host_ok_presses && host_usb_choice == DRV_USB_DIALOG) {
            host_usb_take(1);               /* OK in the dialog takes the item under the cursor: Storage, say */
            cam.usb = host_usb_choice != DRV_USB_CHARGE;
        }
        drv_sleep(10);
    }
}

/* A start with the cable in and the dialog up: the hold, OK pressed, charge only; the scenario; SHOOT.END; USB let go; the
 * power-off job; then the next start answers the dialog with MTP once */
static void test_hands_full(void)
{
    char b[300];
    shoot_info si;

    reset_cam();
    cam.usb = 1;                            /* the PC mode: the dialog */
    host_usb_choice = DRV_USB_DIALOG;
    write_once("[shoot]\r\nsteps = keep\r\nshots = 2\r\nstart_delay = 0\r\nhands_free = on\r\nsession = AB12CD34\r\n");
    hf_setup(shoot_once());
    CHECK(host_usb_installs == 1 && host_usb_mode == DRV_USB_CHARGE && hf_active());
    CHECK(!exists("SHOOT.RUN"));
    shoot_setup(now_ms());
    run_hands(60000, 1);
    shoot_status(&si);
    CHECK(host_ok_presses == 1 && host_usb_hits == 1 && host_usb_choice == DRV_USB_CHARGE);
    CHECK(si.state == SHOOT_DONE && si.taken == 2);
    CHECK(host_usb_mode == 0 && !hf_active());
    CHECK(read_end(b, sizeof(b)) == HF_RESULT_SIZE);
    CHECK(strstr(b, "session=AB12CD34\r\nrun=HOSTRUN1\r\n") && strstr(b, "result=done\r\n") &&
          strstr(b, "taken=2\r\ntotal=2\r\n") && strstr(b, "connect=mtp \r\n"));
    CHECK(host_hfw_posts == 1 && host_resets == 0);
    power_hook(POWER_HOOK_OFF, 11);         /* HLS_CALLBACK runs the job: the power-off hook, the settings, the card */
    run_hands(500, 0);
    host_k3 = 1;
    run_hands(500, 0);
    power_hook(POWER_HOOK_CARD_OFF, 0);
    run_hands(5000, 0);
    CHECK(host_hfw_posts == 1 && host_resets == 0);
}

/* The start after it: SHOOT.END asks for MTP once; the dialog answered with OK, the hook makes it MTP, then lets go */
static void test_hands_next(void)
{
    char b[300], p[512];
    FILE *f;

    snprintf(p, sizeof(p), "%s/SHOOT.END", host_dir);
    f = fopen(p, "wb");
    fprintf(f, "session=AB12CD34\r\nresult=done\r\nconnect=mtp \r\n%*s\r\n", HF_RESULT_SIZE - 47, "");
    fclose(f);
    reset_cam();
    cam.usb = 1;
    host_usb_choice = DRV_USB_DIALOG;
    hf_setup(0);
    CHECK(host_usb_mode == DRV_USB_MTP);
    CHECK(read_end(b, sizeof(b)) == HF_RESULT_SIZE && strstr(b, "connect=none\r\n"));
    run_hands(5000, 0);
    CHECK(host_ok_presses == 1 && host_usb_choice == DRV_USB_MTP && host_usb_mode == 0);
    hf_setup(0);                            /* asked once only */
    CHECK(host_usb_mode == 0);
}

/* The camera connects to the computer (its USB mode MTP, chosen before core started): the scenario ends at once, no
 * restart - the computer finds it connected */
static void test_hands_missed(void)
{
    char b[300];
    shoot_info si;

    reset_cam();
    cam.usb = 1;
    host_usb_choice = DRV_USB_MTP;
    write_once("[shoot]\r\nsteps = keep\r\nhands_free = on\r\nsession = 00000002\r\n");
    hf_setup(shoot_once());
    shoot_setup(now_ms());
    run_hands(10000, 0);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && host_ok_presses == 0 && host_hfw_posts == 0 && host_usb_mode == 0);
    CHECK(read_end(b, sizeof(b)) > 0 && strstr(b, "session=00000002") && strstr(b, "result=failed") &&
          strstr(b, "connected to the computer") && strstr(b, "connect=none"));
}

/* The application stuck: the scenario ends 30 s after the task dump; the power-off job is not taken (no power-off hook),
 * posted once more, then the watchdog */
static void test_hands_stuck(void)
{
    char b[300];
    shoot_info si;

    reset_cam();
    host_usb_choice = DRV_USB_CHARGE;       /* the hook was in time: charge only at once */
    write_once("[shoot]\r\nsteps = keep\r\nshots = 20\r\ninterval = 3000\r\nhands_free = on\r\nsession = 00000003\r\n");
    hf_setup(shoot_once());
    shoot_setup(now_ms());
    run_hands(8000, 0);
    host_stuck_since = now_ms() | 1;
    run_hands(29000, 0);
    shoot_status(&si);
    CHECK(si.state == SHOOT_RUNNING && si.taken >= 5 && host_hfw_posts == 0);
    run_hands(2000, 0);
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && all_released());
    CHECK(read_end(b, sizeof(b)) > 0 && strstr(b, "why=the application stuck") && strstr(b, "connect=mtp"));
    run_hands(5000, 0);
    CHECK(host_hfw_posts == 2 && host_resets == 1 && host_reset_cause == 0x4f4d4b48);
}

/* A step not understood in SHOOT.RUN: the scenario fails at once - SHOOT.END says so and the camera restarts once it shoots
 * (OK in the dialog taken as charge only, as at the end of every scenario), without the two minutes' wait for a start
 * that cannot come */
static void test_hands_badstep(void)
{
    char b[300];
    shoot_info si;
    u32 t0;

    reset_cam();
    cam.usb = 1;
    host_usb_choice = DRV_USB_DIALOG;
    write_once("[shoot]\r\nsteps = keep, look:a-name-much-longer-than-the-31-characters\r\nhands_free = on\r\n"
               "session = 00000004\r\n");
    hf_setup(shoot_once());
    shoot_setup(now_ms());
    shoot_status(&si);
    CHECK(si.state == SHOOT_FAILED && strstr(si.why, "not understood"));
    t0 = now_ms();
    run_hands(20000, 1);
    CHECK(host_hfw_posts == 1 && now_ms() - t0 < 10000);
    CHECK(host_ok_presses == 1 && host_usb_hits == 1);
    CHECK(read_end(b, sizeof(b)) > 0 && strstr(b, "session=00000004") && strstr(b, "result=failed") &&
          strstr(b, "not understood"));
}

/* The restart waits while the application is in a passing state at the scenario's end (the firmware's power-off does
 * not begin there): posted when it ends (calm, 2 s), or after 5 s anyway (calmlong, a state that does not end) */
static void test_hands_calm(u32 ms)
{
    shoot_info si;

    reset_cam();
    host_usb_choice = DRV_USB_CHARGE;
    write_once("[shoot]\r\nsteps = keep\r\nshots = 1\r\nstart_delay = 0\r\nhands_free = on\r\nsession = 00000005\r\n");
    hf_setup(shoot_once());
    shoot_setup(now_ms());
    end_transient = ms;
    run_hands(60000, 1);
    shoot_status(&si);
    CHECK(si.state == SHOOT_DONE && si.taken == 1 && host_hfw_posts == 1 && !end_transient);
    if (ms < 5000)
        CHECK(now_ms() - end_t >= ms && now_ms() - end_t < ms + 500);
    else
        CHECK(now_ms() - end_t >= 5000 && now_ms() - end_t < 5500);
}

/* hands_free in OMKIT.INI is not taken: one-shot only (OMKIT.INI of this group has it) */
static void test_hands_ini(void)
{
    write_once("[shoot]\r\nsteps = keep\r\n");
    hf_setup(shoot_once());
    CHECK(host_usb_installs == 0 && !hf_active());
}

int main(int argc, char **argv)
{
    int wifi = argc > 2 && !strcmp(argv[2], "wifi"), hands = argc > 2 && !strcmp(argv[2], "hands");
    FILE *f;
    char path[512];

    host_dir = argc > 1 ? argv[1] : ".";
    snprintf(path, sizeof(path), "%s/OMKIT.INI", host_dir);
    f = fopen(path, "wb");
    if (!f)
        return 2;
    fprintf(f, "[shoot]\r\nshots = 2\r\ninterval = 1000\r\nsettle = 500\r\nhalf = 1000\r\nhold = 150\r\nwrite = 5000\r\n"
               "arm_wait = 20000\r\ntrigger = %s\r\n%s", wifi ? "wifi" : "keys", hands ? "hands_free = on\r\n" : "");
    fclose(f);
    mem_init();
    CHECK(cfg_load() == 1);
    log_setup(0, OMK_LOG_DEBUG);
    if (hands) {                            /* each a start of its own: SHOOT.RUN is taken once per program */
        const char *t = argc > 3 ? argv[3] : "";

        if (!strcmp(t, "full"))
            test_hands_full();
        else if (!strcmp(t, "next"))
            test_hands_next();
        else if (!strcmp(t, "missed"))
            test_hands_missed();
        else if (!strcmp(t, "stuck"))
            test_hands_stuck();
        else if (!strcmp(t, "badstep"))
            test_hands_badstep();
        else if (!strcmp(t, "calm"))
            test_hands_calm(2000);
        else if (!strcmp(t, "calmlong"))
            test_hands_calm(600000);
        else
            test_hands_ini();
        if (failed)
            fprintf(stderr, "%d checks failed\n", failed);
        else
            printf("ok\n");
        return failed != 0;
    }
    test_parse();
    test_done(wifi);
    if (!wifi) {
        test_no_pictures();
        test_ways_out();
        test_stuck();
        test_lost_half();
        test_calm();
        test_no_half();
        test_bad_presets();
        test_armed();
        test_once();
        test_ui();
    }
    if (failed)
        fprintf(stderr, "%d checks failed\n", failed);
    else
        printf("ok\n");
    return failed != 0;
}
