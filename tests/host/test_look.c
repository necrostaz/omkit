/* Host test of core's film look service (src/core/look.c, compiled into this program): what the owner of the look hears in
 * one core loop - the look's on and off, the entry, the editors' events - for the driver's state the test sets. An edit
 * goes only while the look is active; a favourite's event always, since the driver has changed its state with it. The rest
 * of look.c is not linked (its sections are dropped). Run by tests/host/run.sh */
#include <stdio.h>
#include <string.h>
#include "look.c"

static int failed;

#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);             \
            failed++;                                                           \
        }                                                                       \
    } while (0)

/* The driver as the test sets it: its state, the editors' ring, how soon a favourite waits to be loaded */
static drv_look_info state;
static u32 ring[8], nring, due;

void drv_look_stats(drv_look_info *st)
{
    *st = state;
}

u32 drv_look_edit_take(u32 *ev, u32 max, u32 *lost)
{
    u32 i, n = nring < max ? nring : max;

    *lost = 0;
    for (i = 0; i < n; i++)
        ev[i] = ring[i];
    nring = 0;
    return n;
}

void drv_look_settle(void)
{
}

u32 drv_look_due_ms(void)
{
    return due;
}

int prof_keeps(void)                        /* the hooks' upkeep is the profiles' service's */
{
    return 1;
}

void drv_edp_service(void)
{
}

int drv_prof_service(void)
{
    return 0;
}

#ifdef OMK_DEBUG
void drv_prof_stats(drv_prof_info *st)
{
    memset(st, 0, sizeof(*st));
}

u32 drv_exif_count(void)
{
    return 0;
}

u32 drv_look_trace(u32 *from, u32 *lost, u32 *t, u32 *w, u32 max)
{
    (void)from, (void)t, (void)w, (void)max;
    *lost = 0;
    return 0;
}
#endif

#undef log_printf                           /* a release build's macro (omk_log.h) */
void log_printf(int level, const char *fmt, ...)
{
    (void)level, (void)fmt;
}

/* What the owner heard */
static u32 heard[8][2], nheard;

static void on_look(u32 event, u32 arg, void *ctx)
{
    (void)ctx;
    if (nheard < 8) {
        heard[nheard][0] = event;
        heard[nheard][1] = arg;
    }
    nheard++;
}

static void loop(void)
{
    nheard = 0;
    look_service(0);
}

int main(void)
{
    static omk_mod mod;
    const u32 tone = OMK_EDIT_EVENT(OMK_EDIT_TONE, 1, 3), leave = OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_LEAVE, 0),
              chosen = OMK_EDIT_EVENT(OMK_EDIT_FAV, OMK_FAV_CHOSEN, 2);

    mod.state = MOD_RUNNING;
    owner = &mod;
    owner_fn = on_look;
    /* the look on: every event, in order */
    state.active = state.ui_on = 1;
    state.count = 3;
    ring[0] = tone, ring[1] = chosen, nring = 2;
    loop();
    CHECK(nheard == 2 && heard[0][0] == OMK_LOOK_EDIT && heard[0][1] == tone && heard[1][1] == chosen);
    /* the cursor leaves the favourites row and the look goes off before the core's next loop: "off", then the leaving -
       the module must know that the working set is the state; an edit of the look gone is dropped */
    state.active = state.ui_on = 0;
    state.seq++;
    ring[0] = leave, ring[1] = tone, nring = 2;
    loop();
    CHECK(nheard == 2 && heard[0][0] == OMK_LOOK_OFF && heard[1][0] == OMK_LOOK_EDIT && heard[1][1] == leave);
    /* the look off since long (power-on with a slot stored, the cursor not on its row): the leaving all the same */
    ring[0] = leave, nring = 1;
    loop();
    CHECK(nheard == 1 && heard[0][0] == OMK_LOOK_EDIT && heard[0][1] == leave);
    /* a module that is not running hears nothing */
    mod.state = MOD_LOADING;
    ring[0] = leave, nring = 1;
    loop();
    CHECK(nheard == 0);
    /* the loop's next wait: no longer than a favourite waits */
    CHECK(look_tick(250) == 250);
    due = 120;
    CHECK(look_tick(250) == 120 && look_tick(50) == 50);
    if (failed)
        return 1;
    printf("ok\n");
    return 0;
}
