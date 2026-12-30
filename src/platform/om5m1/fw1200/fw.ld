/* Firmware 1.2 (E144, OM-5 Mk1) symbols used by thunks.s. Verified in Steps 1-3A. */
f_fopen        = 0x606ab541;
f_fopen_flags  = 0x606ac8f3;
f_fread        = 0x606ab6d0;
f_fwrite       = 0x606ab5c6;
f_fclose       = 0x606ab54a;
f_fflush       = 0x606ab654;
f_fseek        = 0x606ab7c8;
f_ftell        = 0x606ab75e;
f_remove       = 0x606ab906;
f_mkdir        = 0x606ab9a1;
f_exists       = 0x606ac7db;
f_findfirst    = 0x606aca99;
f_findnext     = 0x606acb38;
f_findclose    = 0x606acb9e;

f_sleep        = 0x60051a2b;
f_ev_create    = 0x60051ace;
f_ev_wait      = 0x60051143;
f_ev_set       = 0x60051078;
f_ev_clear     = 0x6005123a;
f_lock         = 0x6006d884;
f_unlock       = 0x6006d8cd;
f_phyalloc     = 0x60023818;
f_phyfree      = 0x6002384a;
f_setting_read = 0x602f17a0;
f_setting_write = 0x602cfe39;
f_setting_get  = 0x602d004a;
f_date         = 0x6011126e;
f_key_up       = 0x60130882;
f_dcache_wbinv = 0x608441c0;

/* Event hook return address (strictly inside single 16-byte icache line 0x6031f7c0..0x6031f7cf) */
s1_back        = 0x6031f7c7;   /* API 0x80001 @ 0x6031f7c1 + 6 */
pm_back        = 0x602d7487;   /* default setting avail checker @ 0x602d7481 + 6 (line 0x602d7480..0x602d748f) */

/* Power hook return addresses (all 5 strictly inside a single 16-byte icache line) */
off_back       = 0x6089dfb7;   /* CameraCommon::shutDown +5 (0x6089dfb2 + 5) */
card_back      = 0x601b1bad;   /* card-off unmount entry (0x601b1ba7 + 6) */
sleep_back     = 0x6089e0a8;   /* CameraCommon::startSleep +6 (0x6089e0a2 + 6) */
gate_back      = 0x60321d6e;   /* sleep gate API 0xC0001 (0x60321d67 + 7) */
wake_back      = 0x60897e80;   /* wake in sleepForSystem (0x60897e7b + 5) */

/* ISP colour table hooks and helpers (ispdrv.c) */
fw_mode_tone   = 0x603e324f;
fw_mode_k      = 0x603e226a;
isp_w_back     = 0x60377ac9;   /* H2 register writer (0x60377ac3 + 6) */
isp_b_back     = 0x603e4165;   /* H1 colour builder (0x603e4160 + 5) */

/* Shooting parameter reader hook for EXIF UserComment (pictprof.c) */
take_back      = 0x602c91ea;   /* 0x602c91e3 + 7 */

/* C3D OpenVG Color Creator renderer (editor.c, CPU 1) */
c3d_back         = 0x60ccf629;   /* 0x60ccf624 + 5 (single icache line 0x60ccf620..0x60ccf62f) */
c3d_swap         = 0x60ccf239;   /* eglSwapBuffers(display, surface) wrapper */
vg_create_path   = 0x613dab09;
vg_clear_path    = 0x613dab37;
vg_append        = 0x613dabd5;
vg_draw_path     = 0x613dacf8;
vg_destroy_path  = 0x613dab53;
vg_create_paint  = 0x613dad41;
vg_set_color     = 0x613dadc0;
vg_set_paint     = 0x613dad89;
vg_destroy_paint = 0x613dad5a;
vg_seti          = 0x613da315;
vg_setfv         = 0x613da331;
vg_setf          = 0x613da2f9;
vg_load_identity = 0x613da235;
vg_clear         = 0x613daad8;

/* Lightweight Live ND32 hooks and UI_VT methods (nddrv.c) */
nd_slow_one    = 0x60238f80;   /* nd_slow case 1 (32 s) */
nd_slow_back   = 0x60238f78;   /* nd_slow after cmp 2,d0 */
nd_slow_store  = 0x60238f92;   /* movhu d0,(4,a1); retf [],0 */
nd_three       = 0x60239b14;   /* nd_step case 3 */
nd_four        = 0x60239b1e;   /* nd_step case 4 */
nd_bad         = 0x60239b26;   /* nd_step default (log 2316) */
nd_done        = 0x60239b41;   /* nd_step ret */
nd_total_back  = 0x60239b7b;   /* after mov (0xa26b0864),d1 */
nd_frame_back  = 0x60239bfb;   /* after mov (0xa26b0864),d1 */
nd_number_read = 0x6005fa8d;   /* property getter (7761) */
nd_number_back = 0x6023aff2;   /* after call nd_number_read */
orig_ui_write  = 0x608efbf8;   /* UI_VT +0 */
orig_ui_write4 = 0x608eff23;   /* UI_VT +4 */
orig_ui_read   = 0x608ef1fa;   /* UI_VT +8 */

/* Live ND32 ISEQ job-11 batched merge (nddrv.c) */
ndp_frame_back = 0x6067e249;   /* 0x6067e244 + 5 */
ndp_frame_ret  = 0x6067e36a;   /* ret [d2,d3,a2,a3],36 */
ndp_req_back   = 0x6067e86a;   /* 0x6067e865 + 5 */
ndp_ldone_back = 0x6067e726;   /* 0x6067e721 + 5 (debug) */
ndp_ddone_back = 0x6067e7c5;   /* 0x6067e7c0 + 5 (debug) */
ndp_alloc_back = 0x6040dc47;   /* 0x6040dc41 + 6 (debug; 0x6040dc3f crosses line) */
f_buf_alloc    = 0x6040dc3f;   /* call [d2,d3,a2,a3],52 */
f_buf_release  = 0x6040ddbf;   /* call [],4 (skips add -4,sp at 0x6040ddbc) */
f_buf_addr     = 0x6040dfd3;   /* call [d2,d3,a2,a3],44 */
f_buf_free     = 0x6040e2ae;   /* call [d2,d3,a2,a3],48 */
f_nd_merge     = 0x60328849;   /* call [a2],12 */
f_nd_limit     = 0x6059cb7b;   /* call [d2,d3,a2,a3],44 */

/* Debug build helpers (OMK_DEBUG) */
f_rename        = 0x606ab83c;   /* call [d2,d3,a2,a3],36 */
f_dcache_inv    = 0x60844274;   /* call [d2,d3,a2,a3],28 */
f_reset_request = 0x60058ab4;   /* retf [],0 (watchdog reset request) */
f_key_api       = 0x60327246;   /* call [d2,d3],16 (API 0xD0002 key event) */
f_app_event     = 0x60046568;   /* call [d2],8 (application queue event) */
f_dial_slot     = 0x60130494;   /* call [d2,d3],8 (dial id -> slot) */
f_dial_step     = 0x60130407;   /* call [d2,d3],16 (dial step detents) */
f_scheap_alloc  = 0x60023796;   /* call [],4 -> a0 (cached heap of CPU 0) */
f_camera_common = 0x6089d9ab;   /* call [],4 -> a0 (CameraCommon singleton) */
f_shutdown      = 0x6089dfad;   /* CameraCommon::shutDown */
f_hfw_job_new   = 0x608588ed;   /* call [d2,a2],20 (HFW job constructor) */
f_hfw_executor  = 0x608584d4;   /* call [],4 -> a0 (OlyHfwCallbackManager) */
f_hfw_post      = 0x60858597;   /* call [d2,d3,a2,a3],28 (post HFW job) */
f_usb_choice_get = 0x60d05efb;  /* call [],0 -> d0 (USB choice word) */
usb_back        = 0x60d120ce;   /* checkPcMode @ 0x60d120c7 + 7 (line 0x60d120c0..0x60d120cf) */

/* Allocator large-layout hook & setting 111 rebuild callback (pictprof.c) */
f_mode_changed  = 0x602d9f26;   /* ret [],4: rebuild picture mode (setting 111) */
alloc_back      = 0x60421e87;   /* 0x60421e81 + 6 (single icache line 0x60421e80..0x60421e8f) */

/* SS_REC/ID_ST_SETVAL (0x0202) key handler (pictprof.c) */
cc_key_back      = 0x60efaa87;  /* 0x60efaa82 + 5 (single icache line 0x60efaa80..0x60efaa8f) */
f_gui_timer_stop = 0x60d5147c;  /* call [d2,d3,a2,a3],24 (54/54 callers) */
cc_timer_back    = 0x60d7da6d;  /* 0x60d7da66 + 7 (single icache line 0x60d7da60..0x60d7da6f) */
cc_timer_done    = 0x60d7e9e0;  /* timer dispatcher epilogue (add 472,sp; ret [d2,d3,a2,a3],16) */
f_gui_blk_read   = 0x60d3eda6;  /* call [],4 */
f_gui_blk_write  = 0x60d3edbe;  /* call [d2,a2],16 */

/* Film grain hooks and helpers (graindrv.c) */
fw_art_plan     = 0x60387588;   /* call [],4 */
fw_plain_plan   = 0x6039a43d;   /* call [],4 */
fw_tex_build    = 0x6039f0eb;   /* call [d2,d3,a2,a3],28 */
fw_tex_release  = 0x6039fa3a;   /* call [a2,a3],12 */
grain_wl_back   = 0x60385a4d;   /* 0x60385a47 + 6 */
grain_wl_after  = 0x60385a5f;   /* after call fw_plain_plan */
grain_h3_back   = 0x60385aec;   /* 0x60385ae6 + 6 */
grain_h2_back   = 0x603a0829;   /* 0x603a0824 + 5 */
grain_sel_back  = 0x603e7f4c;   /* 0x603e7f45 + 7 */
grain_set_back  = 0x6036b236;   /* 0x6036b230 + 6 (shifted +2B for single icache line 0x6036b230..3f) */
grain_det_back  = 0x6036b17a;   /* 0x6036b175 + 5 */

/* USB PTP vendor operations (ptp.c) */
ptp_reg_back    = 0x614b89a7;   /* 0x614b89a2 + 5 (single icache line 0x614b89a0..0x614b89af) */
f_ptp_post      = 0x614b9fd2;   /* call [],4 */
imp_ptp_reg     = 0x614bddde;   /* call [d2,d3,a2,a3],20 */
ptp_send        = 0x614bdf5e;   /* call [d2,d3,a2,a3],24 */
ptp_recv_len    = 0x614be021;   /* call [d2,a2],16 */
ptp_recv        = 0x614be097;   /* call [d2,d3,a2],20 */
