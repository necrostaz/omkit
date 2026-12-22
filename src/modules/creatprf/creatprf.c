/* CREATPRF: creative picture profiles - colour and monochrome profiles of the camera, chosen in the picture mode screen,
 * edited there with the native editor and applied to shooting by core (API 6).
 * The stored picture mode stays a stock one; this module remembers the chosen profile in its store and brings it back at
 * the next power-on. Choice, editing, shooting, live view and own pictures (41, read from the module file on demand: drawn
 * by tools/mkicons_creatprf.py, committed in resources/modules/creatprf/icons). Import over USB: the driver (import.c).
 * Custom modes come later.
 *
 *   [modules]
 *   CREATPRF = on
 *   [CREATPRF]
 *   mono_filters = original     ; or alternative: the softer RED, MAGENTA, BLUE, CYAN at levels 2 and 3 (any case;
 *                               ; another value - a warning and original)
 *   pictures = boot             ; or later: the profiles' icons and labels set during module_init (as before), or only
 *                               ; the active profile's there and the rest from the core loop after ready, one profile a
 *                               ; pass, from a copy in memory (any other value - a warning and boot)
 *
 * The alternative matrices are computed from the camera's own ones (filters.c, read through core: API 18).
 */
#include "omk_api.h"
#include "filters.h"
#include "packbits.h"

#define KEY_ACTIVE 1                        /* the active profile, OMK_PROF_* */
#define RES_PICTURE 1                       /* id = OMK_PIC_*: u16 w, u16 h, 4-bit meaning values */
#define ICON_MAX (4 + 64 * 60)              /* the largest picture: 80 x 60 icons, up to 128 x 39 labels */
#define PAIRS 3                             /* kinds with a plain and an edited variant: menu label, panel, shooting screen */

static u8 icon[ICON_MAX];                   /* a picture as read */
static u8 pixels[ICON_MAX];                 /* a packed one's pixels (packbits.h) */

static const omk_api *api;
static omk_mod *self;
static omk_store *store;
static u32 active;

static const char *kind(u32 prof)
{
    return prof == OMK_PROF_NONE ? "stock mode" : OMK_PROF_IS_MONO(prof) ? "monochrome profile" : "colour profile";
}

static void remember(u32 prof)
{
    active = prof;
    if (store)
        api->store_set(store, KEY_ACTIVE, &active, sizeof(active), OMK_STORE_PERSIST);
}

/* The user picked a profile in the picture mode screen or left it (core task) */
static void on_choice(u32 prof, void *ctx)
{
    (void)ctx;
    remember(prof);
    api->log(self, OMK_LOG_INFO, "%s %u chosen", kind(prof), OMK_PROF_NUM(prof));
}

/* One picture from the module file on the card to core. 1 set, 0 no resource for it, -1 refused */
#define LATER (-9)                          /* load_picture: a screen of the camera is up - the step again later */
static u32 pic_waits;

/* pictures = later: the module file's pictures copied in module_init, while core has the on-demand data in memory, so
 * that the core loop's steps read nothing from the card (each res_read after module_init opens the module file). One
 * block: the list of pictures, then their bytes as in the file (packed, about 23 KB); freed once all are set */
typedef struct {
    u32 pic, off, size;
} pic_ref;
static pic_ref *refs;
static u8 *copy;
static u32 nrefs;

static const u8 *copied(u32 pic, u32 *size)
{
    u32 i;

    for (i = 0; i < nrefs; i++)
        if (refs[i].pic == pic) {
            *size = refs[i].size;
            return copy + refs[i].off;
        }
    return 0;
}

static int load_picture(u32 pic)
{
    const u8 *px, *src;
    u32 w, h, size, rw, rh;
    int rc;

    if (api->prof_picture_size(pic, &w, &h))
        return 0;
    src = copied(pic, &size);
    if (!src) {
        api->res(self, RES_PICTURE, pic, &size);
        if (!size)
            return 0;
        if (size < 4 || size > ICON_MAX || api->res_read(self, RES_PICTURE, pic, 0, icon, size) != size)
            return -1;
        src = icon;
    }
    if (size < 4)
        return -1;
    rw = src[0] | src[1] << 8;
    rh = src[2] | src[3] << 8;
    px = src + 4;
    if (rw & PB_PACKED) {                   /* tools/packpics.py: the runs give the pixel bytes */
        rw &= ~PB_PACKED;
        if (rw > w || rh != h || (rw + 1) / 2 * rh > ICON_MAX || pb_unpack(src + 4, size - 4, pixels, (rw + 1) / 2 * rh)) {
            api->log(self, OMK_LOG_WARN, "picture %x: packed data damaged", pic);
            return -1;
        }
        size = 4 + (rw + 1) / 2 * rh;
        px = pixels;
    }
    if (size != 4 + (rw + 1) / 2 * rh || rh != h || rw > w) {
        api->log(self, OMK_LOG_WARN, "picture %x: %u x %u in the file, the camera takes %u x %u", pic, rw, rh, w, h);
        return -1;
    }
    rc = api->prof_picture(self, pic, rw, rh, px);
    if (rc == -4)
        return LATER;
    if (rc)
        api->log(self, OMK_LOG_WARN, "picture %x refused, code %d", pic, rc);
    return rc ? -1 : 1;
}


/* A debug build's line: a matrix given to the camera */
#define log_matrix(filter, level, m) \
    OMK_LOG_D(api, self, "monochrome filter %u level %u: %d %d %d / %d %d %d / %d %d %d", (u32)(filter), (u32)(level), \
              (m)[0], (m)[1], (m)[2], (m)[3], (m)[4], (m)[5], (m)[6], (m)[7], (m)[8])

/* a and b the same word, without case */
static int same_word(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return !*a && !*b;
}

/* Icons and labels of every profile: what the module file has. Step n < colors + monos: profile n's pictures; step
 * colors + monos: the editor's own; then the count is logged. During module_init the on-demand data is in memory (core);
 * pictures = later sets the active profile's step there and the rest from the core loop, one step a pass, from the
 * copy (above) */
#define STEP_PICS (OMK_EDITOR_PICTURES > 2 + PAIRS ? OMK_EDITOR_PICTURES : 2 + PAIRS)
#define NO_STEP 0xffffffff
static u32 pic_colors, pic_monos, pic_step, pic_first = NO_STEP, pic_set, pic_missing, pic_failed, pic_t0, pic_ms;

static void count(int r)
{
    pic_set += r > 0;
    pic_missing += r == 0;
    pic_failed += r < 0;
}

/* The pictures of step n, into ids; how many */
static u32 step_pics(u32 n, u32 *ids)
{
    u32 v, prof;

    if (n < pic_colors + pic_monos) {
        prof = n < pic_colors ? OMK_PROF_COLOR(n + 1) : OMK_PROF_MONO(n - pic_colors + 1);
        /* the plain pictures only: an "edited" variant not set shows the plain one (core); the camera has no "*" */
        for (v = 0; v < 2 + PAIRS; v++)
            ids[v] = v < 2 ? OMK_PIC_MODE(prof, v) : v == 2 ? OMK_PIC_LABEL(prof, 0) : v == 3 ? OMK_PIC_PANEL(prof, 0) :
                     OMK_PIC_SHOOT(prof, 0);
        return 2 + PAIRS;
    }
    for (v = 0; v < OMK_EDITOR_PICTURES; v++)   /* the editor's own pictures (the camera has the rest) */
        ids[v] = OMK_PIC_EDITOR(v);
    return OMK_EDITOR_PICTURES;
}

/* One step's pictures. 0 done, LATER - a screen of the camera is up: the whole step again later */
static int step_run(u32 n)
{
    u32 ids[STEP_PICS], k = step_pics(n, ids), v, t0 = api->ms(), set = pic_set, missing = pic_missing, failed = pic_failed;
    int r = 0;

    for (v = 0; v < k && r != LATER; v++)
        count(r = load_picture(ids[v]));
    pic_ms += api->ms() - t0;
    if (r != LATER)
        return 0;
    pic_set = set;
    pic_missing = missing;
    pic_failed = failed;
    if (!pic_waits++)
        api->log(self, OMK_LOG_INFO, "pictures wait while a screen of the camera is up (profile step %u)", n);
    return LATER;
}

static void copy_free(void)
{
    if (refs)
        api->free(self, refs);
    refs = 0;
    copy = 0;
    nrefs = 0;
}

/* 1 - more steps to come */
static int pictures_step(void)
{
    if (pic_step == pic_first)              /* set in module_init */
        pic_step++;
    if (pic_step <= pic_colors + pic_monos) {
        if (step_run(pic_step) == LATER)
            return 1;
        pic_step++;
        if (pic_step == pic_first)
            pic_step++;
        if (pic_step <= pic_colors + pic_monos)
            return 1;
    }
    copy_free();
    if (pic_failed)
        api->log(self, OMK_LOG_WARN, "%u pictures set, %u not in the module file, %u failed", pic_set, pic_missing, pic_failed);
    else
        OMK_LOG_D(api, self, "%u pictures set, %u not in the module file, %u failed", pic_set, pic_missing, pic_failed);
    OMK_LOG_D(api, self, "pictures: %u ms of work, the last %u ms after the first, %u waits", pic_ms, api->ms() - pic_t0,
              pic_waits);
    return 0;
}

static void pictures_start(u32 colors, u32 monos)
{
    pic_colors = colors;
    pic_monos = monos;
    pic_step = pic_set = pic_missing = pic_failed = pic_ms = pic_waits = 0;
    pic_first = NO_STEP;
    pic_t0 = api->ms();
}

/* pictures = later: every picture's bytes into one block, while module_init runs (no card read). 0 - not copied: the
 * steps read the module file then, as before */
static int copy_pictures(void)
{
    u32 ids[STEP_PICS], n, k, v, size, total = 0, num = 0, w, h;
    u8 *block;

    for (n = 0; n <= pic_colors + pic_monos; n++)
        for (k = step_pics(n, ids), v = 0; v < k; v++) {
            if (api->prof_picture_size(ids[v], &w, &h))
                continue;
            api->res(self, RES_PICTURE, ids[v], &size);
            if (size >= 4 && size <= ICON_MAX) {
                total += size;
                num++;
            }
        }
    if (!num)
        return 0;
    block = api->alloc(self, num * sizeof(pic_ref) + total);
    if (!block) {
        api->log(self, OMK_LOG_INFO, "pictures: no memory for a copy of %u bytes, read from the module file", total);
        return 0;
    }
    refs = (pic_ref *)block;
    copy = block + num * sizeof(pic_ref);
    total = 0;
    for (n = 0; n <= pic_colors + pic_monos; n++)
        for (k = step_pics(n, ids), v = 0; v < k && nrefs < num; v++) {
            if (api->prof_picture_size(ids[v], &w, &h))
                continue;
            api->res(self, RES_PICTURE, ids[v], &size);
            if (size < 4 || size > ICON_MAX || api->res_read(self, RES_PICTURE, ids[v], 0, copy + total, size) != size)
                continue;                   /* load_picture reads it from the file then, and says why it fails */
            refs[nrefs].pic = ids[v];
            refs[nrefs].off = total;
            refs[nrefs].size = size;
            nrefs++;
            total += size;
        }
    OMK_LOG_D(api, self, "pictures: %u copied, %u bytes", nrefs, total);
    return 1;
}

/* The core loop (pictures = later): one step a pass, not while the camera writes a picture or is in a half-press */
static void pictures_tick(void *ctx)
{
    (void)ctx;
    if (api->card_busy())
        return;
    if (!pictures_step())
        api->every(self, 0, 0, 0);
}

/* pictures = boot unless the INI says later */
static int pictures_later(void)
{
    const char *opt = api->cfg_str(self, "pictures", "boot");

    if (same_word(opt, "later"))
        return 1;
    if (!same_word(opt, "boot"))
        api->log(self, OMK_LOG_WARN, "pictures = %s: not boot or later - boot", opt);
    return 0;
}

/* The step of the active profile, or NO_STEP */
static u32 active_step(void)
{
    if (active == OMK_PROF_NONE)
        return NO_STEP;
    return OMK_PROF_IS_MONO(active) ? pic_colors + OMK_PROF_NUM(active) - 1 : OMK_PROF_NUM(active) - 1;
}

/* mono_filters = alternative: levels 2 and 3 of RED, MAGENTA, BLUE, CYAN replaced by softer ones computed from the camera's
 * own levels 1 and 2 (filters.c). A filter whose matrices cannot be read keeps the camera's own */
static void mono_filters(void)
{
    static const u8 filters[4] = {3, 6, 7, 8};   /* RED, MAGENTA, BLUE, CYAN */
    const char *opt = api->cfg_str(self, "mono_filters", "original");
    s16 own1[9], own2[9], alt2[9];
    u32 f, set = 0;
    int rc;

    if (!same_word(opt, "alternative")) {
        if (same_word(opt, "original"))
            OMK_LOG_D(api, self, "monochrome filters: the camera's own (mono_filters = %s)", opt);
        else
            api->log(self, OMK_LOG_WARN, "mono_filters = %s: not original or alternative - original", opt);
        return;
    }
    for (f = 0; f < sizeof(filters); f++) {
        if (api->prof_mono_matrix_get(filters[f], 1, own1) || api->prof_mono_matrix_get(filters[f], 2, own2)) {
            api->log(self, OMK_LOG_WARN, "monochrome filter %u: the camera's matrices not readable, its own kept", filters[f]);
            continue;
        }
        alt_level2(own1, own2, alt2);
        rc = api->prof_mono_matrix(self, filters[f], 2, alt2);
        if (!rc) {
            set++;
            log_matrix(filters[f], 2, alt2);
            rc = api->prof_mono_matrix(self, filters[f], 3, own2);   /* level 3 = the camera's level 2 */
            if (!rc) {
                set++;
                log_matrix(filters[f], 3, own2);
            }
        }
        if (rc)
            api->log(self, OMK_LOG_WARN, "monochrome filter %u: refused, code %d", filters[f], rc);
    }
    api->log(self, OMK_LOG_INFO, "monochrome filters: alternative, %u of 8 matrices set", set);
}

int module_init(const omk_api *a, omk_mod *m)
{
    u32 colors = 0, monos = 0;
    int rc;

    if (a->version < OMK_API_VERSION || a->size < sizeof(*a))
        return 1;
    api = a;
    self = m;
    OMK_MODULE_KIND(api, self);
    if (!api->prof_count(&colors, &monos)) {
        api->log(self, OMK_LOG_WARN, "this camera has no picture profiles support, nothing to do");
        return 2;
    }
    OMK_LOG_D(api, self, "%u colour and %u monochrome profiles, opening the store", colors, monos);
    store = api->store_open(self, 32);
    if (store)
        api->store_get(store, KEY_ACTIVE, &active, sizeof(active));
    OMK_LOG_D(api, self, "store %s, saved profile %x, enabling the profiles service", store ? "open" : "missing", active);
    rc = api->prof_enable(self, on_choice, 0);
    if (rc) {
        api->log(self, OMK_LOG_ERROR, "picture profiles not available, code %d", rc);
        return 3;
    }
    /* A picture taken with a profile must have it: what a still needs first - the monochrome filters and the profile
     * in force - then the pictures, which are the menus' alone (256-710 ms on a camera log, where a still at 2.26 s
     * came while they were set and the profile was restored only at 2.79 s) */
    mono_filters();
    if (active != OMK_PROF_NONE) {
        rc = api->prof_set(self, active);
        if (rc) {                           /* the picture mode was changed without OMKit: the profile is off */
            api->log(self, OMK_LOG_INFO, "%s %u not restored, code %d", kind(active), OMK_PROF_NUM(active), rc);
            remember(OMK_PROF_NONE);
        } else {
            api->log(self, OMK_LOG_INFO, "%s %u restored", kind(active), OMK_PROF_NUM(active));
        }
    } else if (api->prof_get() != OMK_PROF_NONE) {
        /* core set the last run's from its own store, and ours has none (removed from the card, or the power went between
         * the two writes): ours counts, or that profile would come back at every start */
        api->log(self, OMK_LOG_INFO, "no saved profile, %s %u of core's start is off", kind(api->prof_get()),
                 OMK_PROF_NUM(api->prof_get()));
        api->prof_set(self, OMK_PROF_NONE);
    }
    pictures_start(colors, monos);
    if (pictures_later()) {
        /* the active profile's pictures now (the shooting screen shows its sign), the rest after ready from a copy */
        u32 first = active_step();

        copy_pictures();
        if (first != NO_STEP && step_run(first) != LATER)
            pic_first = first;
        if (!api->every(self, 250, pictures_tick, 0)) {
            OMK_LOG_D(api, self, "profiles service enabled, the other pictures from the core loop after ready");
            return 0;
        }
        copy_free();                        /* no core loop calls: all of them now, as with boot */
        api->log(self, OMK_LOG_WARN, "pictures = later: no periodic call, the pictures now");
    }
    OMK_LOG_D(api, self, "profiles service enabled, setting the pictures");
    while (pictures_step())
        if (pic_waits) {                    /* a screen is up: the rest from the core loop */
            api->every(self, 250, pictures_tick, 0);
            break;
        }
    return 0;
}
