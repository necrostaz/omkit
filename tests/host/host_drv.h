#ifndef HOST_DRV_H
#define HOST_DRV_H

extern u32 host_ticks;                  /* microseconds, like drv_ticks on the camera */
extern u32 host_cpu;                    /* what drv_cpu returns */
extern int host_task;                   /* what drv_task_current returns: the "task" the test runs as */
extern u32 host_region_size;            /* arena size before mem_init, at most 1 MiB */
extern unsigned char host_heap[1 << 20];   /* the arena's memory (drv_mem_region) */
extern unsigned char host_w1[1 << 20];     /* the spare region's memory (drv_mem_region 1; the memory probe's window too) */
extern u32 host_w1_size;                    /* its size (0 - none on this "platform") */
extern u32 host_probe_crumb[4];             /* drv_probe_crumb */
extern int host_mem_use[4];                 /* drv_mem_use's last word per region (-1 never called) */
extern u32 host_file_opens;                 /* drv_fopen calls */
extern u32 host_fw_total[3], host_fw_out[3];   /* firmware heap: blocks per class and blocks handed out */
extern const char *host_dir;
extern int host_canvas_ok;               /* 0 - no screen */
extern u32 host_prof, host_prof_seq, host_prof_ui, host_prof_base, host_prof_installs;   /* drv_prof_* */
extern u32 host_prof_takes;              /* drv_prof_stats: the pictures counted */
extern u32 host_prof_services;            /* drv_prof_service calls */
extern int host_prof_install_rc;
extern int host_power_pending;            /* 1 - the firmware lever flag is set */
extern int host_canvas_evf;              /* 1 - viewfinder: canvas 639 x 479 in the same buffers */
extern unsigned char host_canvas[2][1152 * 480];
extern int host_install_rc;              /* what drv_ev_install returns */
extern u32 host_installs[8];             /* how many times the event hook was installed */
extern u32 host_fopens;                  /* drv_fopen calls */
extern u32 host_removes, host_inplace;   /* drv_remove calls; drv_fopen calls in r+ (a rewrite in place) */
extern drv_date_t host_date;            /* what drv_date gives */
void host_files_stale(void);              /* every file open now fails from now on (0x9414) */
extern int host_unmounted;                /* drv_card_mounted gives 0 */
extern int host_fclose_rc;               /* drv_fclose's answer */
extern int host_no_card;                 /* 1 - drv_fopen fails, as without a card */
extern int host_no_read;                 /* 1 - drv_fopen fails for reading only */
extern int host_wakes;                   /* drv_wake calls */
extern int host_isp_ok, host_isp_busy;   /* drv_isp_install works; drv_isp_set answers -2 this many times */
extern u32 host_isp_camt;                /* drv_isp_camera_tone: the id; 0 - no job seen yet */
extern u32 host_isp_modeb;               /* drv_isp_mode_base: the last job's own mode; 0 - none yet; 99 - none of the modes */
extern u32 host_isp_camg;                /* drv_isp_camera_gamma: the id; 0 - no job seen yet */
extern u32 host_isp_stock;               /* drv_isp_set(0, 0) calls */

extern struct omk_mod *host_draw_dropped;  /* drv_draw_drop's last */
extern struct omk_mod *host_still_dropped; /* drv_still_drop's last */
extern void (*host_in_write)(void);      /* called inside drv_fwrite */
extern int host_core_store;              /* core_store_handle: 1 - core's store open (0: none) */
extern int host_prev_ended;              /* what core_prev_ended returns */
extern int host_ended;                   /* core_mark_ended calls */
extern int host_card_busy;               /* what drv_card_busy answers (1 - the camera writes a picture) */
extern int host_ui_state;                /* what drv_ui_probe answers (0 - a lasting state) */
/* The debug service */
typedef struct {
    u32 code, phase;
    drv_ptp_fn fn;
} host_ptp_op;
extern unsigned char host_keep[0x20080];
extern u32 host_keep_size;
extern host_ptp_op host_ptp[8];
extern u32 host_ptp_n;
extern int host_ptp_installs;
extern unsigned char host_ptp_out[1 << 17];
extern u32 host_ptp_out_n, host_ptp_total, host_ptp_sends;
extern const unsigned char *host_ptp_in;
extern u32 host_ptp_in_n;
extern unsigned char host_mem[4096];
extern drv_task host_tasks[4];
extern u32 host_ntasks, host_app;
extern u32 host_keys;
extern int host_in_task;
extern int host_find;                   /* 1 - drv_findfirst lists the host folder */
extern int host_restarts;               /* drv_restart_request calls */
/* The broker's firmware (core/hook.c): HOST_FW_SIZE bytes standing for firmware at HOST_FW_BASE; the jump the driver
 * writes is 0xdc and the target's offset from the site; host_hook_refuse - drv_hook_jump answers this (0 - writes) */
#define HOST_FW_BASE 0x60100000u
#define HOST_FW_SIZE 4096
#define HOST_SAVED_LO (HOST_FW_BASE + 0xc00)   /* drv_saved_cells: settings "the camera saves" */
#define HOST_SAVED_LEN 0x100
#define HOST_EXT_LEVEL 2                        /* drv_ext_level: the host platform's driver table level */
extern unsigned char host_fw[HOST_FW_SIZE];
extern int host_hook_refuse;
extern u8 host_commit_order[64];       /* drv_code_commit: the kinds in the order written */
extern u32 host_commits, host_commit_fail;   /* its calls; k + 1: op k does not read back */
extern u32 host_core_n, host_core_addr[8], host_core_len[8], host_core_kind[8];   /* drv_core_site (len 0: code 2) */
extern u32 host_fopen_us;               /* each drv_fopen moves the clock on by this (0: no time passes) */

/* The test scenario without hands */
extern u32 host_stuck_since, host_k3;
extern int host_usb_install_rc, host_hfw_rc;
extern u32 host_usb_mode, host_usb_hits, host_usb_choice, host_usb_factor, host_usb_link, host_usb_installs;
extern u32 host_ok_presses, host_hfw_posts, host_resets, host_reset_cause;
extern u32 host_ui_reads;                  /* drv_ui_state's reads (both builds) */
extern u32 host_probes, host_rtc_reads;    /* the stub's counts: a release build of core must leave them at 0 */
void host_usb_take(u32 choice);           /* the firmware applies a USB choice (the hook's place) */
extern int host_look_active;              /* what drv_look_active answers (1) */
extern int host_look_rows;                /* drv_look_rows: the optics rows wanted */
extern u8 host_look_str[2];               /* look_optics_now: the strengths it gives while host_look_str_on */
extern int host_look_str_on;
extern drv_fxr_cfg host_fxr_cfg;          /* drv_fxr_setup: the settings it got last, its calls */
extern u32 host_fxr_setups;
#define HOST_LENS_TYPES 8                         /* OMK_LENS_TYPES, OMK_LENS_NAME of omk_api.h */
#define HOST_LENS_NAME 16
extern char host_lens_item[HOST_LENS_TYPES][HOST_LENS_NAME];   /* drv_look_lens_types: the types given, how many (~0 never), */
extern u32 host_lens_items, host_lens_item_calls;   /* the calls; drv_look_lens: the last entry, type, variant */
extern u32 host_nd_max, host_nd_installs, host_nd_unpacked, host_nd_puts, host_nd_merge; /* API 22: drv_nd_* */
extern u32 host_nd_choice, host_nd_adopts;
extern u32 host_lens_item_entry, host_lens_item_type, host_lens_item_variant;
extern int host_lens_item_rc;                       /* what drv_look_lens_types answers */
extern int host_dsp_init;                 /* what drv_dsp_init answers (both builds) */
extern int host_dsp_inits, host_dsp_restores, host_dsp_runs, host_dsp_run_rc, host_dsp_pending;
extern u32 host_dsp_outcome;
extern drv_dsp_req host_dsp_last;         /* the last request drv_dsp_run got */

#endif
