/* Switches of OMKIT.INI rewritten by core (omk_ini.h).
 *
 * A switch is changed over its old word, "1" or "0" and spaces: the file keeps its length and no other byte changes, so it
 * is rewritten in place (r+b), as the stores' slot files are and for their reason (store.c, docs/platform/om5m2/storage.md):
 * the firmware then writes the data sectors and one sector of the directory. Making, removing or renaming a file changes
 * the folder and the allocation in several writes, and a reset between two of them breaks the volume.
 *
 * A write in place that the power cuts leaves some sectors old, some new, perhaps one damaged. So the new text goes to a
 * journal first, STORE\OMKIT.SAV: one fixed length, made once per card - while the camera runs, never in the last save of
 * a power-off - and then rewritten in place too. A save:
 *   1. OMKIT.INI read: length and CRC-32 as core last knew them, else somebody changed it and it stays.
 *   2. The journal written - the new text, the changed switches' old words, CRCs, "pending" - and read back.
 *   3. OMKIT.INI written in place and read back.
 *   4. The journal's first sector: "done".
 * One that fails is not over: what it left on the card may take effect at the next start (ini_open). The next save settles
 * that first, also when the switches are to be as they were.
 * The start (ini_start, before the file is read) finishes a pending save from step 3: a cut in step 2 left the journal's
 * CRCs wrong and OMKIT.INI untouched, one later left OMKIT.INI as the journal says or part way there. Only a file that a
 * cut save can have left is written: of the journal's length, each byte the old or the new one, or its sector no text at
 * all. Anything else a person put there since, and it stays. */
#include "omk_core.h"
#include "omk_ini.h"
#include "omk_log.h"

#define SAV_NAME "OMKIT.SAV"                /* in STORE_DIR; OMKIT is no module's name (omk_name_core) */
#define SAV_MAGIC 0x4a4b4d4f                /* 'OMKJ' */
#define SAV_VERSION 1
#define SECTOR 512
#define WORD_MAX 5                          /* the longest switch: false */

static struct {
    u32 magic, version, pending, len;       /* len: of OMKIT.INI */
    u32 text_crc, head_crc;                 /* of the new text; of this sector with 0 here */
    u32 count;                              /* switches changed */
    struct {
        u16 at;
        u8 len, old[WORD_MAX];
    } sw[INI_SWITCHES];
    u8 rest[SECTOR - 7 * 4 - 8 * INI_SWITCHES];
} head;
typedef char head_is_a_sector[sizeof(head) == SECTOR ? 1 : -1];

/* text: the new OMKIT.INI, zeros after it, as in the journal; one byte more tells a longer file. part: what a read-back
 * reads */
static u8 text[CFG_MAX + 1], part[SECTOR];
static u32 card_crc;                        /* OMKIT.INI on the card, once a save knows it */
static int crc_known;
/* A save of this run that did not end well, the next one settles it. SAV_MAYBE: in step 2, OMKIT.INI is as it was, but the
 * journal may be whole on the card, and the next start would act on it. INI_MAYBE: in step 3, the journal is whole */
static enum { SETTLED, SAV_MAYBE, INI_MAYBE } open_save;
static int block;

static u32 head_sum(void)
{
    u32 was = head.head_crc, sum;

    head.head_crc = 0;
    sum = crc32_update(0, &head, sizeof(head));
    head.head_crc = was;
    return sum;
}

static int same(const void *a, const void *b, u32 n)
{
    const u8 *p = a, *q = b;

    while (n--)
        if (*p++ != *q++)
            return 0;
    return 1;
}

/* The file holds want[0..n) at its position */
static int reads(void *fp, const void *want, u32 n)
{
    u32 at, k;

    for (at = 0; at < n; at += k) {
        k = n - at < sizeof(part) ? n - at : sizeof(part);
        if (drv_fread(part, 1, k, fp) != k || !same(part, (const u8 *)want + at, k))
            return 0;
    }
    return 1;
}

/* The journal is on the card at its length: a write of it is in place */
static int sav_there(void)
{
    char path[OMK_PATH_MAX];

    return !omk_path(path, STORE_DIR, SAV_NAME) && omk_file_len(path) == sizeof(head) + CFG_MAX;
}

/* The journal of head and text (all: 1) or its first sector alone, and read back. 0, or -1 */
static int sav_write(int all)
{
    char path[OMK_PATH_MAX];
    void *fp;
    u32 w;
    int rc;

    if (omk_path(path, STORE_DIR, SAV_NAME))
        return -1;
    head.head_crc = head_sum();
    core_card_write(1, path);
    if (sav_there())
        fp = drv_fopen(path, "r+b");
    else if (all && !omk_dir(STORE_DIR)) {  /* the first save on this card (ini_save) */
        drv_remove(path);
        fp = drv_fopen(path, "wb");
    } else
        fp = 0;
    if (fp && all)
        open_save = SAV_MAYBE;              /* until the save is through (ini_save) */
    w = fp ? drv_fwrite(&head, 1, sizeof(head), fp) : 0;
    if (w == sizeof(head) && all)
        w += drv_fwrite(text, 1, CFG_MAX, fp);
    rc = fp ? drv_fclose(fp) : -1;
    core_card_write(0, path);
    if (rc || w != sizeof(head) + (all ? CFG_MAX : 0) || !(fp = drv_fopen(path, "r")))
        return -1;
    rc = reads(fp, &head, sizeof(head)) && (!all || reads(fp, text, CFG_MAX));
    return drv_fclose(fp) || !rc ? -1 : 0;
}

/* No save is pending in the journal, whatever a write of it that failed has left: 0, or -1 - not sure */
static int sav_drop(void)
{
    char path[OMK_PATH_MAX];
    u32 n = omk_path(path, STORE_DIR, SAV_NAME) ? 0 : omk_file_len(path);   /* asked once: two answers may differ */

    mem_set(&head, 0, sizeof(head));
    head.magic = SAV_MAGIC;
    head.version = SAV_VERSION;
    if (n == sizeof(head) + CFG_MAX)
        return sav_write(0);
    return n ? 0 : -1;                      /* another length: no start reads it */
}

/* The journal into head and text: 1 - whole, and its save is pending */
static int sav_read(void)
{
    char path[OMK_PATH_MAX];
    void *fp;
    int ok;

    if (omk_path(path, STORE_DIR, SAV_NAME) || !(fp = drv_fopen(path, "r")))
        return 0;
    ok = drv_fread(&head, 1, sizeof(head), fp) == sizeof(head) && head.magic == SAV_MAGIC &&
         head.version == SAV_VERSION && head.head_crc == head_sum() && head.pending && head.len && head.len <= CFG_MAX &&
         head.count <= INI_SWITCHES && drv_fread(text, 1, CFG_MAX, fp) == CFG_MAX &&
         crc32_update(0, text, head.len) == head.text_crc;
    drv_fclose(fp);
    return ok;
}

/* The byte of OMKIT.INI before the journal's save */
static u8 old_byte(u32 at)
{
    u32 i;

    for (i = 0; i < head.count; i++)
        if (at >= head.sw[i].at && at - head.sw[i].at < head.sw[i].len)
            return head.sw[i].old[at - head.sw[i].at];
    return text[at];
}

enum { AS_NEW, AS_CUT, OTHER, NO_READ, STOPS };

/* OMKIT.INI against the journal, once. STOPS: as a cut save leaves it up to a sector the card does not give back */
static int look(const char *path)
{
    void *fp = drv_fopen(path, "r");
    int new = 1, cut = 1, fits, is_text;
    u32 at, i, k = 0;

    if (!fp)
        return NO_READ;
    for (at = 0; at < head.len; at += k) {
        k = head.len - at < SECTOR ? head.len - at : SECTOR;
        if (drv_fread(part, 1, k, fp) != k)
            break;
        for (i = 0, fits = is_text = 1; i < k; i++) {
            new &= part[i] == text[at + i];
            fits &= part[i] == text[at + i] || part[i] == old_byte(at + i);
            is_text &= (part[i] >= ' ' && part[i] < 0xff) || part[i] == '\t' || part[i] == '\r' || part[i] == '\n';
        }
        cut &= fits || !is_text;
    }
    if (at < head.len) {
        drv_fclose(fp);
        return cut && omk_file_len(path) == head.len ? STOPS : OTHER;
    }
    if (drv_fread(part, 1, 1, fp))
        new = cut = 0;                      /* longer */
    if (drv_fclose(fp))
        return NO_READ;
    return new ? AS_NEW : cut ? AS_CUT : OTHER;
}

static int compare(const char *path)
{
    int is = look(path);

    if (is == STOPS && (is = look(path)) == STOPS)   /* twice: no passing failure, that sector was being written */
        is = AS_CUT;
    return is;
}

/* Steps 3 and 4: 0, or -1 - OMKIT.INI is not sure to be the new one, the journal stays pending */
static int finish(const char *path)
{
    void *fp;
    u32 w;
    int rc;

    core_card_write(1, path);
    fp = drv_fopen(path, "r+b");
    w = fp ? drv_fwrite(text, 1, head.len, fp) : 0;
    rc = fp ? drv_fclose(fp) : -1;
    core_card_write(0, path);
    if (rc || w != head.len || compare(path) != AS_NEW)
        return -1;
    head.pending = 0;
    if (sav_write(0))                       /* no harm: the next start finds OMKIT.INI as the journal has it */
        log_printf(OMK_LOG_WARN, "config: the journal %s\\%s not marked done", STORE_DIR, SAV_NAME);
    return 0;
}

void ini_start(void)
{
    char path[OMK_PATH_MAX];

    if (omk_path(path, 0, CFG_NAME) || !sav_read())
        return;
    switch (compare(path)) {
    case AS_CUT:
        if (finish(path))
            log_printf(OMK_LOG_ERROR, "config: a save of OMKIT.INI was cut short and cannot be finished now; the next start "
                       "tries again");
        else
            log_printf(OMK_LOG_WARN, "config: a save of OMKIT.INI was cut short; finished from the journal");
        return;
    case OTHER:
        log_printf(OMK_LOG_WARN, "config: OMKIT.INI changed after a save that was cut short; it stays as it is");
        /* fall through */
    case AS_NEW:
        head.pending = 0;
        sav_write(0);
        return;
    default:                                /* no OMKIT.INI, or it does not read: nothing to say about it now */
        return;
    }
}

int ini_block(void)
{
    u32 n, crc;

    if (block)
        return block;
    (void)cfg_raw(&n, &crc);
    return !n ? INI_NONE : n > CFG_MAX ? INI_LONG : INI_OK;
}

static const char *blocked(int b, const char *why)
{
    block = b;
    return why;
}

/* The word p[0..n) as cfg_bool reads it: 1, 0, or -1 */
static int switch_at(const u8 *p, u32 n)
{
    static const char *const words[] = {"0", "1", "off", "on", "no", "yes", "false", "true"};   /* odd: on */
    char w[WORD_MAX + 1];
    u32 k;

    if (n > WORD_MAX)
        return -1;
    mem_copy(w, p, n);
    while (n && w[n - 1] == ' ')
        n--;
    w[n] = 0;
    for (k = 0; k < sizeof(words) / sizeof(words[0]); k++)
        if (str_ieq(w, words[k]))
            return (int)(k & 1);
    return -1;
}

const char *ini_save(const ini_switch *sw, u32 count, int last)
{
    char path[OMK_PATH_MAX];
    const char *parsed;
    u32 n, start_crc, got, i, k, at, len;
    void *fp;
    int on;

    parsed = cfg_raw(&n, &start_crc);
    if (ini_block())
        return "no save in this run";
    if (omk_path(path, 0, CFG_NAME) || count > INI_SWITCHES)
        return blocked(INI_SWITCH, "too many switches");
    if (!crc_known) {
        card_crc = start_crc;
        crc_known = 1;
    }
    if (open_save == INI_MAYBE) {           /* a try before stopped in step 3: that one first */
        if (!sav_read())
            return "the journal does not read";
        k = (u32)compare(path);
        if (k == NO_READ || (k == AS_CUT && finish(path)))
            return "OMKIT.INI does not take the save";
        if (k == OTHER)
            return blocked(INI_CHANGED, "OMKIT.INI changed since it was read");
        card_crc = head.text_crc;
        open_save = SAV_MAYBE;              /* the card has that save now, the caller does not know: not over yet */
    }
    if (!(fp = drv_fopen(path, "r")))
        return "OMKIT.INI does not open";
    got = drv_fread(text, 1, CFG_MAX + 1, fp);
    if (drv_fclose(fp))
        return "OMKIT.INI does not read";
    if (got != n || crc32_update(0, text, n) != card_crc) {
        if (got < n && omk_file_len(path) == n)
            return "OMKIT.INI does not read whole";
        return blocked(INI_CHANGED, "OMKIT.INI changed since it was read");
    }
    mem_set(&head, 0, sizeof(head));
    for (i = 0; i < count; i++) {
        at = (u32)(sw[i].value - parsed);
        len = str_len(sw[i].value);
        if (sw[i].value < parsed || !len || at >= n || len > n - at || (on = switch_at(text + at, len)) < 0)
            return blocked(INI_SWITCH, "a switch is not where it was");
        if (on == !!sw[i].on)
            continue;
        head.sw[head.count].at = (u16)at;
        head.sw[head.count].len = (u8)len;
        mem_copy(head.sw[head.count++].old, text + at, len);
        text[at] = sw[i].on ? '1' : '0';
        for (k = 1; k < len; k++)
            text[at + k] = ' ';
    }
    if (!head.count) {                      /* the card has these choices already */
        if (open_save && sav_drop())        /* ... but the next start would make others of them */
            return "the journal may have a save that is no longer wanted";
        open_save = SETTLED;
        return 0;
    }
    mem_set(text + n, 0, sizeof(text) - n);
    head.magic = SAV_MAGIC;
    head.version = SAV_VERSION;
    head.pending = 1;
    head.len = n;
    head.text_crc = crc32_update(0, text, n);
    if (last && !sav_there())               /* making a file is no work for the moment the power goes */
        return "no journal STORE\\OMKIT.SAV on the card, and none is made at a power-off";
    if (sav_write(1))
        return "the journal is not written, OMKIT.INI as it was";
    if (finish(path)) {
        open_save = INI_MAYBE;
        return "OMKIT.INI does not take the save; the journal has it";
    }
    card_crc = head.text_crc;
    open_save = SETTLED;
    return 0;
}

int ini_open(void)
{
    return open_save != SETTLED;
}
