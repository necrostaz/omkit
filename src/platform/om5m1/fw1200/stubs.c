/* Minimal stubs for unported imaging/UI/DSP/ND/grain/fx/profile/look functions on E144 v1.2. */
#include "omk_drv.h"

void drv_draw_drop(struct omk_mod *m) { (void)m; }
void drv_draw_service(u32 now) { (void)now; }

int drv_dsp_init(void) { return -2; }
int drv_dsp_restore(void) { return -2; }

void drv_fxr_lens(u32 set) { (void)set; }
void drv_fxr_look(u32 bloom, u32 halation, u32 mono) { (void)bloom; (void)halation; (void)mono; }
void drv_fxr_service(u32 now, int busy) { (void)now; (void)busy; }
int drv_fxr_setup(const drv_fxr_cfg *c, void *mem, u32 bytes) { (void)c; (void)mem; (void)bytes; return -2; }
u32 drv_fxr_size(void) { return 0; }

void drv_imp_stats(u32 *lines, u32 *selects, u32 *skipped, u32 *last_prof, u32 *bad) {
    if (lines) *lines = 0;
    if (selects) *selects = 0;
    if (skipped) *skipped = 0;
    if (last_prof) *last_prof = 0;
    if (bad) *bad = 0;
}

int drv_look_lens(u32 entry, u32 type, u32 variant) { (void)entry; (void)type; (void)variant; return -1; }
int drv_look_lens_types(const char *const *names, u32 count) { (void)names; (void)count; return -1; }
int drv_look_optics(u32 entry, const u8 *strength) { (void)entry; (void)strength; return -1; }
void drv_look_rows(int on) { (void)on; }

int drv_prof_count(u32 *colors, u32 *monos) {
    if (colors) *colors = 0;
    if (monos) *monos = 0;
    return 0;
}
void drv_prof_flush(void) {}
u32 drv_prof_get(void) { return 0; }
int drv_prof_install(int cache_inv) { (void)cache_inv; return -1; }
int drv_prof_mono_matrix(u32 filter, u32 level, const s16 *matrix) { (void)filter; (void)level; (void)matrix; return -1; }
int drv_prof_mono_matrix_get(u32 filter, u32 level, s16 *matrix) { (void)filter; (void)level; (void)matrix; return -1; }
int drv_prof_picture(u32 pic, u32 w, u32 h, const u8 *pixels) { (void)pic; (void)w; (void)h; (void)pixels; return -1; }
int drv_prof_picture_fresh(u32 pic) { (void)pic; return 0; }
int drv_prof_picture_size(u32 pic, u32 *w, u32 *h) { (void)pic; (void)w; (void)h; return -1; }
void drv_prof_prepare(void) {}
void drv_prof_set(u32 prof) { (void)prof; }
int drv_prof_take_recent(void) { return 0; }
void drv_prof_ui_hide(int on) { (void)on; }

void drv_still_drop(struct omk_mod *m) { (void)m; }

#ifdef OMK_DEBUG
/* Clean stubs for unported debug-only platform hooks on E144 v1.2. */
void drv_prof_choose(u32 prof) { (void)prof; }
int drv_prof_lv_read(drv_lv_view *v) { (void)v; return -1; }

u32 drv_fx_size(void) { return 0; }
int drv_fx_setup(u32 before, u32 max, u32 idle_ms, void *mem, u32 bytes) {
    (void)before; (void)max; (void)idle_ms; (void)mem; (void)bytes;
    return -2;
}
int drv_fx_lease(u32 bytes) { (void)bytes; return -2; }
void drv_fx_service(u32 now) { (void)now; }

int drv_dsp_install(void) { return -2; }
int drv_dsp_run(const drv_dsp_req *q, drv_dsp_res *o) { (void)q; (void)o; return -2; }
int drv_dsp_pending(void) { return 0; }
#endif
