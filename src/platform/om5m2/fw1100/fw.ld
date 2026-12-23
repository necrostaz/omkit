/* OM-5 Mark II 1.1 firmware functions for the thunks in thunks.s */
f_fopen = 0x606aa3bd;
/* fopen's body: d0 flags (u16), a0 path, a1 mode -> a0 file; fopen itself is clr d0 and a call of it with
 * [d2,d3,a2,a3],44. Flag 0x10: the path goes through the long-name walk - 0x606ba3ef tests it (btst 16 at 0x606ba3ff),
 * widens the bytes to UTF-16 (up to 260) and opens through 0x606bd524 -> 0x606bd2f9, the walk findfirst uses for its mask */
f_fopen_flags = 0x606ab771;
f_fread = 0x606aa54e;
fw_mode_tone = 0x603e7f72;                  /* API 25: the tone choice of a job block */
fw_mode_k = 0x603e6f79;                     /* API 25: its Cb/Cr gain choice */
f_fwrite = 0x606aa444;
f_fclose = 0x606aa3c6;
f_findfirst = 0x606ab917;                 /* a0 mask "X:\DIR\*.EXT", a1 entry (280 bytes) -> d0 handle, -1 none */
f_findnext = 0x606ab9b6;                  /* d0 handle, a0 entry -> d0 0, -1 the end */
f_findclose = 0x606aba1c;                 /* d0 handle */
f_fflush = 0x606aa4d2;
f_remove = 0x606aa784;
f_rename = 0x606aa6ba;                  /* a0 old path, a1 new path -> d0 0; request 0x10009 */
f_mkdir = 0x606aa81f;
f_exists = 0x606ab659;
f_dcache_inv = 0x608442e6;              /* invalidate a data cache range, L1 and second level, this CPU; also
                                           discards its bus buffer (bit 0): not for use, drv.c drv_dcache_inv */
f_dcache_wbinv = 0x60844232;            /* write back and drop a data cache range: L1 written back, the bus
                                           buffer drained (bit 4), L1 dropped; this CPU */
f_ev_create = 0x60051ace;               /* acre_Event1 */
f_ev_wait = 0x60051143;                 /* OlyEvWt */
f_ev_set = 0x60051078;                  /* OlyEvSt */
f_ev_clear = 0x6005123a;                /* OlyEvCl */
f_fseek = 0x606aa646;
/* the camera clock's date and time, the way the file system stamps a file (0x606b9746): a0 the buffer (16 bytes) */
f_date = 0x60111291;
f_ftell = 0x606aa5dc;
f_sleep = 0x60051a2b;
f_setting_read = 0x602f4c5b;
f_setting_write = 0x602cfd76;             /* the settings server: d0 id, d1 value; stores and runs the setting's followers */
f_setting_edit = 0x60855cdc;              /* the setter the camera's own editors call: d0 id, d1 value (signed), a0 1 (om5m2.settings) */
f_setting_get = 0x602d000d;               /* the settings getter (the WB shifts too; om5m2.settings) */
/* the test scenario (drv.c drv_shutter): API 0xD0002, a key of the key task's image (d0 the key's event, d1 state 0 pressed,
 * 1 released; the shell's "ui key skey" -> 0x601310b8); posting an event to the application's queue (d0 event, d1 0) */
f_key_api = 0x6032b57f;
f_app_event = 0x60046624;
f_dial_slot = 0x60130bd0;               /* the debug build's dials (drv.c drv_dial) */
f_dial_step = 0x60130b43;
f_key_up = 0x60130fb8;                  /* d0 a key's code -> d0 0 held (the loader's f_keyup); [d2,d3,a2,a3],24 */
/* the hands-free restart (drv.c drv_restart_hfw): a power-off job for the HFW callback executor (task HLS_CALLBACK), as
 * the factory reset posts its own (0x6089ab75); the firmware's reset on request (the watchdog) as the last resort */
f_scheap_alloc = 0x60023796;            /* d0 size -> a0, cached heap of CPU 0 */
f_camera_common = 0x6089e157;           /* -> a0 CameraCommon */
f_shutdown = 0x6089e774;                /* CameraCommon::shutDown (a0 object, d0 mode, d1 reason, a1 flag); hooked by core */
f_hfw_job_new = 0x608591a7;             /* the job's constructor */
f_hfw_executor = 0x60858d8e;            /* -> a0 the executor */
f_hfw_post = 0x60858e51;                /* d0 replace, a0 executor, a1 job */
f_reset_request = 0x60058ae0;           /* d0 the cause */
usb_back = 0x60d1554e;                  /* the USB hold: checkPcMode past the displaced instructions at 0x60d15549 */
f_lock = 0x6006e645;
f_unlock = 0x6006e68e;
f_phyalloc = 0x60023818;                /* scheap_phyalloc: uncached heap, one for all CPUs */
f_phyfree = 0x6002384a;
pm_back = 0x602d7969;                   /* past the displaced instructions of handler 111 */
s1_back = 0x60323a6a;                   /* past the displaced instruction of API 0x80001 */
/* power hooks: past the displaced instructions */
off_back = 0x6089e779;                  /* CameraCommon::shutDown 0x6089e774 */
card_back = 0x601b326d;                 /* card unmount 0x601b3267 */
sleep_back = 0x6089e868;                /* CameraCommon::startSleep 0x6089e863 */
gate_back = 0x60325f87;                 /* API 0xC0001 0x60325f80 */
wake_back = 0x6089841e;                 /* sleepForSystem after API 0xC0001 returned, 0x60898419 */
/* picture profiles, pictprof.c: UI settings object methods, availability handler of 111, shooting reader */
orig_ui_write = 0x608efc53;
orig_ui_write4 = 0x608efeea;
orig_ui_read = 0x608ef257;
orig_avail = 0x602d7964;
take_back = 0x602c8adb;                 /* past mov 29490,a2; add d3,a2 at 0x602c8ad6 */
alloc_back = 0x6042667c;                /* past mov d0,d3; mov 53649,d0 at 0x60426675 */
f_mode_changed = 0x602dd18d;            /* stock callback of setting 111: rebuild the picture mode (calls convention) */
column_back = 0x60e376d5;               /* the column function's common part after the list and count (0x60e375d2) */
lva_back = 0x6033e139;                  /* past mov (8,sp),a0; mov (4,sp),a1; movbu (129,a0),d0 at 0x6033e131 */
/* graphic profile editors, pictprof.c */
item_level_fw = 0x60e4af24;             /* handler of the editor item Color/Level 5373, as its dispatcher stub 0x60e49e3a calls it */
item_back = 0x60e49e4a;                 /* the item dispatcher after the handlers */
item_strip_fw = 0x60e4a60d;             /* handler of the picture mode strip 111, as its dispatcher stub 0x60e49e05 calls it */
c3d7_back = 0x60ccfaae;                 /* past mov a0,a3; mov 0x60f58114,a1 at the renderer's kind-7 case 0x60ccfaa7 */
hint_back = 0x60dad518;                 /* past movbu (1,a1),d0; cmp 0,d0 in the panel's layout 0x60dad4eb (child 6) */
c3d_back = 0x60ccf4fe;                  /* past mov a0,a2; mov 0x60f580a8,a1 at the Color Creator renderer 0x60ccf4f7 */
item_vivid_fw = 0x60e4ac9b;             /* handler of the editor item Color/Vivid 5374, as its stub 0x60e49e31 calls it */
item_curve_fw = 0x60e4b018;             /* handler of the editor item tone curve 5375, as its stub 0x60e49e43 calls it */
item_cc_handler = 0x60e4ab3a;            /* handler of the Color Creator item 5029, as the branch item_cc_fw calls it */
item_cc_fw = 0x60e49e1f;                /* the item dispatcher's branch of the Color Creator item 5029 */
c3d_swap = 0x60ccf0f8;                  /* the C3D renderers' eglSwapBuffers(display, surface) */
/* OpenVG 1.1, direct entries: table 0x60293bc0 address + the movm/add prologue */
vg_create_path = 0x613dab09;
vg_clear_path = 0x613dab37;
vg_append = 0x613dabd5;
vg_draw_path = 0x613dacf8;
vg_destroy_path = 0x613dab53;
vg_create_paint = 0x613dad41;
vg_set_color = 0x613dadc0;
vg_set_paint = 0x613dad89;
vg_destroy_paint = 0x613dad5a;
vg_seti = 0x613da315;
vg_setfv = 0x613da331;
vg_setf = 0x613da2f9;
/* loading profiles from outside, import.c */
imp_ptp_reg = 0x614c0156;               /* PTP vendor operation registration: d0 code, d1 phase, a0 handler, a1 0 */
imp_reg_back = 0x614ba926;              /* past mov 0x970c,d0 at 0x614ba920 */
ptp_send = 0x614c02d6;                  /* PTP data to the computer: d0 piece, d1 total, a0 buffer -> d0 (u16) 1 */
ptp_recv_len = 0x614c0399;              /* PTP data from the computer: the container header -> d0 its data length */
ptp_recv = 0x614c040f;                  /* PTP data from the computer: d0 length, a0 buffer -> d0 (u16) 1 */
imp_parse_ret = 0x6160a850;             /* return address of the ID lookup in the value parse of a load (0x6160a84b) */
imp_id_back = 0x6160a69a;               /* past mov 0x6160b888,a0 at the ID lookup's entry 0x6160a694 */
imp_line_done = 0x6160a135;             /* the load's tail of a line */
imp_apply_back = 0x6160a08d;            /* past mov (72,sp),d0; cmp 256,d0 at 0x6160a087 */
imp_snap_put = 0x602f5243;              /* Current: the snapshot (d0 id, d1 value) */
imp_work_put = 0x602f5396;              /* Current: the working array */
vg_load_identity = 0x613da235;
vg_clear = 0x613daad8;
/* ISP colour table override, ispdrv.c */
isp_w_back = 0x6037c51f;                /* past mov a1,d1; mov a0,d3; mov d3,(sp) at the register writer 0x6037c519 */
isp_b_back = 0x603e8fbf;                /* past mov a0,d3; mov d3,a3; inc4 a3 at the colour builder 0x603e8fba */
/* Live ND beyond ND16, nddrv.c: the exposure module's step selector 0x6023c84d (drv_tramp_nd at 0x6023c858) */
nd_three = 0x6023c869;                  /* the case of 3: mov (84,sp),a0; d2 x 3 */
nd_four = 0x6023c873;                   /* the case of 4: extb d2; asl2 d2; mov (84,sp),a0; movbu d2,(a0) */
nd_bad = 0x6023c87b;                    /* the error path: 0 steps, log 2319 with d0 */
nd_done = 0x6023c896;                   /* ret [d2,d3,a2,a3],80 */
nd_slow_back = 0x6023bcc9;              /* the Live ND slowest frame 0x6023bcc4 after cmp 1,d0: beq 0x6023bcd5 */
nd_slow_store = 0x6023bce7;             /* its movhu d0,(4,a1); retf [],0 */
nd_total_back = 0x6023c8ca;             /* frame -> total after its lookup: mov (0xa26ffa10),d1 */
nd_number_read = 0x6005faa9;            /* a property's value: d0 id, d1 default, a0 0 -> d0 */
nd_number_back = 0x6023dd34;            /* the exposure's ND number after its read: movbu d0,(29,a3) */
nd_frame_back = 0x6023c94a;             /* total -> frame after its lookup: mov (0xa26ffa10),d1 */
/* the Live ND merge, nddrv.c ([LIVEND] merge): the ISEQ composition and its job 11 */
ndp_frame_back = 0x6067c8ce;            /* a frame in 0x6067c8c9, past mov a0,a3; mov d1,d2; mov d0,d3; mov 0,a2 */
ndp_req_back = 0x6067ceef;              /* job 11's request 0x6067ceea, past mov a0,a3; clr d3; clr d0; mov d0,(4,sp) */
ndp_ldone_back = 0x6067cdab;            /* the light end callback 0x6067cda6, past movm [d2,d3,a2],(sp); add -80,sp */
ndp_ddone_back = 0x6067ce4a;            /* the dark one 0x6067ce45, the same */
f_buf_addr = 0x60412932;                /* d0 a buffer id -> d0 its address */
f_nd_merge = 0x6032cb7e;                /* job 11: a0 the record -> d0 (u16) */
ndp_alloc_back = 0x604125ba;            /* the allocation 0x604125b2 past mov a0,(24,sp); mov 39682,d3 */
f_buf_free = 0x60412c0d;                /* d0 a pool -> d0 its free buffers */
f_nd_limit = 0x605a4671;                /* a0 the block of the clip level -> d0 (u16) 0, the level at +18 */
f_buf_alloc = 0x604125b2;               /* d0 a pool, a0 where the id goes (u16) -> d0 (u16) 0 */
f_buf_release = 0x6041271e;             /* d0 a buffer id: a reference given back -> d0 (u16) */
ndp_frame_ret = 0x6067c9ef;             /* the frame's function 0x6067c8c9: its ret [d2,d3,a2,a3],36 */
/* the look's grain, graindrv.c: S and A */
grain_sel_back = 0x603ecda8;            /* the selector 0x603ecda1 past mov a0,a2; inc4 a2; mov (a2),a1; movbu (16,a1),d0 */
grain_set_back = 0x6036fc79;            /* past mov (a2),a0; mov (24,a0),a0 at 0x6036fc74 */
/* the look's grain, graindrv.c: the texture */
grain_h2_back = 0x603a5319;             /* the tile node builder past mov sp,a0; add 164,a0 at 0x603a5314 */
grain_h3_back = 0x6038a5d6;             /* the cleanup gate past mov (11308,a0),d0; cmp 12,d0 at 0x6038a5d0 */
grain_wl_back = 0x6038a537;             /* the planner selector 0x6038a4f0 past mov (11308,a2),d0; cmp 12,d0 at 0x6038a531 */
grain_wl_after = 0x6038a549;            /* ... after its planner call: d0 the planner's result, a2 h, a3 P */
grain_det_back = 0x6036fbc0;            /* the pass setup's check 0x6036fbbb past mov (24,a0),a1; mov 1,d2 */
fw_art_plan = 0x6038c072;               /* the ART planner (-> 0x6038d263), called as 0x6038a53a does: call ...,[],4, a0 h */
fw_plain_plan = 0x6039ef2d;             /* the stock planner of a still not of key 12 (-> 0x603a1708), called as 0x6038a542 does */
fw_tex_build = 0x603a3bdb;              /* texture builder: a0 P, a1 parameters -> a0 record; [d2,d3,a2,a3],28 */
fw_tex_release = 0x603a452a;            /* texture release: a0 P, a1 record; [a2,a3],12 */
/* the image work heap of the allocator's mode (the lease, fxlease.c) and our steps' calls of the firmware (fxraw.c) */
fw_iw_alloc = 0x604132e0;               /* d0 length, d1 flags (bit 0 the free run's top end, bit 1 no wait), a0 the owner's
                                           name (15 bytes copied, never 0), a1 the owner's tag -> d0 bus address, 0 none;
                                           [],4. Under the heap lock 513 (0xa264050e bit 0, not recursive) */
fw_iw_free = 0x604132fa;                /* d0 the address as given; no result (the heap's free count +80 tells); [],4 */
fw_job_wait = 0x6038a70c;               /* wait for the pass of the step before: a0 h -> d0 (u16); [a2],8 (0x6038c850) */
fw_win_map = 0x60411572;                /* image memory window: d0 bus, d1 flags -> d0 window or 0; [d2,d3,a2,a3],48 */
fw_win_unmap = 0x604116a1;              /* its release: d0 window -> d0 (0 - error); [d2,d3,a2,a3],52 */
fw_job_cancel = 0x6038a8a5;             /* the job's cancel check: a0 P, a1 &u16 -> d0 u8; [a2],8 */
/* The look's optics rows (pictprof.c, thunks.s) */
item_slider_fw = 0x60e4a94a;            /* the slider rows' redraw handler (7, 8, 59, 5376), as its stub 0x60e49e16 calls it */
fac_kind0 = 0x60e3cd53;                 /* the child factory 0x60e3ccba: mov d0,(4,sp); clr d0 (kind 0); the child */
find1_back = 0x60e49d75;                /* the redraw's item table search: its loop with a0 = the stock table */
find1_found = 0x60e49d87;               /* ... past the loop: (4452,a3) = the descriptor */
find2_back = 0x60e4a1aa;                /* the left column's item table search: its loop with a3 = the stock table */
find2_found = 0x60e4a1ba;               /* ... past the loop: (16,sp) = the descriptor */
hold_back = 0x60e3ca69;                 /* the column's long-OK case past exthu d0; cmp 5029,d0 */
hold_none = 0x60e3cac9;                 /* ... its end: mov d2,d0; ret */
hold_editor = 0x60e3ca7d;               /* ... its case of 5029, 5373, 5374, 5375: 0x903e to the item's child */
child_update = 0x60e2c539;              /* the slider child reads its count and value again: a0 the child */
stop_back = 0x60e2c46f;                 /* the slider child's setup: mov d0,(a0) = +116 (stop at the ends) */
order_back = 0x60e2c63f;                /* ... its bne after cmp 469,d0 (a2 = 1: the list top-down) */
sign_back = 0x60e4b049;                 /* the left cell's sign lookup past cmp 5376,d0; beq */
sign_11 = 0x60e4b07b;                   /* ... its case of 5376, 1011, 5374: the -5..+5 table 0x611b58f0 */
digit_back = 0x60e4b0ba;                /* the digit lookup past cmp 5376,d0; beq */
digit_11 = 0x60e4b0ec;                  /* ... its -5..+5 table 0x611b5948 */
str_back = 0x60d52ee3;                  /* the string getter past mov 0x61e53d30,a0 */
orig_ui_count = 0x608ef279;             /* UI object +24: d0 id -> d0 the number of values */
orig_ui_byidx = 0x608ef4a1;             /* +28: d0 id, d1 index, a1 where (or 0) -> d0 the value, -1 past the end */
orig_ui_selectable = 0x608eee71;        /* +36: d0 id, d1 value -> d0 1 selectable */
/* The lens item as item 5374 (pictprof.c, thunks.s) */
lens_redraw_back = 0x60e49d96;          /* the redraw past movhu (a0),d0; cmp 5029,d0: its beq */
lens_redraw_editor = 0x60e49db0;        /* ... the "editor" branch of 5029, 662, 5374, 5373 (call 0x60e3daef) */
lens_panel_back = 0x60e4a5ac;           /* the redraw's end past movhu (4456,a0),d0; cmp 662,d0: its beq */
lens_panel_editor = 0x60e4a5fe;         /* ... the case of 662, 5374, 5373, 5375: mov 2,d0 -> panel +809 */
lens_info_back = 0x60e3caa9;            /* the column's INFO (36884) past exthu d0; cmp 5374,d0: its beq */
lens_info_child = 0x60e3cab1;           /* ... the case of 5374, 5375: the event to the item's child */
lens_info_done = 0x60e3cac8;            /* ... mov d0,d2; mov d2,d0; ret: the column's INFO answered with d0 */
f_screen_column = 0x60e3cc23;           /* make the picture mode screen's column again: a0 the screen (call ..,[a2,a3],16) */
f_screen_child = 0x60e3cc61;            /* make the child of the item under the cursor again: a0 = a1 the screen (call ..,[d2,d3,a2,a3],20) */
lens_open_back = 0x60e3c4be;            /* the column's start past the item's call and exthu d0: cmp 5029,d0 */
lens_open_editor = 0x60e3c4dc;          /* ... the case of 5029, 662, 5373, 5374, 5375: clr d0 -> +84 */

/* the DSP service (dspdrv.c) */
f_dsp_submit = 0x6032cd5c;              /* the image engine's post: d0 job, d1 batch (0), a0 record (19 words), a1 slot -> d0 (u16) */
f_cpu_call = 0x60056757;                /* a call in a task of another CPU: d0 CPU, a0 function (calls), a1 argument -> d0 0, -1 */
f_flash_read = 0x60179b28;              /* flash to RAM by the CPU: d0 length, d1 1, a0 flash address, a1 dst -> a0 dst or 0 */
f_ev_iset = 0x600510e8;                 /* iOlyEvSt: d0 flag, d1 bits; in an interrupt handler */
