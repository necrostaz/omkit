/* The DSP service of core: images of our programs for the image engine (.DSP), the service's start and its power steps
 * (omk_dsp.h). The post and the wait are the driver's (drv_dsp_*). Both builds: the lens effects of the optics layer
 * (core/lens.c) post their programs through it; the probes of the engine and the bench over USB are a debug build's.
 * The image's check (dsp_image_parse) is plain C, run by the host test as it is. */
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

static int started;                         /* drv_dsp_init answered 0 */
static int owner = -1;                      /* the arena's owner of the images and the blocks: one, made at start */

/* A block for the engine: 64-aligned at both ends (MEM_LINES), uncached, in a region the engine may use. spare: 1 - spare
 * memory first (MEM_SPARE), 2 - spare memory alone (the debug bench's dsp_spare: the block is not kept elsewhere) */
static void *engine_block_in(u32 size, int spare)
{
    void *p;

    if (owner < 0)
        owner = mem_owner("dsp", 0);
    p = owner < 0 ? 0 : mem_alloc_for(owner, size, MEM_LINES | MEM_ENGINE | (spare ? MEM_SPARE : 0));
    if (p && spare == 2 && mem_spare_block(p) <= 0) {
        mem_free(p);                        /* (never touched: no line of it in a cache) */
        p = 0;
    }
    return p;
}

static void *engine_block(u32 size)
{
    return engine_block_in(size, 0);
}

void *dsp_block(u32 size)
{
    return engine_block(size);
}

void *dsp_block_spare(u32 size)
{
    return engine_block_in(size, 1);
}

/* The block a program's image needs by its head h (got bytes of it read): DSP_IMG_LOAD_MAX, or the size the head gives
 * when that is larger, up to DSP_IMG_PROBE_MAX (the lens's programs on the mosaic are longer than 64 KB) */
static u32 image_max(const dsp_img_head *h, u32 got)
{
    u32 need;

    if (got != sizeof(*h) || h->magic != DSP_IMG_MAGIC || h->row != DSP_IMG_ROW || h->words > DSP_IMG_WORDS_MAX)
        return DSP_IMG_LOAD_MAX;            /* the parse below says what is wrong with it */
    need = DSP_IMG_HEAD + h->words * DSP_IMG_ROW + ((h->const_bytes + DSP_IMG_ROW - 1u) & ~(DSP_IMG_ROW - 1u));
    return need > DSP_IMG_LOAD_MAX && need <= DSP_IMG_PROBE_MAX ? need : DSP_IMG_LOAD_MAX;
}

/* An image read into a block of max bytes, or (max 0) of the size its head gives (image_max: the head is read once, into
 * a copy on the stack, then into the block with the rest). quiet: its line at the debug build's info level alone
 * (log_diag) */
static int image_load_max(const char *path, dsp_image *im, void **block, int spare, u32 max, int quiet)
{
    void *fp;
    u8 *b;
    u32 size, got;
    char name[sizeof(im->h.name) + 1];
    dsp_img_head h;
    int e;

    *block = 0;
    fp = drv_fopen(path, "r");
    if (!fp) {
        log_printf(OMK_LOG_WARN, "dsp: %s: not on the card", path);
        return -1;
    }
    size = 0;
    if (!max) {
        size = drv_fread(&h, 1, sizeof(h), fp);
        max = image_max(&h, size);
    }
    /* the size by a seek to the end would be a second request; read up to the limit and see what came */
    b = engine_block_in(max, spare);
    if (!b) {
        drv_fclose(fp);
        log_printf(OMK_LOG_WARN, "dsp: %s: no memory", path);
        return -2;
    }
    if (size)
        mem_copy(b, &h, size);
    while (size < max && (got = drv_fread(b + size, 1, max - size, fp)) != 0)
        size += got;
    if (size == max) {         /* the buffer full: one byte more means a file longer than any image we load */
        u8 more;

        if (drv_fread(&more, 1, 1, fp)) {
            drv_fclose(fp);
            mem_free(b);
            log_printf(OMK_LOG_WARN, "dsp: %s: longer than %u bytes", path, max);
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
    if (quiet)
        log_diag("dsp: %s: '%s', %u words, parameters %u at %x, constants %u at %x, result %u at %x, estimate %u us, "
                 "flags %x", path, name, im->h.words, im->h.param_bytes, im->h.param_local, im->h.const_bytes,
                 im->h.const_local, im->h.result_bytes, im->h.result_local, im->h.est_us, im->h.flags);
    else
        log_printf(OMK_LOG_INFO, "dsp: %s: '%s', %u words, parameters %u at %x, constants %u at %x, result %u at %x, "
                   "estimate %u us, flags %x", path, name, im->h.words, im->h.param_bytes, im->h.param_local,
                   im->h.const_bytes, im->h.const_local, im->h.result_bytes, im->h.result_local, im->h.est_us,
                   im->h.flags);
    return 0;
}

static int image_load(const char *path, dsp_image *im, void **block, int spare)
{
    return image_load_max(path, im, block, spare, DSP_IMG_LOAD_MAX, 0);
}

int dsp_image_load(const char *path, dsp_image *im, void **block)
{
    return image_load(path, im, block, 0);
}

/* ---- the programs kept for good (the phase `raw`, fxphase.c; a debug build's optics probe) ---- */

int dsp_prog_load(const char *name, u32 par_bytes, u32 res_bytes, u32 copy_bytes, dsp_prog_blocks *p)
{
    char path[OMK_PATH_MAX];
    dsp_image im;
    void *img;
    u8 *par, *cp = 0;
    int rc;

    mem_set(p, 0, sizeof(*p));
    if (!started) {
        log_printf(OMK_LOG_WARN, "dsp: %s: the service not started: not loaded", name);
        return -2;
    }
    if (omk_path(path, "DSP", name))
        return -1;
    rc = image_load_max(path, &im, &img, 0, 0, 1);
    if (rc)
        return rc;
    if (im.h.param_bytes != par_bytes || im.h.result_bytes < res_bytes) {
        mem_free(img);
        log_printf(OMK_LOG_WARN, "dsp: %s: parameters %u bytes and result %u, wanted %u and %u: not loaded", name,
                   im.h.param_bytes, im.h.result_bytes, par_bytes, res_bytes);
        return -8;
    }
    par = engine_block(par_bytes);
    if (copy_bytes)
        cp = engine_block(copy_bytes);
    if (!par || (copy_bytes && !cp)) {
        mem_free(img);
        mem_free(par);
        mem_free(cp);
        log_printf(OMK_LOG_WARN, "dsp: %s: no memory for the parameters and a copy of %u bytes: not loaded", name,
                   copy_bytes);
        return -10;
    }
    p->prog = (u32)(uptr)im.rows;
    p->cst = (u32)(uptr)im.consts;
    p->cst_bytes = im.h.const_bytes;
    p->cst_local = im.h.const_local;
    p->par = (u32)(uptr)par;
    p->par_local = im.h.param_local;
    p->res_local = im.h.result_local;
    p->copy = (u32)(uptr)cp;
    log_diag("dsp: %s kept: program %08x, parameters %08x, copy %08x (%u bytes)", name, p->prog, p->par, p->copy,
             copy_bytes);
    return 0;
}

#ifdef OMK_DEBUG

/* ---- the debug bench ---- */

static void *held_img, *held_par, *held_buf;    /* the last posted probe's blocks: the engine's, then the computer's */

u8 dsp_pattern(u32 i, u32 seed)
{
    return (u8)((i & 0xff) ^ ((i >> 8) * 0x9d & 0xff) ^ (seed * 0x5b & 0xff));
}

static void wr32(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

int dsp_relocate(u8 *par, u32 len, u32 reloc, u32 base)
{
    u32 i;

    if (len & 3)
        return -1;
    for (i = 0; i < 32; i++)                /* all words checked first: a refusal changes nothing */
        if (reloc >> i & 1 && 4 * i >= len)
            return -1;
    for (i = 0; i < 32; i++)
        if (reloc >> i & 1)
            wr32(par + 4 * i, rd32(par + 4 * i) + base);
    return 0;
}

/* Byte by byte: the pattern is defined by the byte's place, whatever the CPU's order of bytes in a word. The arena is
 * uncached: the bytes are in RAM, where the engine reads them, before the post */
static void bench_fill(u8 *p, u32 n, u32 fill, u32 seed)
{
    volatile u8 *v = p;
    u32 i;

    for (i = 0; i < n; i++)
        v[i] = fill == DSP_FILL_PATTERN ? dsp_pattern(i, seed) : (u8)seed;
}

/* The last probe's blocks freed, unless its request still has no answer: the engine may still read or write them */
static int bench_release(void)
{
    if (!held_img && !held_par && !held_buf)
        return 0;
    if (drv_dsp_pending())
        return -1;
    mem_free(held_img);
    mem_free(held_par);
    mem_free(held_buf);
    held_img = held_par = held_buf = 0;
    return 0;
}

static int bench_refuse(const dsp_bench_req *b, int code, const char *why)
{
    log_printf(OMK_LOG_WARN, "dsp: probe %u: %s: nothing posted", b->probe, why);
    return code;
}

/* [debug] dsp_spare = on: the bench's image, parameters and buffer in spare memory alone - the engine's first programs
 * and data there (probe M4) */
static int bench_spare(void)
{
    return cfg_bool("debug", "dsp_spare", 0) ? 2 : 0;
}

int dsp_bench(const dsp_bench_req *b, drv_dsp_res *o, dsp_bench_out *x)
{
    drv_dsp_req q;
    dsp_image im;
    void *img = 0;
    u8 *par = 0, *buf = 0;
    int rc, spare = bench_spare();

    mem_set(o, 0, sizeof(*o));
    mem_set(x, 0, sizeof(*x));
    if (bench_release())
        return bench_refuse(b, -7, "the last request has no answer yet (its blocks stay)");
    if (b->buf_bytes > DSP_BUF_MAX || b->buf_bytes % DSP_BUF_ALIGN || b->fill > DSP_FILL_PATTERN || b->seed > 255 ||
        (b->reloc && !b->buf_bytes) || (!b->path && b->buf_bytes))
        return bench_refuse(b, -9, "the buffer asked for is not one the bench gives");
    if (b->par_len > DSP_PAR_MAX || (b->par_len && !b->par) || (!b->path && b->par_len))
        return bench_refuse(b, -8, "parameters the bench does not take");
    mem_set(&q, 0, sizeof(q));
    q.slot = b->slot;
    q.wait_ms = b->wait_ms;
    q.reset = b->reset ? 1 : 0;
    if (b->path) {
        rc = image_load(b->path, &im, &img, spare);
        if (rc)
            return spare && rc == -2 ? bench_refuse(b, -10, "no room in spare memory ([debug] dsp_spare)") : rc;
        if (im.h.param_bytes != b->par_len) {
            mem_free(img);
            log_printf(OMK_LOG_WARN, "dsp: probe %u: %u bytes of parameters given, the image takes %u: nothing posted",
                       b->probe, b->par_len, im.h.param_bytes);
            return -8;
        }
        if (b->buf_bytes) {
            buf = engine_block_in(b->buf_bytes, spare);
            if (!buf) {
                mem_free(img);
                return bench_refuse(b, -10, "no memory for the buffer");
            }
            bench_fill(buf, b->buf_bytes, b->fill, b->seed);
        }
        if (b->par_len) {
            par = engine_block_in(b->par_len, spare);
            if (par) {
                mem_copy(par, b->par, b->par_len);
                if (dsp_relocate(par, b->par_len, b->reloc, (u32)(uptr)buf)) {
                    mem_free(img);
                    mem_free(par);
                    mem_free(buf);
                    return bench_refuse(b, -8, "a relocated word past the parameters");
                }
            } else {
                mem_free(img);
                mem_free(buf);
                return bench_refuse(b, -10, "no memory for the parameters");
            }
        }
        q.prog = (u32)(uptr)im.rows;
        q.par = (u32)(uptr)par;
        q.par_bytes = b->par_len;
        q.par_local = im.h.param_local;
        q.cst = (u32)(uptr)im.consts;
        q.cst_bytes = im.h.const_bytes;
        q.cst_local = im.h.const_local;
        q.res_local = im.h.result_local;
        q.res_words = im.h.result_bytes >> 2;
    }
    if (buf || par)
        log_printf(OMK_LOG_INFO, "dsp: probe %u: buffer %08x, %u bytes, %s %u; parameters %u bytes at %08x, the first "
                   "words %08x %08x", b->probe, (u32)(uptr)buf, b->buf_bytes, b->fill == DSP_FILL_PATTERN ? "pattern" :
                   "byte", b->seed, b->par_len, (u32)(uptr)par, b->par_len >= 4 ? rd32(par) : 0,
                   b->par_len >= 8 ? rd32(par + 4) : 0);
    log_printf(OMK_LOG_INFO, "dsp: probe %u: posting %s on slot %u, waiting %u ms%s", b->probe,
               b->path ? b->path : "the safe program", q.slot, q.wait_ms, q.reset ? ", the slot reset first" : "");
    rc = drv_dsp_run(&q, o);
    /* the safe program is asked for by the setter's refusal of the program: that outcome is its success */
    log_printf(rc || (o->outcome != DRV_DSP_OK && !(!b->path && o->outcome == DRV_DSP_REJECTED)) ? OMK_LOG_WARN :
               OMK_LOG_INFO, "dsp: probe %u: code %d, outcome %u, result %x, setter %u, request %u, setter at %u us, "
               "callback at %u us, waited %u us", b->probe, rc, o->outcome, o->result, o->rejected, o->seq, o->start_us,
               o->done_us, o->waited_us);
    if (q.reset && !rc && o->outcome != DRV_DSP_GIVEN_UP)
        log_printf(o->reset && !(o->reset & DRV_DSP_RESET_FAILED) ? OMK_LOG_INFO : OMK_LOG_WARN, "dsp: probe %u: the slot's "
                   "reset: %s after %u status reads, %u us", b->probe, !o->reset ? "not done" : o->reset &
                   DRV_DSP_RESET_FAILED ? "NOT ended" : "ended", o->reset & ~DRV_DSP_RESET_FAILED, o->reset_us);
    if (rc) {                               /* not posted: nothing of it can be in use */
        mem_free(img);
        mem_free(par);
        mem_free(buf);
        return rc;
    }
    held_img = img;
    held_par = par;
    held_buf = buf;
    x->buf = buf;
    x->buf_bytes = buf ? b->buf_bytes : 0;
    x->par = par;
    x->par_bytes = par ? b->par_len : 0;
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

/* EMURST.DSP: the slot's reset in the setter (DBG_DSP_RESET). The emulator runs no setter (CPU 1) and no engine, so:
 * the reset's code on stand-in registers (drv_dsp_emu_reset: ended at once; never ending - refused at its bound), then
 * the bench's post with the reset asked: the record carries the flag into the firmware's ring, the request is given up */
static int emu_reset(void)
{
    char path[OMK_PATH_MAX];
    dsp_bench_req b;
    dsp_bench_out x;
    drv_dsp_res o;
    void *fp;
    int rc;

    if (omk_path(path, "DSP", "EMURST.DSP") || !(fp = drv_fopen(path, "r")))
        return 0;
    drv_fclose(fp);
    rc = drv_dsp_emu_reset();
    log_printf(OMK_LOG_INFO, "dsp: emu: the reset's code: %s", rc ? "WRONG" : "as expected");
    mem_set(&b, 0, sizeof(b));
    b.path = path;
    b.reset = 1;
    b.wait_ms = 20;                         /* as emu_probe: the log must be on the card before the session ends */
    b.probe = 2;
    rc = drv_dsp_emu_set();
    log_printf(OMK_LOG_INFO, "dsp: emu: the table word from CPU 0: %d", rc);
    rc = dsp_bench(&b, &o, &x);
    log_printf(OMK_LOG_INFO, "dsp: emu: bench with the reset: code %d, outcome %u, reset %x", rc, o.outcome, o.reset);
    return 1;
}

/* EMUBUF.DSP: the debug bench as the computer drives it - parameters of 8 bytes (offsets 0 and 0x800, both relocated),
 * a buffer of 4 KB filled with the pattern; the table word from CPU 0, so the post reaches the firmware's ring and is
 * given up. Then: the parameters' block holds the buffer's address and +0x800, the buffer is readable as GET MEM reads it
 * and still holds the pattern, and a second probe is refused while its blocks stay */
static int emu_bench(void)
{
    static const u8 par[8] = {0, 0, 0, 0, 0, 8, 0, 0};
    char path[OMK_PATH_MAX];
    dsp_bench_req b;
    dsp_bench_out x;
    drv_dsp_res o;
    const volatile u8 *m;
    u32 i, bad = 0, w0 = 0, w1 = 0;
    void *fp;
    int rc;

    if (omk_path(path, "DSP", "EMUBUF.DSP") || !(fp = drv_fopen(path, "r")))
        return 0;
    drv_fclose(fp);
    mem_set(&b, 0, sizeof(b));
    b.path = path;
    b.par = par;
    b.par_len = sizeof(par);
    b.buf_bytes = 0x1000;
    b.fill = DSP_FILL_PATTERN;
    b.seed = 0x29;
    b.reloc = 3;
    b.wait_ms = 20;                         /* as emu_probe: the log must be on the card before the session ends */
    b.probe = 1;
    rc = drv_dsp_emu_set();
    log_printf(OMK_LOG_INFO, "dsp: emu: the table word from CPU 0: %d", rc);
    rc = dsp_bench(&b, &o, &x);
    m = x.buf ? drv_mem_readable((u32)(uptr)x.buf, x.buf_bytes) : 0;
    for (i = 0; m && i < x.buf_bytes; i++)
        bad += m[i] != dsp_pattern(i, b.seed);
    if (x.par) {
        w0 = rd32(x.par);
        w1 = rd32(x.par + 4);
    }
    log_printf(OMK_LOG_INFO, "dsp: emu: bench: code %d, outcome %u, buffer %08x (%u bytes, %s), parameters %08x: %08x %08x "
               "(%s)", rc, o.outcome, (u32)(uptr)x.buf, x.buf_bytes, !m ? "NOT readable" : bad ? "pattern BAD" : "pattern ok",
               (u32)(uptr)x.par, w0, w1, x.buf && w0 == (u32)(uptr)x.buf && w1 == (u32)(uptr)x.buf + 0x800 ? "relocated" :
               "NOT relocated");
    rc = dsp_bench(&b, &o, &x);
    log_printf(OMK_LOG_INFO, "dsp: emu: a second probe: code %d; the first one's buffer %s", rc,
               m && m[0] == dsp_pattern(0, b.seed) && m[0xfff] == dsp_pattern(0xfff, b.seed) ? "kept" : "LOST");
    return 1;
}
#endif

#endif

/* A debug build at every start (the bench over USB and the probes need it), a release build when an effect needs it
 * (fxphase_setup, lens_setup: when the service is not running yet). The driver's init is once a start: a second call
 * answers as the first one did */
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
    else if (!emu_reset() && !emu_bench())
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
