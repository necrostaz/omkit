/* The DSP service of core: images of our programs for the image engine (.DSP), the service's start and its power steps
 * (omk_dsp.h). The post and the wait are the driver's (drv_dsp_*). A debug build alone until an effect needs it; the
 * image's check (dsp_image_parse) is plain C, run by the host test as it is. */
#include "omk_types.h"
#include "omk_dsp.h"
#include "omk_drv.h"
#include "omk_core.h"
#include "omk_log.h"
#include "omk_mem.h"

static u32 rd16(const u8 *p)
{
    return p[0] | (u32)p[1] << 8;
}

static u32 rd32(const u8 *p)
{
    return rd16(p) | rd16(p + 2) << 16;
}

/* One area of the local memory: in words, inside its limit */
static int area_ok(u32 at, u32 n, u32 limit)
{
    return !((at | n) & 3) && at <= limit && n <= limit - at;
}

int dsp_image_parse(const u8 *b, u32 len, dsp_image *im)
{
    dsp_img_head *h = &im->h;
    u32 i, k, crc, need, rows;
    static const u8 zero[4];

    if (len < DSP_IMG_HEAD)
        return DSP_IMG_SHORT;
    /* the head field by field: the file's bytes are little-endian whatever the CPU */
    h->magic = rd32(b);
    h->format = rd16(b + 0x04);
    h->head = rd16(b + 0x06);
    h->words = rd32(b + 0x08);
    h->row = rd16(b + 0x0c);
    h->word = rd16(b + 0x0e);
    h->param_bytes = rd16(b + 0x10);
    h->param_local = rd16(b + 0x12);
    h->const_bytes = rd16(b + 0x14);
    h->const_local = rd16(b + 0x16);
    h->result_bytes = rd16(b + 0x18);
    h->result_local = rd16(b + 0x1a);
    h->est_us = rd32(b + 0x1c);
    h->flags = rd32(b + 0x20);
    h->crc = rd32(b + 0x24);
    for (i = 0; i < sizeof(h->name); i++)
        h->name[i] = (char)b[0x28 + i];
    h->lint = rd16(b + 0x38);
    h->deadline_ms = rd16(b + 0x3a);
    h->reserved = rd32(b + 0x3c);
    if (h->magic != DSP_IMG_MAGIC || h->format != DSP_IMG_FORMAT)
        return DSP_IMG_MAGIC_BAD;
    if (h->head != DSP_IMG_HEAD || h->row != DSP_IMG_ROW || h->word != DSP_IMG_WORD || !h->words ||
        h->words > DSP_IMG_WORDS_MAX)
        return DSP_IMG_SHAPE;
    rows = h->words * DSP_IMG_ROW;
    need = DSP_IMG_HEAD + rows + ((h->const_bytes + DSP_IMG_ROW - 1) & ~(DSP_IMG_ROW - 1));
    if (len != need)                        /* the whole file is the image, as the PC tools' parse wants: bytes past it
                                               would be under no CRC */
        return DSP_IMG_SHORT;
    crc = crc32_update(0, b, 0x24);
    crc = crc32_update(crc, zero, 4);
    crc = crc32_update(crc, b + 0x28, need - 0x28);
    if (crc != h->crc)
        return DSP_IMG_CRC;
    for (i = 0; i < h->words; i++)
        for (k = DSP_IMG_WORD; k < DSP_IMG_ROW; k++)
            if (b[DSP_IMG_HEAD + i * DSP_IMG_ROW + k])
                return DSP_IMG_ROW_TAIL;
    if (!area_ok(h->param_local, h->param_bytes, DSP_IMG_WIN_WRITE) ||
        !area_ok(h->const_local, h->const_bytes, DSP_IMG_WIN_WRITE) ||
        !area_ok(h->result_local, h->result_bytes, DSP_IMG_WIN_READ) || h->result_bytes > DSP_IMG_RESULT_MAX)
        return DSP_IMG_LAYOUT;
    /* parameters and constants must not overlap: the setter copies both and no order between them is promised */
    if (h->param_bytes && h->const_bytes && h->param_local < h->const_local + h->const_bytes &&
        h->const_local < h->param_local + h->param_bytes)
        return DSP_IMG_LAYOUT;
    im->rows = b + DSP_IMG_HEAD;
    im->consts = h->const_bytes ? b + DSP_IMG_HEAD + rows : 0;
    im->size = need;
    return DSP_IMG_OK;
}

const char *dsp_image_error(int e)
{
    switch (e) {
    case DSP_IMG_OK: return "ok";
    case DSP_IMG_SHORT: return "not the size its head says";
    case DSP_IMG_MAGIC_BAD: return "not a DSP image of format 1";
    case DSP_IMG_SHAPE: return "head, row or word sizes, or the words, out of range";
    case DSP_IMG_CRC: return "CRC";
    case DSP_IMG_ROW_TAIL: return "a row's tail not zero";
    case DSP_IMG_LAYOUT: return "parameters, constants or result out of the local memory";
    }
    return "?";
}

#ifdef OMK_DEBUG

static int started;                         /* drv_dsp_init answered 0 */
static int owner = -1;                      /* the arena's owner of the images: one, made at start */

int dsp_image_load(const char *path, dsp_image *im, void **block)
{
    void *fp;
    u8 *b;
    u32 size, got;
    char name[sizeof(im->h.name) + 1];
    int e;

    *block = 0;
    fp = drv_fopen(path, "r");
    if (!fp) {
        log_printf(OMK_LOG_WARN, "dsp: %s: not on the card", path);
        return -1;
    }
    /* the size by a seek to the end would be a second request; read up to the limit and see what came */
    if (owner < 0)
        owner = mem_owner("dsp", 0);
    b = owner < 0 ? 0 : mem_alloc_for(owner, DSP_IMG_LOAD_MAX, MEM_LINES);
    if (!b) {
        drv_fclose(fp);
        log_printf(OMK_LOG_WARN, "dsp: %s: no memory", path);
        return -2;
    }
    size = 0;
    while (size < DSP_IMG_LOAD_MAX && (got = drv_fread(b + size, 1, DSP_IMG_LOAD_MAX - size, fp)) != 0)
        size += got;
    if (size == DSP_IMG_LOAD_MAX) {         /* the buffer full: one byte more means a file longer than any image we load */
        u8 more;

        if (drv_fread(&more, 1, 1, fp)) {
            drv_fclose(fp);
            mem_free(b);
            log_printf(OMK_LOG_WARN, "dsp: %s: longer than %u bytes", path, DSP_IMG_LOAD_MAX);
            return -3;
        }
    }
    drv_fclose(fp);
    e = dsp_image_parse(b, size, im);
    if (e) {
        mem_free(b);
        log_printf(OMK_LOG_WARN, "dsp: %s: %s (%u bytes read)", path, dsp_image_error(e), size);
        return -3;
    }
    *block = b;
    /* the name ends in its 16 bytes or before: core's log_printf has no precision (%.16s), so a copy with its end */
    mem_copy(name, im->h.name, sizeof(im->h.name));
    name[sizeof(im->h.name)] = 0;
    log_printf(OMK_LOG_INFO, "dsp: %s: '%s', %u words, parameters %u at %x, constants %u at %x, result %u at %x, "
               "estimate %u us, flags %x", path, name, im->h.words, im->h.param_bytes, im->h.param_local,
               im->h.const_bytes, im->h.const_local, im->h.result_bytes, im->h.result_local, im->h.est_us, im->h.flags);
    return 0;
}

#ifdef OMK_EMU
/* An emulator build alone, never a camera. The emulator runs CPU 0 alone and has no image engine; the card of the case
 * picks the path by the image it holds in OMKIT/DSP (no key of OMKIT.INI):
 * - EMU.DSP: a post as the bench makes it - the table word's change on CPU 1 never runs, so the service goes off after
 *   its 50 ms;
 * - EMUPOST.DSP: the word set from CPU 0 (drv_dsp_emu_set), the post goes into the firmware's ring and no answer comes
 *   within our wait: the request is given up, and a second post is refused while it is pending */
static void emu_probe(void)
{
    static const char *const names[2] = {"EMU.DSP", "EMUPOST.DSP"};
    char path[OMK_PATH_MAX];
    drv_dsp_req q;
    drv_dsp_res o;
    dsp_image im;
    void *blk, *fp = 0;
    int k, rc;

    for (k = 0; k < 2 && !fp; k++)
        if (!omk_path(path, "DSP", names[k]))
            fp = drv_fopen(path, "r");
    if (!fp)
        return;
    drv_fclose(fp);
    if (dsp_image_load(path, &im, &blk))
        return;
    mem_set(&q, 0, sizeof(q));
    mem_set(&o, 0, sizeof(o));
    q.prog = (u32)(uptr)im.rows;
    q.cst = (u32)(uptr)im.consts;
    q.cst_bytes = im.h.const_bytes;
    q.cst_local = im.h.const_local;
    q.res_local = im.h.result_local;
    q.res_words = im.h.result_bytes >> 2;
    q.wait_ms = 20;                         /* no engine to wait for; the emulator ends its session soon after a doorbell
                                               of CPU 1 (at the end of its step), and the log must be on the card by then */
    if (k == 2) {
        rc = drv_dsp_emu_set();
        log_printf(OMK_LOG_INFO, "dsp: emu: the table word from CPU 0: %d", rc);
    }
    rc = drv_dsp_run(&q, &o);
    log_printf(OMK_LOG_INFO, "dsp: emu: post: code %d, outcome %u, result %x, setter %u, request %u, waited %u us", rc,
               o.outcome, o.result, o.rejected, o.seq, o.waited_us);
    if (rc == 0 && o.outcome == DRV_DSP_GIVEN_UP) {
        rc = drv_dsp_run(&q, &o);           /* refused: the first one has no answer yet; its image stays */
        log_printf(OMK_LOG_INFO, "dsp: emu: a second post: code %d", rc);
        return;
    }
    mem_free(blk);
}
#endif

void dsp_start(void)
{
    int rc;

    if (!cfg_bool("core", "dsp_service", 1)) {
        log_printf(OMK_LOG_INFO, "dsp: the service off ([core] dsp_service)");
        return;
    }
    rc = drv_dsp_init();
    started = !rc;
    if (rc)
        log_printf(OMK_LOG_WARN, "dsp: the service did not start (%d)", rc);
#ifdef OMK_EMU
    else
        emu_probe();
#endif
}

int dsp_ready(void)
{
    return started;
}

void dsp_power(u32 state)
{
    (void)state;
    if (started)
        drv_dsp_restore();                  /* the stock setter back unless a request is pending; again at the next post */
}

#endif
