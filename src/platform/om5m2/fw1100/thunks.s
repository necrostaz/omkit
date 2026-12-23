# Thunks to OM-5 Mark II 1.1 firmware functions. GCC: the first two words in d0, d1, the rest at (12,sp), (16,sp).
# Firmware: pointers in a0, a1, integers in d0, d1; registers and frame are encoded in the call instruction and must match the function's ret.
# call writes the return address to (sp), so the thunk reserves its own slot. The addresses are in fw.ld.
# OMK_DEBUG (--defsym, a debug build): the thunks of the debug build alone are under .ifdef OMK_DEBUG.
	.text
	.global	_drv_findfirst, _drv_findnext, _drv_findclose
	.global	_drv_fopen_long
	.global	_drv_fw_mode_tone, _drv_fw_mode_k
	.global	_start, _drv_fopen, _drv_fread, _drv_fwrite, _drv_fclose, _drv_sleep, _drv_ticks, _drv_setting_read
	.global	_drv_ev_create, _drv_ev_wait, _drv_ev_set, _drv_ev_clear
	.global	_drv_key_api, _drv_app_event, _drv_dial_slot, _drv_dial_step
	.global	_drv_scheap_alloc, _drv_camera_common, _drv_hfw_job_off, _drv_hfw_executor, _drv_hfw_post, _drv_fw_reset
	.global	_drv_tramp_usb
	.global	_drv_date
	.global	_drv_mkdir, _drv_exists, _drv_dcache_inv_fw, _drv_dcache_wbinv_fw, _drv_fflush, _drv_remove, _drv_fseek, _drv_ftell, _drv_cpu, _drv_lock, _drv_unlock, _drv_fwheap_alloc, _drv_fwheap_free
	.global	_drv_tramp_pm, _drv_orig_pm, _drv_tramp_s1
	.global	_drv_tramp_off, _drv_tramp_card, _drv_tramp_sleep, _drv_tramp_gate, _drv_tramp_wake
	.global	_drv_tramp_take, _drv_ui_read, _drv_ui_write, _drv_ui_write4, _drv_ui_avail, _drv_ui_set
	.global	_drv_tramp_alloc, _drv_tramp_lvr, _drv_tramp_lva, _drv_fw_mode_changed
	.global	_drv_item_level, _drv_item_vivid, _drv_item_curve, _drv_item_cc, _drv_tramp_c3d, _drv_c3d_swap, _drv_item_strip, _drv_tramp_c3d7, _drv_tramp_hint
	.global	_drv_vg_create_path, _drv_vg_clear_path, _drv_vg_append, _drv_vg_draw_path, _drv_vg_destroy_path, _drv_vg_create_paint
	.global	_drv_vg_set_color, _drv_vg_set_paint, _drv_vg_destroy_paint, _drv_vg_seti, _drv_vg_setfv, _drv_vg_setf, _drv_vg_load_identity, _drv_vg_clear
	.global	_drv_column_color, _drv_column_look, _drv_mf0, _drv_mf1, _drv_mf2, _drv_mf3, _drv_mf4, _drv_mf5, _drv_mf6, _drv_mf7

	.section .text.start,"ax"
_start:
	mov	sp,a0
	mov	___stack_top,a1			# own stack in the image: the loader's stack is only 2 KB
	mov	a1,sp
	add	-8,sp
	mov	a0,(4,sp)
	call	_core_main,[],0
	mov	(4,sp),a0
	mov	a0,sp
	rets

	.text
_drv_fopen:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	f_fopen,[],4
	add	4,sp
	mov	a0,d0
	rets

# A file by its long name (FAT LFN): d0 path, d1 mode. As the firmware's fopen 0x606aa3bd, with flag 0x10 in place of 0
_drv_fopen_long:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fopen_long,[],4
	add	4,sp
	mov	a0,d0
	rets

fopen_long:
	mov	16,d0
	call	f_fopen_flags,[d2,d3,a2,a3],44
	ret	[],4

_drv_fread:
	mov	d0,a0
	mov	d1,d0
	mov	(12,sp),d1
	mov	(16,sp),a1
	add	-4,sp
	call	f_fread,[d2,d3,a2,a3],24
	add	4,sp
	rets

# The firmware's tone choice for a job block (0x603e7f72, as e148 at 0x603e85e4): d0 the block, d1 a flag byte out.
# Returns the tone table (256 u16) or 0. It only reads the block and ROM tables
_drv_fw_mode_tone:
	mov	d0,a0
	mov	d1,a1
	mov	d1,d0
	add	-4,sp
	call	fw_mode_tone,[d2,d3,a2,a3],24
	add	4,sp
	mov	a0,d0
	rets

# The firmware's Cb/Cr gain choice for a job block (0x603e6f79, as at 0x603e73d3): d0 the block, d1 Cb out (u16),
# (12,sp) Cr out (u16). It only reads the block and ROM tables
_drv_fw_mode_k:
	mov	d0,a0
	mov	d1,a1
	mov	(12,sp),d0
	add	-4,sp
	call	fw_mode_k,[d2,d3,a2,a3],24
	add	4,sp
	rets

_drv_fwrite:
	mov	d0,a0
	mov	d1,d0
	mov	(12,sp),d1
	mov	(16,sp),a1
	add	-4,sp
	call	f_fwrite,[d2,d3,a2,a3],24
	add	4,sp
	rets

_drv_fclose:
	mov	d0,a0
	add	-4,sp
	call	f_fclose,[d2,a2,a3],16
	add	4,sp
	rets

# Files of a folder (the firmware's findfirst/findnext/findclose, as its play_rom_chk_bgm uses them): d0 mask, d1 entry
_drv_findfirst:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	f_findfirst,[d2,a2,a3],32
	add	4,sp
	rets

# d0 handle, d1 entry
_drv_findnext:
	mov	d1,a0
	add	-4,sp
	call	f_findnext,[d2,a2,a3],16
	add	4,sp
	rets

# d0 handle
_drv_findclose:
	add	-4,sp
	call	f_findclose,[d2,a2],12
	add	4,sp
	rets

# Data cache of this CPU, range: d0 address, d1 length -> d0 0. The firmware function disables interrupts itself, drops the
# lines of the first and the second level without writing them back (0x608442e6), and for a cached address also discards
# this CPU's whole bus buffer (bit 0 of 0x98100000 + 0x400 * CPU): debug build's fw_cache_inv only, see drv_dcache_inv
_drv_dcache_inv_fw:
	add	-4,sp
	call	f_dcache_inv,[d2,d3,a2,a3],28
	add	4,sp
	rets

# Data cache of this CPU, range: d0 address, d1 length -> d0 0, -1 at the address 0. The firmware function disables
# interrupts itself, writes the lines of the range back, drains this CPU's bus buffer (bit 4 of 0x98100000 + 0x400 * CPU,
# the drain of every CPU's start and of the firmware's whole-cache routine) and drops the lines (0x60844232). Unlike
# 0x608442e6 it never discards the bus buffer (bit 0), which may still hold this CPU's writes on their way to memory
_drv_dcache_wbinv_fw:
	add	-4,sp
	call	f_dcache_wbinv,[d2,d3,a2,a3],32
	add	4,sp
	rets

# RTOS event flag through the firmware wrappers (conventions from the call sites
# 0x6005ff07 and 0x6005ff89). acre_Event1: a0 name, d0 attribute, d1 initial pattern -> d0 the flag id (negative: error)
_drv_ev_create:
	mov	d0,a0
	mov	4,d0
	clr	d1
	add	-4,sp
	call	f_ev_create,[d2,d3,a2,a3],36
	add	4,sp
	exth	d0
	rets

# OlyEvWt: d0 id, d1 pattern, a0 -> the pattern seen, a1 1 (any bit), (4,sp) timeout in ms -> d0 0, or an error/timeout code.
# Our frame: (0,sp) the slot call writes its return address to, (4,sp) the timeout, (8,sp) the result word
_drv_ev_wait:
	add	-12,sp
	mov	d1,(4,sp)
	exth	d0
	mov	1,d1
	mov	sp,a0
	add	8,a0
	mov	1,a1
	call	f_ev_wait,[d2,d3,a2,a3],52
	add	12,sp
	rets

# OlyEvSt: d0 id, d1 bits to set
_drv_ev_set:
	exth	d0
	mov	1,d1
	add	-4,sp
	call	f_ev_set,[d2,d3,a2],40
	add	4,sp
	rets

# OlyEvCl: d0 id, d1 the mask that stays (ITRON clr_flg: pattern &= d1)
_drv_ev_clear:
	exth	d0
	mov	-2,d1
	add	-4,sp
	call	f_ev_clear,[d2,d3,a2],28
	add	4,sp
	rets

# mkdir: a0 path, d0 0 (as the firmware's own calls, e.g. 0x606a783e) -> d0. exists: a0 path -> d0, not 0 if it is there
# (the firmware calls it before mkdir: 0x601100e6, 0x6019ea4f). 
_drv_mkdir:
	mov	d0,a0
	clr	d0
	add	-4,sp
	call	f_mkdir,[d2,a2,a3],28
	add	4,sp
	rets

_drv_exists:
	mov	d0,a0
	add	-4,sp
	call	f_exists,[],8
	add	4,sp
	rets

# remove: a0 path -> d0
_drv_remove:
	mov	d0,a0
	add	-4,sp
	call	f_remove,[d2,a2,a3],24
	add	4,sp
	rets

# The camera clock's date and time, as the file system stamps files (0x606b9746: call 0x60111291,[],4 with a0 a buffer on
# its stack): u16 year, bytes month, day, hour, minute, second, hundredths; the clock code also reads the half-word at +8
# (0x600725cd), so the buffer is 16 bytes
_drv_date:
	mov	d0,a0
	add	-4,sp
	call	f_date,[],4
	add	4,sp
	rets

# fseek from the start: the firmware numbers the origins its own way, 2 is "from the start"
_drv_fseek:
	mov	d0,a0
	mov	d1,d0
	mov	2,d1
	add	-4,sp
	call	f_fseek,[d2,d3,a2,a3],20
	add	4,sp
	rets

_drv_ftell:
	mov	d0,a0
	add	-4,sp
	call	f_ftell,[d2,a2,a3],16
	add	4,sp
	rets

_drv_fflush:
	mov	d0,a0
	add	-4,sp
	call	f_fflush,[d2,a2,a3],16
	add	4,sp
	rets

_drv_sleep:
	add	-4,sp
	call	f_sleep,[d2],8
	add	4,sp
	rets

# scheap_phyalloc: size in d0, address in a0; scheap_phyfree: address in a0
_drv_fwheap_alloc:
	add	-4,sp
	call	f_phyalloc,[],4
	add	4,sp
	mov	a0,d0
	rets

_drv_fwheap_free:
	mov	d0,a0
	add	-4,sp
	call	f_phyfree,[],4
	add	4,sp
	rets

_drv_setting_read:
	add	-4,sp
	call	f_setting_read,[],4
	add	4,sp
	rets

# The state of a key, as the loader asks for OK (stub.s): d0 its code -> d0 0 held
	.global	_drv_key_up
_drv_key_up:
	add	-4,sp
	call	f_key_up,[d2,d3,a2,a3],24
	add	4,sp
	rets

# The settings server's write: d0 id, d1 value (nddrv.c alone)
	.global	_drv_setting_write
_drv_setting_write:
	add	-4,sp
	call	f_setting_write,[],4
	add	4,sp
	rets

# om5m2.settings (drv.c): d0 id, d1 value - the editors' setter, as the camera's own editors call it (a0 1)
	.global	_drv_setting_edit, _drv_setting_get
_drv_setting_edit:
	mov	1,a0
	add	-4,sp
	call	f_setting_edit,[d2,d3,a2,a3],20
	add	4,sp
	rets

# d0 id -> d0 value: the settings getter
_drv_setting_get:
	add	-4,sp
	call	f_setting_get,[],4
	add	4,sp
	rets

	.ifdef	OMK_DEBUG				# the test scenario's keys and events, the restart job, the reset, the USB hold
# API 0xD0002 (0x6032b57f): d0 the key's application event, d1 state (0 pressed, 1 released) -> d0 the API's answer (u16).
# Its callers use call ...,[d2,d3],16 (0x602f4b4a, 0x6085b565); it ends with ret [d2,d3],16
_drv_key_api:
	add	-4,sp
	call	f_key_api,[d2,d3],16
	add	4,sp
	rets

# 0x60130bd0: d0 a dial's id (UI_IN's) -> d0 its slot (u8, 255 - none); called as the PC command interpreter does
# (0x60cbf770: call ...,[d2,d3],8). 0x60130b43: d0 the id, d1 detents (s16, + forward, - back) into the dial's counters
# (0xa26de7d0 + 16 slot: +8 forward, +10 back), the key task woken (0x60cbf781: call ...,[d2,d3],16)
_drv_dial_slot:
	add	-4,sp
	call	f_dial_slot,[d2,d3],8
	add	4,sp
	rets

_drv_dial_step:
	add	-4,sp
	call	f_dial_step,[d2,d3],16
	add	4,sp
	rets

# 0x60046624: d0 an event, d1 its argument, into the application's event queue (call ...,[d2],8 as 0x61430813)
_drv_app_event:
	add	-4,sp
	call	f_app_event,[d2],8
	add	4,sp
	rets

# The hands-free restart (drv.c drv_restart_hfw). scheap_alloc 0x60023796: d0 size -> a0, the cached heap the job's
# deletion frees (0x6085947b -> 0x600237c8)
_drv_scheap_alloc:
	add	-4,sp
	call	f_scheap_alloc,[],4
	add	4,sp
	mov	a0,d0
	rets

# The CameraCommon object: 0x6089e157, no prologue, call ...,[],4 -> a0 (as 0x60d41224)
_drv_camera_common:
	add	-4,sp
	call	f_camera_common,[],4
	add	4,sp
	mov	a0,d0
	rets

# A job of the HFW callback executor whose callback is CameraCommon::shutDown: the job's constructor 0x608591a7 (no
# prologue, call ...,[d2,a2],20: a0 the memory, d0 -> +4, d1 -> +24, a1 -> +12 the callback, the caller's (4,sp) -> +8,
# (8,sp) -> +20) - as the factory reset makes its power-off job (0x6089ab75). The executor runs it with calls (+12),
# d0 = +4, d1 = +24, a0 = +8, a1 = +20: shutDown(mode 1, reason 11 reboot, CameraCommon, flag 0).
# d0 the memory (28 bytes of scheap), d1 CameraCommon -> d0 the job
_drv_hfw_job_off:
	add	-12,sp
	mov	d1,(4,sp)			# -> +8: the callback's a0, CameraCommon
	clr	d1
	mov	d1,(8,sp)			# -> +20: the callback's a1, flag 0
	mov	d0,a0
	mov	1,d0				# -> +4: the callback's d0, mode 1
	mov	11,d1				# -> +24: the callback's d1, reason 11 (reboot)
	mov	f_shutdown,a1			# -> +12: the callback
	call	f_hfw_job_new,[d2,a2],20
	add	12,sp
	mov	a0,d0
	rets

# The executor (OlyHfwCallbackManager, task HLS_CALLBACK): 0x60858d8e, no prologue, call ...,[],4 -> a0
_drv_hfw_executor:
	add	-4,sp
	call	f_hfw_executor,[],4
	add	4,sp
	mov	a0,d0
	rets

# Post a job: 0x60858e51, no prologue, call ...,[d2,d3,a2,a3],28; d0 0 (add, no replace), a0 the executor, a1 the job.
# d0 the executor, d1 the job
_drv_hfw_post:
	mov	d0,a0
	mov	d1,a1
	clr	d0
	add	-4,sp
	call	f_hfw_post,[d2,d3,a2,a3],28
	add	4,sp
	rets

# The firmware's reset on request 0x60058ae0 (retf [],0): d0 the cause into (0x8ff000b0), the inter-CPU interrupt of CPU 0;
# its handler stops feeding the watchdog, which resets the camera about 1 s later
_drv_fw_reset:
	add	-4,sp
	call	f_reset_request,[],0
	add	4,sp
	rets

# checkPcMode 0x60d1552f at 0x60d15549, right after it read the USB choice (d0 = (0x621bcb1c), getter 0x60d079e2): C may
# change the word d0 is kept in (drv_usb_filter(&d0)); every other register and psw are kept. Then the displaced
# instructions, which write to (8,sp): sp is the original again there. The pattern of _drv_tramp_alloc
_drv_tramp_usb:
	add	-8,sp
	mov	d0,(0,sp)
	mov	a0,(4,sp)
	mov	sp,a0
	mov	a0,d0
	mov	(4,a0),a0
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d1
	add	-4,sp
	mov	d1,(sp)
	add	-32,sp
	call	_drv_usb_filter,[],0
	add	32,sp
	mov	(sp),d1
	add	4,sp
	mov	d1,psw
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(0,sp),d0
	add	8,sp
	.byte	0x82,0x3c,0x20,0x08,0x6c	# displaced: mov d0,d2; mov sp,a0; add 8,a0; mov d3,(a0)
	jmp	usb_back
	.endif

_drv_lock:
	clr	d0
	add	-4,sp
	call	f_lock,[d2],8
	add	4,sp
	rets

_drv_unlock:
	add	-4,sp
	call	f_unlock,[d2],8
	add	4,sp
	rets

_drv_cpu:
	movhu	(0x8050),d0
	rets

_drv_ticks:
	mov	(0x9890014c),d1
	mov	0x3fffffff,d0
	sub	d1,d0
	rets

# ---------------------------------------------------------------------------------------------------------------
# Event hooks. The mechanism was verified on the camera in core 0.11.
# Hook registers for C (hook_regs in drv.c): d0, d1, a0, a1, the stack argument (4,sp) on entry, the result.

# Entry of availability handler 111 0x602d7964: the firmware asks whether a mode (a1) is allowed. The whole function
# is executed by C: module handlers and, through the chain, the original via _drv_orig_pm. Result in d0, return to the caller.
_drv_tramp_pm:
	add	-24,sp
	mov	d0,(0,sp)
	mov	d1,(4,sp)
	mov	a0,(8,sp)
	mov	a1,(12,sp)
	mov	(28,sp),d0			# caller's argument: (4,sp) on entry
	mov	d0,(16,sp)
	mov	sp,a0				# &hook_regs: sp can only be copied into an address register
	mov	a0,d0
	mov	(8,a0),a0			# original a0: movm will save it
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d1
	add	-4,sp
	mov	d1,(sp)
	add	-32,sp
	call	_drv_hook_pm,[],0
	add	32,sp
	mov	(sp),d1
	add	4,sp
	mov	d1,psw
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(20,sp),d0			# result
	add	24,sp
	rets

# Original function 0x602d7964 by hook_regs (d0 from C): the same registers and stack argument as the firmware caller had
_drv_orig_pm:
	movm	[d2,d3,a2,a3],(sp)
	mov	d0,a2
	add	-8,sp				# (sp) is the return address written by calls; (4,sp) is the argument
	mov	(16,a2),d0
	mov	d0,(4,sp)
	mov	(0,a2),d0
	mov	(4,a2),d1
	mov	(8,a2),a0
	mov	(12,a2),a1
	calls	orig_pm_body
	add	8,sp
	movm	(sp),[d2,d3,a2,a3]
	rets
orig_pm_body:
	.byte	0xcf,0x80,0xf8,0xfe,0xfc	# displaced: movm [d2],(sp); add -4,sp
	jmp	pm_back

# Entry of API function 0x80001 0x60323a64 (accompanies S1): notification only, then the original continues
_drv_tramp_s1:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d0
	add	-4,sp
	mov	d0,(sp)
	add	-32,sp
	call	_drv_hook_s1,[],0
	add	32,sp
	mov	(sp),d0
	add	4,sp
	mov	d0,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xfc,0xcc,0x01,0x00,0x08,0x00	# displaced: mov 0x80001,d0
	jmp	s1_back

# ---------------------------------------------------------------------------------------------------------------
# Power hooks: drv_hook_power(kind, arg) with every register and psw kept, then the displaced
# instructions and a jump back. arg: the firmware register named in each hook. The gates may sleep in C (dly_tsk).
	.macro	POWER_HOOK kind, arg
	movm	[d2,d3,a2,a3,other],(sp)
	.ifnc	\arg,d1			# mov d1,d1 does not exist: its encoding is mov imm8,d1
	mov	\arg,d1
	.endif
	mov	psw,d0
	add	-4,sp
	mov	d0,(sp)
	add	-32,sp
	mov	\kind,d0
	call	_drv_hook_power,[],0
	add	32,sp
	mov	(sp),d0
	add	4,sp
	mov	d0,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.endm

# CameraCommon::shutDown 0x6089e774: every power-off through the application, d1 - reason
_drv_tramp_off:
	POWER_HOOK 1, d1
	.byte	0xcf,0xf0,0xf8,0xfe,0xe4	# displaced: movm [d2,d3,a2,a3],(sp); add -28,sp
	jmp	off_back

# 0x601b3267: the card is about to be unmounted (message 53 to the file system task); gate
_drv_tramp_card:
	POWER_HOOK 2, d0
	.byte	0xfc,0xdc,0xc9,0x0a,0x21,0x60	# displaced: mov 0x60210ac9,a0
	jmp	card_back

# CameraCommon::startSleep 0x6089e863: sleep is being prepared
_drv_tramp_sleep:
	POWER_HOOK 3, d0
	.byte	0xcf,0xa0,0xf8,0xfe,0xf8	# displaced: movm [d2,a2],(sp); add -8,sp
	jmp	sleep_back

# API 0xC0001 0x60325f80: the sleep task takes over, the card loses power; gate. d0 - sleep length, ms
_drv_tramp_gate:
	POWER_HOOK 4, d0
	.byte	0x82,0xfc,0xcc,0x01,0x00,0x0c,0x00	# displaced: mov d0,d2; mov 0xc0001,d0
	jmp	gate_back

# 0x60898419 in sleepForSystem: API 0xC0001 returned, d2 - its result
_drv_tramp_wake:
	POWER_HOOK 5, d2
	.byte	0x00,0x42,0x14,0x8f,0x23	# displaced: clr d0; mov d0,(20,sp); mov 35,d3
	jmp	wake_back

# ---------------------------------------------------------------------------------------------------------------
# Picture profiles, pictprof.c. 

# Shooting parameter reader 0x602c8139 at 0x602c8ad6: d3 = S. drv_take_filter(S) with every register and psw kept
_drv_tramp_take:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d0
	add	-4,sp
	mov	d0,(sp)
	add	-32,sp
	mov	d3,d0
	call	_drv_take_filter,[],0
	add	32,sp
	mov	(sp),d0
	add	4,sp
	mov	d0,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0x26,0x32,0x73,0xf1,0x6e	# displaced: mov 29490,a2; add d3,a2
	jmp	take_back

# UI settings object, method +8 (called with calls): d0 id, a1 where. The original first, then drv_ui_read_fix(id, where,
# return address) if it succeeded (d0 = 0). The original takes no stack arguments (checked in the emulator)
_drv_ui_read:
	movm	[d2,d3,a2,a3],(sp)
	add	-12,sp				# (0,sp) the slot calls writes to, (4,sp) a0, (8,sp) d1; return address at (28,sp)
	mov	d0,d2
	mov	a1,a2
	mov	a0,(4,sp)
	mov	d1,(8,sp)
	mov	(28,sp),d1			# who reads: the picture mode screen's reads of effective ids go to the profile's cells
	add	-32,sp
	call	_drv_ui_read_id,[],0
	add	32,sp
	mov	(4,sp),a0
	mov	(8,sp),d1
	mov	a2,a1
	mov	orig_ui_read,a3
	calls	(a3)
	mov	d0,d3
	cmp	0,d3
	bne	1f
	mov	d2,d0
	exthu	d0
	mov	a2,d1
	add	-32,sp
	mov	(60,sp),a0			# argument 3: who reads (the return address, now at 28 + 32)
	mov	a0,(12,sp)
	call	_drv_ui_read_fix,[],0
	add	32,sp
1:	mov	d3,d0
	ret	[d2,d3,a2,a3],28

# Method +0: d0 id, d1 kind (0 - a value), a1 value. For kind 0 the value goes through drv_ui_write_fix(id, value); then the
# original is called (not jumped to: it takes no stack arguments) and, after it returned, drv_ui_after_write()
# rebuilds the picture mode if the profile changed. Frame: 16 saved + 24 locals, the result at (20,sp). First of all
# drv_ui_swallow(id, kind, value): 1 - the film look's dial cells, the write is not done and reported done (d0 = 0)
_drv_ui_write:
	movm	[d2,d3,a2,a3],(sp)
	add	-24,sp
	mov	d0,(4,sp)
	mov	d1,(8,sp)
	mov	a0,(12,sp)
	mov	a1,(16,sp)
	add	-32,sp
	mov	a1,(12,sp)			# argument 3: the value
	call	_drv_ui_swallow,[],0
	add	32,sp
	cmp	0,d0
	beq	2f
	clr	d0
	ret	[d2,d3,a2,a3],40
2:	mov	(4,sp),d0
	mov	(8,sp),d1
	add	-32,sp
	call	_drv_ui_write_id,[],0		# the H&S screen with a profile: its tone cells (decision R7)
	add	32,sp
	mov	d0,(4,sp)
	mov	(8,sp),d1
	mov	(16,sp),a1
	cmp	0,d1
	bne	1f
	exthu	d0
	mov	a1,d1
	add	-32,sp
	call	_drv_ui_write_fix,[],0
	add	32,sp
	mov	d0,(16,sp)
1:	mov	(4,sp),d0
	mov	(8,sp),d1
	mov	(12,sp),a0
	mov	(16,sp),a1
	mov	orig_ui_write,a3
	calls	(a3)
	mov	d0,(20,sp)
	add	-32,sp
	call	_drv_ui_after_write,[],0
	add	32,sp
	mov	(20,sp),d0
	ret	[d2,d3,a2,a3],40

# The UI settings object's write +0 for the driver (pictprof.c item_now_store): d0 id, d1 value -> d0 the method's answer
# (0 - written), -1 no object. The object is the word its getter 0x608eedd3 reads (0x61e44380, made once at start); its
# method +0 is the table's first word, our _drv_ui_write: the write goes through drv_ui_write_fix as the UI's own. Called
# as the UI calls it (calls, d1 kind 0, a1 the value, a0 the object). GUI task only
_drv_ui_set:
	movm	[d2,d3,a2,a3],(sp)
	add	-8,sp				# (sp) is the return address written by calls
	mov	d1,a1
	mov	(0x61e44380),a0
	cmp	0,a0
	beq	1f
	mov	(a0),a2
	mov	(a2),a2
	clr	d1
	calls	(a2)
	bra	2f
1:	mov	-1,d0
2:	add	8,sp
	movm	(sp),[d2,d3,a2,a3]
	rets

# Method +4: d0 id, a1 value; always a value. Same as +0
_drv_ui_write4:
	movm	[d2,d3,a2,a3],(sp)
	add	-24,sp
	mov	d0,(4,sp)
	mov	d1,(8,sp)
	mov	a0,(12,sp)
	mov	a1,(16,sp)
	add	-32,sp
	mov	a1,(12,sp)			# argument 3: the value; kind 0
	clr	d1
	call	_drv_ui_swallow,[],0
	add	32,sp
	cmp	0,d0
	beq	2f
	clr	d0
	ret	[d2,d3,a2,a3],40
2:	mov	(4,sp),d0
	add	-32,sp
	call	_drv_ui_write_id,[],0
	add	32,sp
	mov	d0,(4,sp)
	mov	(16,sp),a1
	exthu	d0
	mov	a1,d1
	add	-32,sp
	call	_drv_ui_write_fix,[],0
	add	32,sp
	mov	d0,(16,sp)
	mov	(4,sp),d0
	mov	(8,sp),d1
	mov	(12,sp),a0
	mov	(16,sp),a1
	mov	orig_ui_write4,a3
	calls	(a3)
	mov	d0,(20,sp)
	add	-32,sp
	call	_drv_ui_after_write,[],0
	add	32,sp
	mov	(20,sp),d0
	ret	[d2,d3,a2,a3],40

# Availability handler of 111 (called with calls, a1 = mode): profile modes 54..59 are allowed (0), others - the original
_drv_ui_avail:
	mov	a1,d1
	exthu	d1
	add	-54,d1
	cmp	6,d1
	bcc	1f
	clr	d0
	rets
1:	jmp	orig_avail

# Allocator setup 0x60426675: d0 = raw 111 just read. drv_alloc_filter(&d0) may change it; every other register and psw are
# kept. The word at (0,sp) carries d0 in and out; a0 is saved at (4,sp) only to make the pointer
_drv_tramp_alloc:
	add	-8,sp
	mov	d0,(0,sp)
	mov	a0,(4,sp)
	mov	sp,a0
	mov	a0,d0
	mov	(4,a0),a0
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d1
	add	-4,sp
	mov	d1,(sp)
	add	-32,sp
	call	_drv_alloc_filter,[],0
	add	32,sp
	mov	(sp),d1
	add	4,sp
	mov	d1,psw
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(0,sp),d0
	add	8,sp
	.byte	0x83,0xfc,0xcc,0x91,0xd1,0x00,0x00	# displaced: mov d0,d3; mov 53649,d0
	jmp	alloc_back

# Live view (6.3) and pictprof.c (LVR, LVA). They may run on CPU 2: no C, no stack,
# only drv_lv_shared through its uncached alias (offsets as LV_* in pictprof.c).
#
# LVR replaces the leaf 0x6034f966 (mov (0xa26eca5c),a0; movbu (a0),d0; retf [],0): the same result, except that Natural (2)
# becomes LV_MODE while it is not 0. Only d0 and a0 change, as in the original; retf returns through mdr, untouched
_drv_tramp_lvr:
	mov	(0xa26eca5c),a0
	movbu	(a0),d0
	cmp	2,d0
	bne	1f
	mov	_drv_lv_shared+0x40000000,a0
	movbu	(4,a0),d0
	cmp	0,d0
	beq	2f
	mov	(52,a0),d0			# LV_READS
	inc	d0
	mov	d0,(52,a0)
	movbu	(4,a0),d0			# LV_MODE again (d0 held the counter): the core task may have cleared it
	cmp	0,d0				# since the check above - then Natural, never mode 0
	beq	2f
	retf	[],0
2:	mov	2,d0
1:	retf	[],0

# The copy of LVA: the block's values into the context's parameter block. a0 the block, a1 the context; d0 changes
	.macro	LVA_COPY
	clr	d0
	movbu	d0,(752,a1)			# saturation 0
	movbu	d0,(754,a1)			# gradation 0, Normal (GRADATION_NORMAL, profshot.h): 1 is High Key, whose
					# fixed curve leaves the contrast out
	movbu	(6,a0),d0
	movbu	d0,(753,a1)
	movbu	(7,a0),d0
	movbu	d0,(756,a1)
	movbu	(8,a0),d0
	movbu	d0,(734,a1)
	movbu	(8,a0),d0
	movbu	d0,(263,a1)
	movbu	(9,a0),d0
	movbu	d0,(735,a1)
	movbu	(9,a0),d0
	movbu	d0,(264,a1)
	movbu	(10,a0),d0
	movbu	d0,(705,a1)
	movbu	(11,a0),d0
	movbu	d0,(730,a1)
	movbu	(12,a0),d0
	movbu	d0,(731,a1)
	movbu	(13,a0),d0
	movbu	d0,(732,a1)
	movbu	(14,a0),d0
	movbu	d0,(733,a1)
	movbu	(15,a0),d0
	movbu	d0,(792,a1)
	movbu	(16,a0),d0
	movbu	d0,(793,a1)
	movbu	(17,a0),d0
	movbu	d0,(794,a1)
	movhu	(20,a0),d0
	movhu	d0,(706,a1)
	movhu	(22,a0),d0
	movhu	d0,(708,a1)
	movhu	(24,a0),d0
	movhu	d0,(710,a1)
	movhu	(26,a0),d0
	movhu	d0,(712,a1)
	movhu	(28,a0),d0
	movhu	d0,(714,a1)
	movhu	(30,a0),d0
	movhu	d0,(716,a1)
	movhu	(32,a0),d0
	movhu	d0,(718,a1)
	movhu	(34,a0),d0
	movhu	d0,(720,a1)
	movhu	(36,a0),d0
	movhu	d0,(722,a1)
	movhu	(38,a0),d0
	movhu	d0,(724,a1)
	movhu	(40,a0),d0
	movhu	d0,(726,a1)
	movhu	(42,a0),d0
	movhu	d0,(728,a1)
	.endm

# LVA at 0x6033e131, after the context's parameter block was filled: A at (12,sp). d0, d1, a0, a1 are dead here (the displaced
# instructions load a0, a1, d0 next; the callee after them overwrites d1). Copy only when A+260 is our LV_MODE and the block
# is not being written (LV_SEQ even). LV_SEQ is read again after the copy: if the core task wrote the block meanwhile, the
# copy may mix two sets, and it is made once more (no loop: this is a firmware task on any CPU; a second change within
# the copy leaves a mixed set until the next frame, as before)
_drv_tramp_lva:
	mov	(12,sp),a1
	cmp	0,a1
	beq	9f
	mov	_drv_lv_shared+0x40000000,a0
	movbu	(4,a0),d1
	cmp	0,d1
	beq	9f
	movbu	(260,a1),d0
	cmp	d1,d0
	bne	9f
	mov	(0,a0),d1
	btst	1,d1
	bne	9f
	LVA_COPY
	mov	(0,a0),d0			# LV_SEQ again: did the core task write the block during the copy?
	cmp	d1,d0
	beq	8f
# once more, whatever LV_SEQ is now: the newer values; the next frame copies again
	LVA_COPY
8:	mov	(56,a0),d0			# LV_APPLIED
	inc	d0
	mov	d0,(56,a0)
9:	.byte	0x5c,0x08,0x5d,0x04,0xfa,0x40,0x81,0x00	# displaced: mov (8,sp),a0; mov (4,sp),a1; movbu (129,a0),d0
	jmp	lva_back

# The stock callback of 111 (calls convention, no arguments, keeps d2, d3, a2, a3), from C in the GUI task.
# calls writes its return address to (sp): the thunk keeps its own slot
_drv_fw_mode_changed:
	add	-4,sp
	mov	f_mode_changed,a0
	calls	(a0)
	add	4,sp
	rets

# The colour profile column of the editor (pictprof.c): jumped to from the firmware's column function in place of its label
# 0x60e376c3, with its frame as it is: our list of five, then the firmware's common part
_drv_column_color:
	mov	_drv_color_column,a3
	mov	5,d0
	jmp	column_back

# The film look's column (pictprof.c), in place of the slot's label: drv_look_column() gives {count, items}. At the label the
# column function keeps nothing in d0, d1, a0, a1, a2 (the common part loads them first); a3 and d0 are its list and count
_drv_column_look:
	add	-32,sp
	call	_drv_look_column,[],0
	add	32,sp
	mov	d0,a3
	mov	(a3),d0
	inc4	a3
	jmp	column_back

# Monochrome filter matrix handlers (pictprof.c): jumped to from the lookup 0x603e4f7f like its own "mov matrix,a0; retf";
# the matrix through the uncached alias
_drv_mf0:
	mov	_drv_mf_shared+0x40000000+0,a0
	retf	[],0
_drv_mf1:
	mov	_drv_mf_shared+0x40000000+18,a0
	retf	[],0
_drv_mf2:
	mov	_drv_mf_shared+0x40000000+36,a0
	retf	[],0
_drv_mf3:
	mov	_drv_mf_shared+0x40000000+54,a0
	retf	[],0
_drv_mf4:
	mov	_drv_mf_shared+0x40000000+72,a0
	retf	[],0
_drv_mf5:
	mov	_drv_mf_shared+0x40000000+90,a0
	retf	[],0
_drv_mf6:
	mov	_drv_mf_shared+0x40000000+108,a0
	retf	[],0
_drv_mf7:
	mov	_drv_mf_shared+0x40000000+126,a0
	retf	[],0


# The end of an editor item's trampoline, after the item's handler and its values (C, in the 32 bytes of frame; d0 the
# hint's kind, hint.h): the hint by its one path, drv_hint_show(a3 the panel, kind) - the panel's +4278+8 and +9, the
# picture word (editor.c) -, then the "background" of the Color Creator item 0x60e4ab68..0x60e4ab7f (panel+4278+10 =
# 0xfff8, +12 = 1, panel+17 = 1), so the GUI frame orders the Color Creator drawing for this item too
	.macro	ITEM_HINT
	mov	d0,d1				# the hint's kind
	mov	a3,d0				# the panel (a3 is kept by C)
	call	_drv_hint_show,[],0
	add	32,sp
	mov	4278,a0
	add	a3,a0
	mov	0xfff8,d0
	movhu	d0,(10,a0)
	mov	1,d0
	movbu	d0,(12,a0)
	movbu	d0,(17,a3)
	jmp	item_back
	.endm

# Graphic profile editors (editor.c). drv_edp_shared, through the
# uncached alias only: +0 the item handler calls, +4 the Color Creator renderer calls, +8 the CPU of the last renderer call,
# +16 the mode (0 - the native ring).
# Item Color/Level 5373: jumped to by the item dispatcher's jmp (a1) at 0x60e49e03 in place of its stub 0x60e49e3a (a3 the
# panel): the item's own handler as the stub calls it, the values for the drawing (drv_edp_level, GUI task: the Reset
# hint when they differ from the reset ones, as the Color Creator handler 0x60e4ac1d..0x60e4ac4c sets it), then
# ITEM_HINT: the hint and the Color Creator item's "background"
_drv_item_level:
	mov	a3,a0
	mov	a0,a1
	call	item_level_fw,[d2,d3,a2,a3],44
	add	-32,sp
	call	_drv_edp_level,[],0		# a3 is kept by C
	ITEM_HINT

# Item Color/Vivid 5374, in place of its stub 0x60e49e31: as Color/Level, with its own handler and values
_drv_item_vivid:
	mov	a3,a0
	mov	a0,a1
	call	item_vivid_fw,[d2,d3,a2,a3],68
	add	-32,sp
	call	_drv_edp_vivid,[],0
	ITEM_HINT

# Item tone curve 5375, in place of its stub 0x60e49e43 (call 0x60e4b018,[],4): as Color/Level
_drv_item_curve:
	mov	a3,a0
	mov	a0,a1
	call	item_curve_fw,[],4
	add	-32,sp
	call	_drv_edp_curve,[],0
	ITEM_HINT

# Item Color Creator 5029, in place of its stub 0x60e49e1f: our mode off and the stock dial labels (drv_edp_cc), so its own
# ring is drawn; then the stub. The stub uses a3 (kept by C) and writes a0, a1 first
_drv_item_cc:
	add	-32,sp
	call	_drv_edp_cc,[],0		# d0 = 1: the film look's item (a3 is kept by C)
	add	32,sp
	cmp	0,d0
	bne	1f
	jmp	item_cc_fw
1:	mov	a3,a0				# as the branch 0x60e49e1f: the item's handler, then the dispatcher's end
	mov	a0,a1
	call	item_cc_handler,[d2,d3,a2,a3],44
	add	-32,sp
	call	_drv_edp_cc_hint,[],0		# d0: the favourites' hint (Add, Added, Full) or none - no "Reset OK
	mov	d0,d1				# Hold" and no button: the look has nothing to reset (the handler sets
	mov	a3,d0				# them from 615/616)
	call	_drv_hint_show,[],0
	add	32,sp
	mov	4278,a0
	add	a3,a0
	clr	d0
	movhu	d0,(2,a0)			# the rear dial's value text ("+-0", widget 0x3dc): empty
	jmp	item_back

# Item 111, the picture mode strip, in place of its stub 0x60e49e05 (a3 the panel): as the stub - its byte store into the
# dispatcher's object, the strip's handler - then drv_edp_strip (editor.c, core.draw): 1 - a drawing is published
# (2 - a full-screen one: then drv_edp_osd leaves the screen's own controls out of this panel update; 3 - none,
# the screen on its way to shooting after a full one: the controls left out, the background as the handler left it):
# the panel gets the Color Creator background as the editor items give it (no Reset hint), so the GUI orders the drawing
# here too; 0 - the background as the handler left it
_drv_item_strip:
	mov	(8,sp),a0
	mov	1,d0
	movbu	d0,(244,a0)
	mov	a3,a0
	mov	a0,a1
	call	item_strip_fw,[d2,d3,a2,a3],88
	add	-32,sp
	call	_drv_edp_strip,[],0		# a3 is kept by C
	add	32,sp
	cmp	3,d0				# 3: on the way to shooting after a full drawing - only the controls left out
	beq	2f
	cmp	0,d0
	beq	1f
	mov	d0,d1
	mov	4278,a0
	add	a3,a0
	clr	d0
	movbu	d0,(8,a0)
	movbu	d0,(9,a0)
	mov	0xfff8,d0
	movhu	d0,(10,a0)
	mov	1,d0
	movbu	d0,(12,a0)
	movbu	d0,(17,a3)
	cmp	2,d1				# a full drawing - the screen's own controls left out of this update
	bne	1f
2:	mov	a3,d0
	add	-32,sp
	call	_drv_edp_osd,[],0
	add	32,sp
1:	jmp	item_back

# Entry of the renderer's kind-7 case 0x60ccfaa7 (C3D_MAIN, CPU 1; message 10; a0 the 4 bytes of data, the caller made the
# frame with call ...,[d2,d3,a2,a3],52). The camera's own full-screen kind: a module's full-screen drawing is started as it
# (editor.c). drv_edp_draw_full returns 1 when it drew ours: return as that renderer does (its ret at 0x60ccfb76);
# 0 - the native code (the 7 displaced bytes: mov a0,a3; mov 0x60f58114,a1). a2 is kept by C
_drv_tramp_c3d7:
	mov	a0,a2
	add	-32,sp
	call	_drv_edp_draw_full,[],0
	add	32,sp
	cmp	0,d0
	beq	1f
	ret	[d2,d3,a2,a3],52
1:	mov	a2,a0
	mov	a0,a3
	mov	0x60f58114,a1
	jmp	c3d7_back

# The panel's layout 0x60dad4eb at 0x60dad513 (GUI task, CPU 0), a1 the published block 0x115: child 6, the editor's
# dial hints ("Color", "Vivid" at the upper right), is shown from byte 1. drv_edp_osd keeps that byte while a full
# drawing is up (with bytes 1 and 2 both 0 the panel drops the background the drawing is on, 0x60dad4c5) and blanks the
# rest, byte 0 (the column) included. With our full drawing up (EDP_FULL) and the column out, the hints stay hidden too.
# Leaves d0 and the flags as the displaced movbu and cmp would for the branch at 0x60dad518: Z - hidden
_drv_tramp_hint:
	movbu	(1,a1),d0
	cmp	0,d0
	beq	1f
	movbu	(a1),d0
	cmp	0,d0
	bne	2f
	mov	(_drv_edp_shared+0x40000000+140),d0	# EDP_FULL (editor.c), past the cache
	cmp	0,d0
	beq	2f
	clr	d0
	jmp	hint_back
2:	mov	1,d0
	cmp	0,d0
1:	jmp	hint_back

# Entry of the Color Creator renderer 0x60ccf4f7 (C3D_MAIN, CPU 1; a0 the 4 bytes of data, the caller made the frame with
# call ...,[d2,d3,a2,a3],212). d0, d1, a1 are written there before they are read; d2..a3 are saved by that call. drv_edp_draw
# (editor.c) draws our editor and returns 1: then return as the renderer does; 0 - the native code (the 7 displaced bytes).
# Code of the core image (loaded past the cache) and the uncached alias only: no core variable is touched on CPU 1
_drv_tramp_c3d:
	mov	_drv_edp_shared+0x40000000,a1
	mov	(4,a1),d0
	inc	d0
	mov	d0,(4,a1)
	movhu	(0x8050),d0			# the CPU, as drv_cpu reads it
	mov	d0,(8,a1)
	mov	a0,a2
	add	-32,sp
	call	_drv_edp_draw,[],0
	add	32,sp
	cmp	0,d0
	beq	1f
	ret	[d2,d3,a2,a3],212
1:	mov	a2,a0
	mov	0x60f580a8,a1
	jmp	c3d_back

# OpenVG 1.1 of the firmware (editor.c, CPU 1). Direct entries (past the movm/add of the table entry) with
# the registers and frames of the firmware's own call sites; pointers go to a0/a1 first. The addresses are in fw.ld
_drv_vg_create_path:				# (format, type, scale, bias, seg_hint, coord_hint, caps): d0, d1, a0, a1, (4..12,sp)
	add	-16,sp
	mov	(36,sp),a0
	mov	a0,(4,sp)
	mov	(40,sp),a0
	mov	a0,(8,sp)
	mov	(44,sp),a0
	mov	a0,(12,sp)
	mov	(28,sp),a0
	mov	(32,sp),a1
	call	vg_create_path,[d2,d3,a2,a3],36
	add	16,sp
	rets

_drv_vg_clear_path:				# (path, caps)
	add	-4,sp
	call	vg_clear_path,[d2,d3],12
	add	4,sp
	rets

_drv_vg_append:					# (path, nseg, *seg, *data): d0, d1, a0, a1
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	vg_append,[d2,d3,a2,a3],28
	add	4,sp
	rets

_drv_vg_draw_path:				# (path, modes)
	add	-4,sp
	call	vg_draw_path,[d2,d3,a2,a3],32
	add	4,sp
	rets

_drv_vg_destroy_path:
	add	-4,sp
	call	vg_destroy_path,[d2],8
	add	4,sp
	rets

_drv_vg_create_paint:
	add	-4,sp
	call	vg_create_paint,[],4
	add	4,sp
	rets

_drv_vg_set_color:				# (paint, rgba)
	add	-4,sp
	call	vg_set_color,[d2,d3],12
	add	4,sp
	rets

_drv_vg_set_paint:				# (paint, modes)
	add	-4,sp
	call	vg_set_paint,[d2,d3],12
	add	4,sp
	rets

_drv_vg_destroy_paint:
	add	-4,sp
	call	vg_destroy_paint,[d2],8
	add	4,sp
	rets

_drv_vg_seti:					# (type, value)
	add	-4,sp
	call	vg_seti,[d2,d3],12
	add	4,sp
	rets

_drv_vg_setfv:					# (type, count, *values): d0, d1, a0
	mov	(12,sp),a0
	add	-4,sp
	call	vg_setfv,[d2,d3,a2],16
	add	4,sp
	rets

_drv_vg_setf:					# (type, value bits)
	add	-4,sp
	call	vg_setf,[d2,d3],12
	add	4,sp
	rets

_drv_vg_load_identity:
	add	-4,sp
	call	vg_load_identity,[],4
	add	4,sp
	rets

_drv_vg_clear:					# (x, y, w, h): d0, d1, a0, a1
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	vg_clear,[d2,d3,a2,a3],28
	add	4,sp
	rets

_drv_c3d_swap:					# the renderer's eglSwapBuffers of its display and surface (0x625b4744, 0x625b4750)
	add	-4,sp
	call	c3d_swap,[],4
	add	4,sp
	rets

# Loading profiles from outside (import.c). All of it was seen on CPU 0 only (USB tasks, the application task for the
# parse), where the C code and the ID search below may use core variables (cached memory of CPU 0). On another CPU
# they are not touched: the stock path (the check in _drv_tramp_imp_id, drv_cpu() in drv_imp_name and drv_imp_apply).
	.equ	IMP_N, 88
	.global	_drv_h970b, _drv_tramp_imp_id, _drv_tramp_imp_name, _drv_tramp_imp_apply, _drv_imp_put

# PTP 0x970B GetSupportedMySetFunction, answered with p1 = 3, as by a camera that supports the profile load: a0 the
# request, a1 the response, as the stock handler of 0x9701 (0x614be879). Workspace offers the profile load only with p1 & 3
_drv_h970b:
	movhu	(a0),d0
	movhu	d0,(0xa2645014)
	mov	1,d0
	mov	d0,(12,a1)
	mov	0x2001,d0
	movhu	d0,(a1)
	mov	3,d0
	mov	d0,(16,a1)
	clr	d0
	retf	[],0

# ID -> table B entry 0x6160a694, at its entry (called with call ...,[d2,d3],8 - it ends with retf [d2,d3],8; d0 the ID;
# d1..d3, a0, a1 are written by it first). Called from the value parse of a load (return address 0x6160a850 in mdr): our
# entry for our IDs. Otherwise, and for any other caller (the export: files from the camera keep the stock settings only), the
# displaced instruction and the stock search
_drv_tramp_imp_id:
	movhu	(0x8050),d1			# the CPU, as drv_cpu reads it: our tables are CPU 0's cached data
	cmp	0,d1
	bne	8f
	mov	mdr,d1
	cmp	imp_parse_ret,d1
	bne	8f
	mov	d0,d3
	exthu	d3
	mov	_drv_imp_ids,a1
	mov	_drv_imp_tab,a0
	clr	d2
1:	movhu	(a1),d1
	cmp	d3,d1
	beq	9f
	add	2,a1
	add	16,a0
	inc	d2
	cmp	IMP_N,d2
	blt	1b
8:	mov	0x6160b888,a0
	jmp	imp_id_back
9:	retf	[d2,d3],8

# Name -> ID 0x6160a772, at its end (0x6160a7b7): a2 = 0 found, 1 missed; a3 the name; (4,sp) where the ID goes (u16).
# A miss: our names (drv_imp_name)
_drv_tramp_imp_name:
	cmp	0,a2
	beq	9f
	mov	a3,d0
	add	-32,sp
	call	_drv_imp_name,[],0
	add	32,sp
	cmp	0,d0
	beq	9f
	mov	(4,sp),a0
	movhu	d0,(a0)
	mov	0,a2
9:	mov	a2,d0
	exthu	d0
	ret	[d2,d3,a2,a3],24

# A parsed line before it is applied (0x6160a087 in the load 0x61609ecb): (86,sp) the ID, (80,sp) the value, (72,sp) the
# slot. drv_imp_apply(id, value, slot) = 1: done, to the parse loop's tail 0x6160a135; 0: the displaced compare, stock
_drv_tramp_imp_apply:
	movhu	(86,sp),d0
	mov	(80,sp),d1
	mov	(72,sp),a0
	add	-32,sp
	mov	a0,(12,sp)
	call	_drv_imp_apply,[],0
	add	32,sp
	cmp	0,d0
	beq	1f
	jmp	imp_line_done
1:	mov	(72,sp),d0
	cmp	256,d0
	jmp	imp_apply_back

# (id, value): a Current line written as the loader writes it (0x6160a0ae..0x6160a0c3): the snapshot, the working array
_drv_imp_put:
	mov	d0,(4,sp)
	mov	d1,(8,sp)
	add	-4,sp
	call	imp_snap_put,[d2],4
	mov	(8,sp),d0
	mov	(12,sp),d1
	call	imp_work_put,[d2],4
	add	4,sp
	rets

# ISP colour table override (ispdrv.c). Any CPU, the firmware's job task; the C code
# touches only the arena block (uncached), the job's S/ctx/B and the stack. a0, a1, d0, d1 are saved around it (the
# firmware's code at both sites reads them next); d2, d3, a2, a3 the C code keeps.
	.global	_drv_tramp_isp_w, _drv_tramp_isp_b

# H2, the register writer's entry 0x6037c519 (frame already made by its caller): a0 register base, a1 = S, a3 = ctx,
# d3 the job's register mask. drv_isp_writer(base, S, ctx, mask), then the displaced mov a1,d1; mov a0,d3; mov d3,(sp)
_drv_tramp_isp_w:
	movm	[d2,d3,a2,a3,other],(sp)	# 48 bytes: also d0, d1, a0, a1 and mdr, lir, lar (the writer returns by retf: mdr)
	add	-20,sp
	mov	a3,(12,sp)			# arguments 3 and 4: ctx, mask
	mov	d3,(16,sp)
	mov	a0,d0
	mov	a1,d1
	call	_drv_isp_writer,[],0
	add	20,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	a1,d1
	mov	a0,d3
	mov	d3,(sp)
	jmp	isp_w_back

# H1, the colour builder's entry 0x603e8fba: a0 = ctx. drv_isp_builder(ctx), then the displaced mov a0,d3; mov d3,a3;
# inc4 a3
_drv_tramp_isp_b:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_isp_builder,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	a0,d3
	mov	d3,a3
	inc4	a3
	jmp	isp_b_back

# The look's grain (graindrv.c), S and A. Any CPU, the firmware's job task; the C code touches only the arena block
# (uncached), the job's ctx, request B and register image, and the stack.
	.global	_drv_tramp_grain_sel, _drv_tramp_grain_set

# S, the blend-case selector's entry 0x603ecda1: a0 = ctx; its callers made the frame (call ...,[d2,a2],12) and every exit
# is ret [d2,a2],12 with the case in d0. The selector only reads and keeps d3, a3: it is called here the way its callers
# call it (grain_sel_stock: the displaced instructions, then the rest of it), then drv_grain_sel(ctx, stock case) gives
# the case to return. Our frame: (0,sp) the slot call writes its return address to, (4,sp) ctx
_drv_tramp_grain_sel:
	add	-8,sp
	mov	a0,(4,sp)
	call	grain_sel_stock,[d2,a2],12
	mov	d0,d1
	mov	(4,sp),d0
	add	-12,sp
	call	_drv_grain_sel,[],0
	add	12,sp
	add	8,sp
	ret	[d2,a2],12
grain_sel_stock:
	mov	a0,a2				# displaced: mov a0,a2; inc4 a2; mov (a2),a1; movbu (16,a1),d0
	inc4	a2
	mov	(a2),a1
	movbu	(16,a1),d0
	jmp	grain_sel_back

# A, after the blend setup of a pass 0x6036fc74 (in 0x6036fc58, the case is not 0): d2 the case, (a2) = ctx.
# drv_grain_set(ctx, case) with every register kept, then the displaced mov (a2),a0; mov (24,a0),a0
_drv_tramp_grain_set:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	(a2),d0
	mov	d2,d1
	call	_drv_grain_set,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(a2),a0
	mov	(24,a0),a0
	jmp	grain_set_back

# The look's grain (graindrv.c), its texture. W and H3 run in the firmware's job creator and deleter tasks, H2 in the
# creator task inside the texture builder; the C code keeps to the arena blocks, the job and the stack, and calls the firmware only through
# the thunks below (the calls the stock makes at the same places). Every register is kept: movm with other is 48
# bytes - d2, d3, a2, a3, the seven 'other' registers and a dummy word the group adds below them (MN10300 MOVM:
# 4 * (n + 1) bytes with other). H2 reads the builder's frame above them; at +44 it read the wrong word.
	.global	_drv_tramp_grain_h2, _drv_tramp_grain_h3
	.global	_drv_fw_tex_build, _drv_fw_tex_release

# H2, in the tile node builder 0x603a5167 at 0x603a5314: its sp holds the record (44,sp) and the tile descriptor (72,sp).
# drv_grain_tex_fill(the builder's sp), then the displaced mov sp,a0; add 164,a0
_drv_tramp_grain_h2:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	sp,a0
	add	48,a0				# the builder's sp, above what movm saved (48 bytes, see below)
	mov	a0,d0
	add	-12,sp
	call	_drv_grain_tex_fill,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	sp,a0
	add	164,a0
	jmp	grain_h2_back

# H3, the cleanup gate 0x6038a5bf at 0x6038a5d0 (P+8 is 0 or 2): a0 = h. drv_grain_tex_clean(h), then the displaced
# mov (11308,a0),d0; cmp 12,d0 - its flags are what the bne at the return address tests
_drv_tramp_grain_h3:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_grain_tex_clean,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(11308,a0),d0
	cmp	12,d0
	jmp	grain_h3_back

# W, the planner selector 0x6038a4f0 at 0x6038a531 (P+8 is 0 or 2; a2 = h, a3 = P): drv_grain_wl(h) 0 - the stock
# key test (the displaced mov (11308,a2),d0; cmp 12,d0, whose flags the bne at the return address tests); 1 - ours: the
# key h+11308 is the grain film's now, the ART planner 0x6038c072 is called as 0x6038a53a calls it, then
# drv_grain_wl_after(h) puts the job's key back, and the selector goes on at 0x6038a549 with the planner's result in d0.
# A word above the saved registers keeps the result across the C call
	.global	_drv_tramp_grain_wl
_drv_tramp_grain_wl:
	add	-4,sp
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a2,d0
	call	_drv_grain_wl,[],0
	add	12,sp
	mov	d0,(48,sp)			# the slot above the 48 bytes movm saved
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(sp),d0
	cmp	0,d0
	bne	1f
	add	4,sp
	mov	(11308,a2),d0
	cmp	12,d0
	jmp	grain_wl_back
1:
	cmp	2,d0
	beq	2f
	mov	a2,a0
	add	-4,sp
	call	fw_art_plan,[],4
	add	4,sp
	mov	d0,(sp)
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a2,d0
	call	_drv_grain_wl_after,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(sp),d0
	add	4,sp
	jmp	grain_wl_after
# 2 - the phase `raw` on the plain route (the stills without grain, fxraw.c): the stock planner 0x6039ef2d as 0x6038a542 calls it
# (the key is the job's own, not changed), then drv_fxr_plain_after(h) puts the phase's steps into its list, and the
# selector goes on at 0x6038a549 with the planner's result in d0, as after its own call
2:
	mov	a2,a0
	add	-4,sp
	call	fw_plain_plan,[],4
	add	4,sp
	mov	d0,(sp)
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a2,d0
	call	_drv_fxr_plain_after,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(sp),d0
	add	4,sp
	jmp	grain_wl_after

# D, the pass setup's check 0x6036fbbb (its caller 0x6036f7a1 made the frame: call ...,[d2],4; a0 = ctx; the answer in
# d0, retf [d2],4): drv_grain_detail(ctx) 0 - the stock check (the displaced mov (24,a0),a1; mov 1,d2, then the rest of
# it); 1 + the answer - returned as the check returns (movm restored MDR, the return address). A word above the saved
# registers keeps the C result
	.global	_drv_tramp_grain_det
_drv_tramp_grain_det:
	add	-4,sp
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_grain_detail,[],0
	add	12,sp
	mov	d0,(48,sp)
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(sp),d0
	add	4,sp
	cmp	0,d0
	bne	1f
	mov	(24,a0),a1
	mov	1,d2
	jmp	grain_det_back
1:
	add	-1,d0
	retf	[d2],4

# The texture builder 0x603a3bdb as 0x6038e6a6 calls it: a0 = P (h+4), a1 = the 6 parameter bytes -> a0 the record or 0.
# d0 P, d1 parameters -> d0
_drv_fw_tex_build:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fw_tex_build,[d2,d3,a2,a3],28
	add	4,sp
	mov	a0,d0
	rets

# The texture release 0x603a452a as 0x6038e8c0 calls it: a0 = P, a1 = the record. d0 P, d1 record
_drv_fw_tex_release:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fw_tex_release,[a2,a3],12
	add	4,sp
	rets

# The steps of our own in a still job's list (fxraw.c; a debug build's fxprobe.c): called by the step executor 0x60389f71
# with calls (a1), a0 = h: the return address at (sp), no frame made for it (the stock CPU step 0x6038c84a makes its
# own: movm [a2],(sp); add -4,sp ... ret [a2],8). The C function (h) with every register kept, then d0 0 - the
# executor's "next step" - and rets. Their C code keeps to the arena, the job and the stack, and calls the firmware only
# through the thunks below - the calls the stock CPU step 0x6038c84a and the window's users (0x604258a5, 0x60425a1c)
# make.
	.global	_drv_fw_job_wait, _drv_fw_win_map, _drv_fw_win_unmap, _drv_fw_job_cancel
	.global	_drv_fw_iw_alloc, _drv_fw_iw_free
# The image work heap's lease (fxlease.c): d0 length, d1 flags, (12,sp) name, (16,sp) tag -> d0 bus address or 0
_drv_fw_iw_alloc:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	fw_iw_alloc,[],4
	add	4,sp
	rets
# ... its return: d0 the address
_drv_fw_iw_free:
	add	-4,sp
	call	fw_iw_free,[],4
	add	4,sp
	rets

	.ifdef	OMK_DEBUG				# the read-only probe's step before the mask's development (fxprobe.c)
	.global	_drv_tramp_fx_step
_drv_tramp_fx_step:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_fx_step,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	clr	d0
	rets
	.endif

# The phase `raw`'s steps (fxraw.c): R before the first development, F after the last
	.global	_drv_tramp_fxr_raw, _drv_tramp_fxr_frame
_drv_tramp_fxr_raw:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_fxr_raw,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	clr	d0
	rets
_drv_tramp_fxr_frame:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_fxr_frame,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	clr	d0
	rets

# The wait for the pass of the step before, as 0x6038c850 calls it: a0 = h -> d0 (u16; 0 - the pass ended well). d0 h
_drv_fw_job_wait:
	mov	d0,a0
	add	-4,sp
	call	fw_job_wait,[a2],8
	add	4,sp
	rets

# The image memory window, as 0x604258a5 maps and 0x60425a1c releases it: d0 the bus address, d1 the flags (bit 0: do
# not wait for the window's semaphore) -> d0 the window's address, 0 - none; release: d0 the window's address -> d0, 0 -
# not released
_drv_fw_win_map:
	add	-4,sp
	call	fw_win_map,[d2,d3,a2,a3],48
	add	4,sp
	rets

_drv_fw_win_unmap:
	add	-4,sp
	call	fw_win_unmap,[d2,d3,a2,a3],52
	add	4,sp
	rets

# The job's cancel check 0x6038a8a5 as the stock waits call it (0x60386bd6): a0 = P (h+4), a1 = h+11318 -> d0 (u8) 1 -
# the job is cancelled (it then sets the u16 at a1 to 1), 0 - go on. d0 P, d1 the u16
_drv_fw_job_cancel:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fw_job_cancel,[a2],8
	add	4,sp
	extbu	d0
	rets

# ------------------------------------------------------------------------------------------------------------------
# The look's optics rows (pictprof.c, "The look's optics rows"): items ROW_I0 (Bloom) and ROW_I1 (Halation), in 7..5377 (the
# range of the column's switches); their children are sliders of kind 0 on the virtual settings ROW_SET + row, values
# 0..ROW_N - 1. The numbers are pictprof.c's (ITEM_BLOOM, ITEM_HALATION, ROW_SET, ROW_STR, OMK_OPTICS_MAX + 1). GUI task, CPU 0
	.equ	ROW_I0, 5372
	.equ	ROW_I1, 5370
	.equ	ROW_SET, 0x7e00
	.equ	ROW_SEND, 0x7e02
	.equ	ROW_N, 6
	.equ	ROW_STR, 0x7f00
	.equ	LENS_I, 5358			# the lens item (pictprof.c ITEM_LENS): its descriptor is the third of drv_row_desc
	.equ	FILTER_I, 5356			# the Color + Level row (pictprof.c ITEM_FILTER): the fourth
	.equ	FAV_I, 5354			# the favourites row (pictprof.c ITEM_FAV): the fifth
	.global	_drv_row_find1, _drv_row_find2, _drv_row_fac0, _drv_row_fac1, _drv_row_bar, _drv_row_hold
	.global	_drv_row_stop, _drv_row_order, _drv_row_sign, _drv_row_digit, _drv_row_str
	.global	_drv_ui_count, _drv_ui_byidx, _drv_ui_selectable

# The redraw's item table search, 0x60e49d6b (mov d3,a0; movhu (a0),d2; mov 0x611b50f8,a0): our descriptors first (the
# rows', the lens item's, the Color + Level row's, the favourites row's)
_drv_row_find1:
	mov	d3,a0
	movhu	(a0),d2
	mov	_drv_row_desc,a0
	movhu	(a0),d0
	cmp	d2,d0
	beq	1f
	add	40,a0
	movhu	(a0),d0
	cmp	d2,d0
	beq	1f
	add	40,a0
	movhu	(a0),d0
	cmp	d2,d0
	beq	1f
	add	40,a0
	movhu	(a0),d0
	cmp	d2,d0
	beq	1f
	add	40,a0
	movhu	(a0),d0
	cmp	d2,d0
	beq	1f
	mov	0x611b50f8,a0
	jmp	find1_back
1:	mov	a0,(4452,a3)
	jmp	find1_found

# The left column's search, 0x60e4a1a2 (exthu d3; clr d1; mov 0x611b50f8,a3): the same, the descriptor to (16,sp)
_drv_row_find2:
	exthu	d3
	clr	d1
	mov	_drv_row_desc,a3
	movhu	(a3),d0
	cmp	d3,d0
	beq	1f
	add	40,a3
	movhu	(a3),d0
	cmp	d3,d0
	beq	1f
	add	40,a3
	movhu	(a3),d0
	cmp	d3,d0
	beq	1f
	add	40,a3
	movhu	(a3),d0
	cmp	d3,d0
	beq	1f
	add	40,a3
	movhu	(a3),d0
	cmp	d3,d0
	beq	1f
	mov	0x611b50f8,a3
	jmp	find2_back
1:	mov	a3,(16,sp)
	jmp	find2_found

# The child factory's cases of our rows (switch 0x611a0a98): a kind-0 child on the virtual setting
_drv_row_fac0:
	mov	ROW_SET,d0
	jmp	fac_kind0
_drv_row_fac1:
	mov	ROW_SET+1,d0
	jmp	fac_kind0

# The redraw's case of our rows (switch 0x611b79a8): the stock slider handler (it finds no value for an unknown item),
# then drv_row_draw(panel) puts the row's value on the bar
_drv_row_bar:
	mov	a3,a0
	mov	a0,a1
	call	item_slider_fw,[d2,d3,a2,a3],40
	mov	a3,d0
	add	-32,sp
	call	_drv_row_draw,[],0
	add	32,sp
	jmp	item_back

# The column's long OK (0x903e), 0x60e3ca64 (exthu d0; cmp 5029,d0), d0 the item under the cursor, a3 the column + 72:
# our rows are reset here (drv_row_reset(item) -> 1, the column's result in d2), then the row's child reads its value; the
# lens item as 5374: the event to its child (0x60e3ca7d)
_drv_row_hold:
	exthu	d0
	cmp	ROW_I0,d0
	beq	1f
	cmp	ROW_I1,d0
	beq	1f
	cmp	LENS_I,d0
	beq	3f
	cmp	FILTER_I,d0
	beq	3f
	cmp	FAV_I,d0
	beq	3f
	cmp	5029,d0
	jmp	hold_back
3:	jmp	hold_editor
1:	add	-32,sp
	call	_drv_row_reset,[],0
	add	32,sp
	mov	d0,d2
	mov	(4,a3),a0			# the row's child (as 0x60e3ca7f passes the editors' long OK to it)
	cmp	0,a0
	beq	2f
	call	child_update,[d2,d3,a2,a3],68	# it reads its value again (else its next step starts from the old one)
2:	jmp	hold_none

# The slider child's setup (0x60e2c3..): +116 = 1 (stop at the ends, no wrap) for the ids of the table
# 0x611979ac (239 ids), set at 0x60e2c46a (clr d0; mov 116,a0; add a3,a0) before its search: ours get 1
_drv_row_stop:
	mov	(16,sp),a1			# the child's setting id (the stock code loads a1 again right after)
	movhu	(a1),d0
	cmp	ROW_SET,d0
	bcs	1f
	cmp	ROW_SEND,d0
	bcc	1f
	mov	1,d0
	bra	2f
1:	clr	d0
2:	mov	116,a0
	add	a3,a0
	jmp	stop_back

# ... its value list's order: a2 = 1 (top-down) for the ids of the table 0x61197b8a (324 ids), searched before 0x60e2c637
# (mov (16,sp),a0; movhu (a0),d0; cmp 469,d0); ours get 1, and the control's +152 = 1 (the dials step one fixed way, as
# 0x60e3159f sets it for the stock sliders after this builder 0x60e2c539, which keeps its a0 at (24,sp))
_drv_row_order:
	mov	(16,sp),a0
	movhu	(a0),d0
	cmp	ROW_SET,d0
	bcs	1f
	cmp	ROW_SEND,d0
	bcc	1f
	mov	1,a2
	mov	(24,sp),a0
	mov	1,d0
	mov	d0,(152,a0)
	mov	(16,sp),a0
	movhu	(a0),d0
1:	cmp	469,d0
	jmp	order_back

# The left cell's readout: the sign (0x60e4b02c) and digit (0x60e4b09d) lookups pick a table by the item; ours take item
# 5376's -5..+5 tables (the lens item: 5374's, the same case). At 0x60e4b043 / 0x60e4b0b4 (cmp 5376,d0; beq <5376's case>),
# the beq said again with absolute jumps
_drv_row_sign:
	cmp	5376,d0
	beq	1f
	cmp	ROW_I0,d0
	beq	1f
	cmp	ROW_I1,d0
	beq	1f
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	1f
	jmp	sign_back
1:	jmp	sign_11
_drv_row_digit:
	cmp	5376,d0
	beq	1f
	cmp	ROW_I0,d0
	beq	1f
	cmp	ROW_I1,d0
	beq	1f
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	1f
	jmp	digit_back
1:	jmp	digit_11

# The string getter 0x60d52ed5 (call ..,[d2],8; d2 the string id -> a0 UTF-16), at 0x60d52edb (extbu d0; asl2 d0;
# mov 0x61e53d30,a0): our ids ROW_STR + row are our titles
_drv_row_str:
	mov	d2,a0
	cmp	ROW_STR,a0
	beq	1f
	cmp	ROW_STR+1,a0
	beq	2f
	extbu	d0
	asl2	d0
	mov	0x61e53d30,a0
	jmp	str_back
1:	mov	_drv_row_text,a0
	ret	[d2],8
2:	mov	_drv_row_text+24,a0
	ret	[d2],8

# UI object +24 / +28 / +36 for the virtual settings (method words); any other id - the firmware's method
_drv_ui_count:
	cmp	ROW_SET,d0
	bcs	9f
	cmp	ROW_SEND,d0
	bcc	9f
	mov	ROW_N,d0
	rets
9:	jmp	orig_ui_count
_drv_ui_byidx:
	cmp	ROW_SET,d0
	bcs	9f
	cmp	ROW_SEND,d0
	bcc	9f
	mov	d1,d0
	cmp	ROW_N,d0
	bcs	2f
	mov	-1,d0
2:	cmp	0,a1
	beq	3f
	mov	d0,(a1)
3:	rets
9:	jmp	orig_ui_byidx
_drv_ui_selectable:
	cmp	ROW_SET,d0
	bcs	9f
	cmp	ROW_SEND,d0
	bcc	9f
	clr	d0
	cmp	ROW_N,d1
	bcc	2f
	mov	1,d0
2:	rets
9:	jmp	orig_ui_selectable

# ---------------------------------------------------------------------------------------------------------------
# PTP vendor operations (ptp.c) and the file rename of the debug service.
	.global	_drv_tramp_ptp_reg, _drv_ptp_entry, _drv_ptp_reg_fw, _drv_ptp_send_fw, _drv_ptp_recv_len_fw, _drv_ptp_recv_fw
	.global	_drv_rename

# The registration tail of the USB classes, at mov 0x970c,d0 (0x614ba920, task 0x28): drv_ptp_reg_all registers the
# table, then the displaced instruction. The code after the site sets d1, a0 and a1 itself (mov 1,d1; mov 0,a1; mov ..,a0
# at 0x614ba926); d2, d3, a2, a3 the C code keeps
_drv_tramp_ptp_reg:
	add	-12,sp
	call	_drv_ptp_reg_all,[],0
	add	12,sp
	mov	0x970c,d0
	jmp	imp_reg_back

	.ifdef	OMK_DEBUG				# the C operations of the debug service
# A C operation, called by the dispatcher 0x614c050f with calls (a2): a0 the request, a1 the response, the return
# address at (sp) and in mdr. drv_ptp_call(request, response) with every register kept (the dispatcher reads d2, d3
# after the call), then rets - as our steps' entries (_drv_tramp_fxr_raw), which the camera runs
_drv_ptp_entry:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	mov	a1,d1
	call	_drv_ptp_call,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	rets
	.endif

# 0x614c0156(d0 code, d1 phase, a0 handler, a1 flag) -> d0 (u16). C: code, phase, handler, flag
_drv_ptp_reg_fw:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	imp_ptp_reg,[d2,d3,a2,a3],20
	add	4,sp
	rets

	.ifdef	OMK_DEBUG				# the data phases and the rename of the debug service
# Data to the computer 0x614c02d6(d0 piece, d1 total, a0 buffer) -> d0 (u16) 1 sent, as 0x614b9c84 calls it
_drv_ptp_send_fw:
	mov	(12,sp),a0
	add	-4,sp
	call	ptp_send,[d2,d3,a2,a3],24
	add	4,sp
	rets

# Data from the computer: 0x614c0399() takes the container header -> d0 the length of the data (as 0x614b9b29 calls it);
# 0x614c040f(d0 length, a0 buffer) -> d0 1 taken (as 0x614b9b4f). C: length, buffer
_drv_ptp_recv_len_fw:
	add	-4,sp
	call	ptp_recv_len,[d2,a2],16
	add	4,sp
	rets

_drv_ptp_recv_fw:
	mov	d1,a0
	add	-4,sp
	call	ptp_recv,[d2,d3,a2],20
	add	4,sp
	rets

# rename 0x606aa6ba(a0 old path, a1 new path) -> d0 0, as the firmware's file test 0x606acf48 calls it (after it removed
# the target): request 0x10009 of the file server
_drv_rename:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	f_rename,[d2,d3,a2,a3],36
	add	4,sp
	rets
	.endif

# ---------------------------------------------------------------------------------------------------------------
# The DSP service (dspdrv.c), both builds. The firmware calls the setter, the end callback and the function of a call on another CPU
# with calls, and keeps d2, d3, a2, a3 (the setter's caller also its own (4,sp), the start flag): each entry saves them
# and gives the C function a frame of its own (the slot call writes its return address to and the spill slots of d0, d1).
	.global	_drv_tramp_dsp_setter, _drv_tramp_dsp_done, _drv_tramp_dsp_cpu1
	.global	_drv_fw_dsp_submit, _drv_fw_cpu_call, _drv_fw_flash_read, _drv_ev_iset

# The setter of job 13 (0x6032dd54 calls it before it starts the engine): a0 the record from its word 2 -> C d0
_drv_tramp_dsp_setter:
	movm	[d2,d3,a2,a3],(sp)
	add	-16,sp
	mov	a0,d0
	call	_drv_dsp_setter,[],0
	add	16,sp
	ret	[d2,d3,a2,a3],16

# The end callback (an interrupt handler on the CPU that posted): a0 the context (the mailbox), d0 the result -> C d0
_drv_tramp_dsp_done:
	movm	[d2,d3,a2,a3],(sp)
	add	-16,sp
	call	_drv_dsp_done,[],0
	add	16,sp
	ret	[d2,d3,a2,a3],16

# The function 0x60056757 runs in the task CPUCALL_CPU1: a0 its argument (unused: the mailbox is a constant)
_drv_tramp_dsp_cpu1:
	movm	[d2,d3,a2,a3],(sp)
	add	-16,sp
	call	_drv_dsp_cpu1,[],0
	add	16,sp
	ret	[d2,d3,a2,a3],16

# submit 0x6032cd5c, job 13 only: d0 slot, d1 the record -> d0 (u16) 0, or the firmware's refusal (0xa100)
_drv_fw_dsp_submit:
	mov	d1,a0
	mov	d0,a1
	mov	13,d0
	clr	d1
	add	-4,sp
	call	f_dsp_submit,[d2,d3,a2,a3],40
	add	4,sp
	exthu	d0
	rets

# 0x60056757: d0 the CPU, d1 the function (an entry for calls), argument 0 -> d0 0 posted, -1 not. It does not wait for the
# function, and a full ring or queue of the target loses the call with 0 (the firmware's code)
_drv_fw_cpu_call:
	mov	d1,a0
	mov	0,a1
	add	-4,sp
	call	f_cpu_call,[d2,d3,a2,a3],56
	add	4,sp
	rets

# 0x60179b28: d0 length, d1 flash address, (12,sp) dst -> d0 dst (rounded up to 16) or 0. Synchronous, a task only (it
# takes the flash's semaphore); the CPU copies, so dst is an uncached address
_drv_fw_flash_read:
	mov	d1,a0
	mov	(12,sp),a1
	mov	1,d1
	add	-4,sp
	call	f_flash_read,[d2,d3,a2,a3],24
	add	4,sp
	mov	a0,d0
	rets

# iOlyEvSt 0x600510e8 in an interrupt handler: d0 flag, bit 0 set
_drv_ev_iset:
	exth	d0
	mov	1,d1
	add	-4,sp
	call	f_ev_iset,[d2,d3,a2],28
	add	4,sp
	rets

# ------------------------------------------------------------------------------------------------------------------
# The lens item (pictprof.c, "The look's optics rows": ITEM_LENS as 5374). GUI task, CPU 0
	.global	_drv_item_lens, _drv_lens_redraw, _drv_lens_panel, _drv_lens_info, _drv_lens_open, _drv_item_filter
	.global	_drv_scr_act0, _drv_scr_act1, _drv_scr_act2, _drv_scr_act3, _drv_item_fav, _drv_scr_up, _drv_scr_down

# Its redraw case (switch 0x611b79a8): as _drv_item_vivid - item 5374's own handler (its child, cells and dial labels' place),
# then the lens's drawing (drv_edp_lens, editor.c) and the Color Creator item's "background", so the GUI frame orders
# the Color Creator drawing for it
_drv_item_lens:
	mov	a3,a0
	mov	a0,a1
	call	item_vivid_fw,[d2,d3,a2,a3],68
	add	-32,sp
	call	_drv_edp_lens,[],0
	ITEM_HINT

# The Color + Level row's redraw case (switch 0x611b79a8, API 26): as _drv_item_lens, its values drv_edp_filter
_drv_item_filter:
	mov	a3,a0
	mov	a0,a1
	call	item_vivid_fw,[d2,d3,a2,a3],68
	add	-32,sp
	call	_drv_edp_filter,[],0
	ITEM_HINT

# The favourites row's redraw case (switch 0x611b79a8, API 26): as _drv_item_lens, its values drv_edp_fav (its hint Del
# while the row shows a slot)
_drv_item_fav:
	mov	a3,a0
	mov	a0,a1
	call	item_vivid_fw,[d2,d3,a2,a3],68
	add	-32,sp
	call	_drv_edp_fav,[],0
	ITEM_HINT

# The redraw's "editor" branch, 0x60e49d90 (movhu (a0),d0; cmp 5029,d0; then beq 0x60e49db0 for 5029, 662, 5374, 5373):
# the lens item takes it too (no strip of modes, no title)
_drv_lens_redraw:
	movhu	(a0),d0
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	1f
	cmp	5029,d0
	jmp	lens_redraw_back		# its beq, on these flags
1:	jmp	lens_redraw_editor

# The redraw's end, 0x60e4a5a4 (movhu (4456,a0),d0; cmp 662,d0; then beq 0x60e4a5fe for 662, 5374, 5373, 5375: +809 = 2)
_drv_lens_panel:
	movhu	(4456,a0),d0
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	1f
	cmp	662,d0
	jmp	lens_panel_back
1:	jmp	lens_panel_editor

# The column's INFO (36884), 0x60e3caa4 (exthu d0; cmp 5374,d0; then beq 0x60e3cab1 for 5374, 5375: to the child; the
# others - a2 the screen, d3 the event, (4,sp) its argument - to the screen's event table (68,a2), which has no INFO).
# The lens item and the Color + Level row to the child, as 5374. The look's item 5029 and the favourites row: first
# drv_look_info_key(item) (the module's event; 0 - nothing of ours: the native path of 5029, nothing), then by its bits F_col
# (0x60e3cc23, a0 the screen), F_child (0x60e3cc61, a0 = a1 the screen) and +84 = 1 (as the dial sets' tails), then the
# method answers 1 (0x60e3cac8: mov d0,d2; ret) - an event the screen took: the GUI updates its views after it (the event
# path 0x60ec8d94 calls the view after the handler, its update, when the answer is 1; the picture mode panel's, 0x60e49c2b,
# redraws the item under the cursor by its handler), as after a dial's step; with 0 nothing is drawn until the next key
# or dial. The row's INFO never goes to its child (its writes would be dial steps). d0, d1, a0, a1 kept around the calls
# for the native path; a2, d3, a3 are callee-saved
_drv_lens_info:
	exthu	d0
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	2f
	cmp	5029,d0
	beq	2f
3:	cmp	5374,d0
	jmp	lens_info_back
1:	jmp	lens_info_child
2:	add	-52,sp
	mov	d0,(36,sp)
	mov	d1,(40,sp)
	mov	a0,(44,sp)
	mov	a1,(48,sp)
	call	_drv_look_info_key,[],0
	mov	d0,(32,sp)			# its bits, kept over the firmware's calls
	btst	1,d0
	beq	4f
	mov	a2,a0
	call	f_screen_column,[a2,a3],16
4:	mov	(32,sp),d0
	btst	2,d0
	beq	5f
	mov	a2,a0
	mov	a2,a1
	call	f_screen_child,[d2,d3,a2,a3],20
5:	mov	(32,sp),d0
	btst	4,d0
	beq	6f
	mov	1,d0
	movhu	d0,(84,a2)			# as the dial sets' tails put it after an item's action
6:	mov	(32,sp),d0
	cmp	0,d0
	beq	7f
	add	52,sp
	mov	1,d0				# answered: the views' update follows (the column, the panel's items)
	jmp	lens_info_done
7:	mov	(36,sp),d0
	mov	(40,sp),d1
	mov	(44,sp),a0
	mov	(48,sp),a1
	add	52,sp
	bra	3b

# The column's start on its item, 0x60e3c4b2 (mov (a2),d1; exthu d0; mov d1,a0; mov (a0),a1; then mov (16,a1),a1;
# calls (a1) - the item at the cursor -> d0; exthu d0; cmp 5029,d0 ...: +84 = 0 for 5029, 662, 5373, 5374, 5375): the
# call made here, the lens item and the Color + Level row to their case. First drv_screen_open(a3 = the screen, made by
# the constructor 0x60e3c45a just now): its "default" actions wrapped; d0 (the call's result at 0x60e3c4b0) kept
_drv_lens_open:
	add	-36,sp
	mov	d0,(32,sp)
	mov	a3,d0
	call	_drv_screen_open,[],0
	mov	(32,sp),d0
	add	36,sp
	mov	(a2),d1
	exthu	d0
	mov	d1,a0
	mov	(a0),a1
	mov	(16,a1),a1
	calls	(a1)
	exthu	d0
	cmp	LENS_I,d0
	beq	1f
	cmp	FILTER_I,d0
	beq	1f
	cmp	FAV_I,d0
	beq	1f
	jmp	lens_open_back			# cmp 5029,d0 and on
1:	jmp	lens_open_editor		# clr d0: +84 = 0

# The picture mode screen's "default" actions (screen +52 left, +56 right, +60 main, +64 sub; copied from 0x61e54c38 by
# its constructor), wrapped by drv_screen_open: called as the dial sets call them (calls (52..64,a3): a0 the screen, d0
# and d1 the event), the native action first, then drv_look_col_check; 1 - the column made again (0x60e3cc23, "make the
# screen's column again": a0 the screen, as the constructor and the strip's step call it), before the set's tail asks
# for the frame (+84 = 1). The native's d0 is returned. GUI task, CPU 0
# The screen's up and down keys' actions (screen +44, +48; the template's 0x60e3c575, 0x60e3c5f8), wrapped as the default
# ones: called by the keys' sets (0x60e3c51a and the down one: calls (44,a3) / (48,a3) - a0 the screen, d0 and d1 the
# event), the native action first (the cursor moved, 2148 written), then drv_look_move_check; 1 - the column made again
# (0x60e3cc23), before the set makes the child under the cursor (0x60e3cc61, F_child). The native's d0 is returned. GUI
# task, CPU 0
_drv_scr_up:
	mov	0x60e3c575,a1
	bra	scr_move
_drv_scr_down:
	mov	0x60e3c5f8,a1
scr_move:
	movm	[d2,a2],(sp)
	add	-36,sp
	mov	a0,a2				# the screen
	calls	(a1)
	mov	d0,d2
	call	_drv_look_move_check,[],0
	cmp	0,d0
	beq	1f
	mov	a2,a0
	call	f_screen_column,[a2,a3],16
1:	mov	d2,d0
	ret	[d2,a2],44

_drv_scr_act0:
	mov	0x60e3c6ed,a1
	bra	scr_act
_drv_scr_act1:
	mov	0x60e3c7e9,a1
	bra	scr_act
_drv_scr_act2:
	mov	0x60e3c8ec,a1
	bra	scr_act
_drv_scr_act3:
	mov	0x60e3c9e4,a1
scr_act:
	movm	[d2,a2],(sp)
	add	-36,sp
	mov	a0,a2				# the screen
	calls	(a1)
	mov	d0,d2
	call	_drv_look_col_check,[],0
	cmp	0,d0
	beq	1f
	mov	a2,a0
	call	f_screen_column,[a2,a3],16
1:	mov	d2,d0
	ret	[d2,a2],44

# Live ND beyond ND16 (nddrv.c): the exposure module's step selector at 0x6023c858, in place of cmp 3,d0; beq 0x6023c869;
# cmp 4,d0. d0 the ND number (struct +29, (53,sp)), d2 a stop's steps (3, 2, 1: the EV step 1/3, 1/2, 1), (84,sp) where
# the steps go. 3 and 4 to the stock cases (1 and 2 never get here), 5 and 6: number x d2 steps as the stock cases give
# them (4: d2 << 2), the rest to the stock error path (log 2319, 0 steps) with d0 unchanged. Only d1 and a0 more, which
# the stock cases spend too (ret [d2,d3,a2,a3],80 after them)
	.global	_drv_tramp_nd
_drv_tramp_nd:
	cmp	3,d0
	beq	nd_three_j
	cmp	4,d0
	beq	nd_four_j
	cmp	5,d0
	bcs	nd_bad_j
	cmp	6,d0
	bhi	nd_bad_j
	extb	d2
	clr	d1
	mov	d0,a0
nd_mul:
	add	d2,d1
	add	-1,a0
	cmp	0,a0
	bne	nd_mul
	mov	(84,sp),a0
	movbu	d1,(a0)
	jmp	nd_done
nd_three_j:
	jmp	nd_three
nd_four_j:
	jmp	nd_four
nd_bad_j:
	jmp	nd_bad

# The shot's ND number, 0x6023dd27 in the exposure's callback that fills the ND settings (+28 on, +29 the number), in place
# of mov 7761,d0; mov 0,a0; clr d1; call 0x6005faa9: the same read, and ND16 (4) becomes ND32 or ND64 (5, 6) by the
# choice beside the setting (drv_nd_long word 2, SH_NUMBER; ndvirt.h). Property 7761 follows the setting 1710. It is the
# shot's one read of the number, chosen in the menu or on the CP button alike: the CP button does not reach the shot by its
# own setting (2228) - the moment its strip stands on an ND step, the GUI writes 1710 = the step and 1709 = 1 through the
# same UI method the menu uses, and 2228 only when the button is let go (traced in the emulator). 7761 is in no other code
# of the firmware but its set-up (0x6023d623)
	.global	_drv_tramp_nd_number
_drv_tramp_nd_number:
	mov	7761,d0
	mov	0,a0
	clr	d1
	call	nd_number_read,[d2,d3],12
	extbu	d0
	cmp	4,d0
	bne	1f
	mov	(_drv_nd_long+0x40000008),d1
	cmp	0,d1
	beq	1f
	mov	d1,d0
1:	jmp	nd_number_back

# Live ND frames of 1/8 s at most above ND16 (nddrv.c). Above 16 frames the camera fails at the end of a shot whose frames
# are longer than 1/8 s (ND32 4 s works, 5 s fails; ND64 8 s works, 10 s fails), while 16 frames of 3.75 s work. The two
# conversions of the exposure module, frame Tv -> total Tv 0x6023c899 and total -> frame 0x6023c902, call the common part
# 0x6023c7c1, which leaves on their stack: (16,sp) the Tv table (s16, APEX x 256; indexes 0..2 special values, 3 = 60 s),
# (20,sp) the ND steps, (21,sp) the table's last index, (22,sp) the index of the Tv given. Both then look the result up with
# mov (16,sp),a0; extbu d1; add d1,d1; movhu (d1,a0),d2 (6 bytes; d1 the result's index), in place of which these jump.
# ND_EIGHTH: a0 the table -> d0 the index of 1/8 s (768) when the steps are more than 4 EV (ND32, ND64; a step is
# table[4] - table[3]: 86, 128 or 256) and the limit is on (drv_nd_long 0: nddrv.c's merge not in), else 0. d1, d2
# change; a1 keeps the result's index meanwhile
	.macro	ND_EIGHTH
	mov	(_drv_nd_long+0x40000000),d0
	cmp	0,d0
	bne	nd_none\@
	movhu	(8,a0),d2
	exth	d2
	movhu	(6,a0),d0
	exth	d0
	sub	d0,d2				# a step's units
	movbu	(20,sp),d1
	clr	d0
nd_ev\@:
	cmp	0,d1
	beq	nd_evd\@
	add	d2,d0
	add	-1,d1
	bra	nd_ev\@
nd_evd\@:
	cmp	1152,d0				# ND16: 1032 or 1024; ND32: 1290 or 1280
	ble	nd_none\@
	movbu	(21,sp),d2
	mov	3,d1
nd_find\@:
	cmp	d2,d1
	bhi	nd_none\@
	mov	d1,d0
	add	d0,d0
	movhu	(d0,a0),d0
	cmp	768,d0
	beq	nd_found\@
	add	1,d1
	bra	nd_find\@
nd_none\@:
	clr	d1
nd_found\@:
	mov	d1,d0
	.endm

# The exposure's slowest frame Tv for Live ND, 0x6023bcc4 (rule 26 of the Tv limit table 0x6058aa88, request 7745 on):
# by the ND number (29,a0): 1 -> 32 s, 2 -> 16 s, 3 -> 8 s, any other -> 4 s (ND16: 60 s in all; the aperture stops
# there), written to (4,a1), retf. The OM-3 has 5 -> 2 s and 6 -> 1 s (60 s in all, as ND16); here 5 and 6 get those
# while nddrv.c's merge is in (drv_nd_long 1), else 1/8 s (ND32 4 s, ND64 8 s in all: past 16 frames longer than that
# the camera's own merge fails); the others go to the stock cases (cmp 1,d0 and on, flags as left here). Only d0, as
# the original. While the merge is in, the fastest frame of 5 and 6 too: (6,a1), set before from the rule (1/64 s,
# 1536) and only ever lowered by the rules after it, becomes 1/32 s at most (ND32 1 s, ND64 2 s in all). On the camera
# 1/32 s works and 1/64 s stops it; the likely reason, not measured: the frames come in faster than the merge gives
# their buffers back
const_nd_eighth = 768
const_nd_two = -256				# 2 s
const_nd_fast = 1280				# 1/32 s
	.macro	ND_FAST
	movhu	(6,a1),d0
	exth	d0
	cmp	const_nd_fast,d0
	ble	nd_fast_ok\@
	mov	const_nd_fast,d0
	movhu	d0,(6,a1)
nd_fast_ok\@:
	.endm
	.global	_drv_tramp_nd_slow
_drv_tramp_nd_slow:
	movbu	(29,a0),d0
	cmp	5,d0
	beq	nd_slow_five
	cmp	6,d0
	beq	nd_slow_six
	cmp	1,d0
	jmp	nd_slow_back			# beq 0x6023bcd5 and on
nd_slow_five:
	mov	(_drv_nd_long+0x40000000),d0
	cmp	0,d0
	beq	nd_slow_eighth
	ND_FAST
	mov	const_nd_two,d0
	jmp	nd_slow_store			# movhu d0,(4,a1); retf [],0
nd_slow_six:
	mov	(_drv_nd_long+0x40000000),d0
	cmp	0,d0
	beq	nd_slow_eighth
	ND_FAST
	clr	d0				# 1 s
	jmp	nd_slow_store
nd_slow_eighth:
	mov	const_nd_eighth,d0
	jmp	nd_slow_store

# 0x6023c8c4 in frame -> total: a frame longer than 1/8 s gives the total of 1/8 s frames (the index of 1/8 s less the steps,
# never below 3 as 1/8 s is at index 12 or more and the steps at most 18, 12, 6)
	.global	_drv_tramp_nd_total
_drv_tramp_nd_total:
	extbu	d1
	mov	d1,a1
	movbu	(22,sp),d0
	cmp	3,d0
	bcs	nd_total_get			# a special value: as the firmware gives it
	mov	(16,sp),a0
	ND_EIGHTH
	cmp	0,d0
	beq	nd_total_get
	movbu	(22,sp),d1
	cmp	d0,d1
	bcc	nd_total_get			# frames of 1/8 s or shorter
	movbu	(20,sp),d1
	sub	d1,d0
	mov	d0,a1
nd_total_get:
	mov	a1,d1
	mov	(16,sp),a0
	add	d1,d1
	movhu	(d1,a0),d2
	jmp	nd_total_back

# 0x6023c944 in total -> frame: frames of 1/8 s at the longest
	.global	_drv_tramp_nd_frame
_drv_tramp_nd_frame:
	extbu	d1
	mov	d1,a1
	movbu	(22,sp),d0
	cmp	3,d0
	bcs	nd_frame_get
	mov	(16,sp),a0
	ND_EIGHTH
	cmp	0,d0
	beq	nd_frame_get
	mov	a1,d1
	cmp	d0,d1
	bcc	nd_frame_get
	mov	d0,a1
nd_frame_get:
	mov	a1,d1
	mov	(16,sp),a0
	add	d1,d1
	movhu	(d1,a0),d2
	jmp	nd_frame_back

# ---------------------------------------------------------------------------------------------------------------
# Live ND merge (nddrv.c, [LIVEND] merge): the capture's composition seen from the ISEQ task (CPU 0) and the image
# engine's end callbacks (interrupts of the CPU that posted). Every hook calls C with all registers and the flags kept,
# then runs the bytes it displaced.
	.global	_drv_tramp_ndp_frame, _drv_tramp_ndp_req, _drv_tramp_ndp_done
	.global	_drv_fw_buf_addr, _drv_fw_nd_merge

	.macro	NDP_CALL fn
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	call	\fn,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.endm

# 0x6067c8c9, a frame into the composition: d0 0 light / 1 dark, d1 its buffer id, a0 the ISEQ's context ->
# drv_ndp_frame(type, id, context): 0 the firmware adds the frame, 1 taken (the function returns 0, success, at once)
_drv_tramp_ndp_frame:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	a0,(12,sp)
	call	_drv_ndp_frame,[],0
	cmp	0,d0
	bne	ndp_frame_taken
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0x93,0x86,0x83,0x9a,0x00	# displaced: mov a0,a3; mov d1,d2; mov d0,d3; mov 0,a2
	jmp	ndp_frame_back
ndp_frame_taken:
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	clr	d0
	jmp	ndp_frame_ret			# its ret [d2,d3,a2,a3],36

# 0x6067ceea, the composition's request of job 11: a0 the request {callback, context, parameters} -> drv_ndp_req
_drv_tramp_ndp_req:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	a0,d0
	call	_drv_ndp_req,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0x93,0x0c,0x00,0x42,0x04	# displaced: mov a0,a3; clr d3; clr d0; mov d0,(4,sp)
	jmp	ndp_req_back

	.ifdef	OMK_DEBUG				# [LIVEND] log: hooks that only record (nddrv.c)
	.global	_drv_tramp_ndp_ldone, _drv_tramp_ndp_ddone
# 0x6067cda6 / 0x6067ce45, the firmware's end callbacks of job 11 (light, dark): d0 the result -> drv_ndp_fwdone(result, 0/1)
_drv_tramp_ndp_ldone:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	clr	d1
	call	_drv_ndp_fwdone,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xcf,0xe0,0xf8,0xfe,0xb0	# displaced: movm [d2,d3,a2],(sp); add -80,sp
	jmp	ndp_ldone_back

_drv_tramp_ndp_ddone:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	1,d1
	call	_drv_ndp_fwdone,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xcf,0xe0,0xf8,0xfe,0xb0	# displaced: movm [d2,d3,a2],(sp); add -80,sp
	jmp	ndp_ddone_back
	.endif

# The end callback of the merge's own job 11 (as _drv_tramp_dsp_done): a0 the context, d0 the result -> drv_ndp_done
_drv_tramp_ndp_done:
	movm	[d2,d3,a2,a3],(sp)
	add	-16,sp
	call	_drv_ndp_done,[],0
	add	16,sp
	ret	[d2,d3,a2,a3],16

# 0x60412932: d0 a buffer id -> d0 its address
_drv_fw_buf_addr:
	add	-4,sp
	call	f_buf_addr,[d2,d3,a2,a3],44
	add	4,sp
	rets

# 0x6032cb7e, job 11 (the capture's ND composition) to the image engine, slot 16: d0 the record (19 words) -> d0 (u16) 0,
# or the firmware's refusal
_drv_fw_nd_merge:
	mov	d0,a0
	add	-4,sp
	call	f_nd_merge,[a2],12
	add	4,sp
	exthu	d0
	rets

	.global	_drv_fw_buf_free
	.ifdef	OMK_DEBUG				# [LIVEND] log: a hook that only records (nddrv.c)
# 0x604125b2, the buffer manager's allocation (call: d0 the pool, a0 where the id goes): -> drv_ndp_alloc(pool, caller)
	.global	_drv_tramp_ndp_alloc
_drv_tramp_ndp_alloc:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	mdr,d1
	call	_drv_ndp_alloc,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0x43,0x18			# displaced: mov a0,(24,sp)
	.byte	0xfc,0xcf,0x02,0x9b,0x00,0x00	# mov 39682,d3 (its first 3 bytes in the jump's place)
	jmp	ndp_alloc_back
	.endif

# 0x604125b2: d0 a pool, d1 where its id goes (u16) -> d0 (u16) 0, or the manager's refusal
	.global	_drv_fw_buf_alloc, _drv_fw_buf_release
_drv_fw_buf_alloc:
	mov	d1,a0
	add	-4,sp
	call	f_buf_alloc,[d2,d3,a2,a3],52
	add	4,sp
	exthu	d0
	rets

# 0x6041271e: d0 a buffer id, one reference given back (the composition's release at its end) -> d0 (u16) 0, or a refusal
_drv_fw_buf_release:
	add	-4,sp
	call	f_buf_release,[],4
	add	4,sp
	exthu	d0
	rets

# 0x60412c0d: d0 a pool -> d0 its free buffers
_drv_fw_buf_free:
	add	-4,sp
	call	f_buf_free,[d2,d3,a2,a3],48
	add	4,sp
	exthu	d0
	rets

# 0x605a4671, the composition's clip level (the merge handler 0x6067c33a calls it so): d0 its block of 10 u16 {the 4 white
# balance words x2 (0xa27403cc +50, +56, +52, +54), the frame's 4 words, ctx +6708 << 2, the result} -> d0 (u16) 0
	.global	_drv_fw_nd_limit
_drv_fw_nd_limit:
	mov	d0,a0
	add	-4,sp
	call	f_nd_limit,[d2,d3,a2,a3],44
	add	4,sp
	exthu	d0
	rets
