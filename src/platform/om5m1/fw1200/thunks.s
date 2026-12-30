# Thunks to OM-5 Mk1 (E144) firmware 1.2 functions.
# Calling convention matches om5m2 fw1100 (verified in Steps 1-3A).
	.text
	.global	_start
	.global	_drv_fopen, _drv_fopen_long, _drv_fread, _drv_fwrite, _drv_fclose, _drv_fflush
	.global	_drv_fseek, _drv_ftell, _drv_remove, _drv_mkdir, _drv_exists
	.global	_drv_findfirst, _drv_findnext, _drv_findclose
	.global	_drv_sleep, _drv_ticks, _drv_cpu, _drv_lock, _drv_unlock
	.global	_drv_ev_create, _drv_ev_wait, _drv_ev_set, _drv_ev_clear
	.global	_drv_fwheap_alloc, _drv_fwheap_free, _drv_setting_read, _drv_setting_write, _drv_setting_get, _drv_date, _drv_key_up
	.global	_drv_dcache_wbinv_fw
	.global	_drv_tramp_pm, _drv_orig_pm, _drv_tramp_s1
	.global	_drv_tramp_off, _drv_tramp_card, _drv_tramp_sleep, _drv_tramp_gate, _drv_tramp_wake
	.global	_drv_fw_mode_tone, _drv_fw_mode_k, _drv_tramp_isp_w, _drv_tramp_isp_b
	.global	_drv_tramp_nd, _drv_tramp_nd_slow, _drv_tramp_nd_total, _drv_tramp_nd_frame, _drv_tramp_nd_number
	.global	_drv_ui_read, _drv_ui_write, _drv_ui_write4, _drv_tramp_take
	.global	_drv_tramp_c3d, _drv_c3d_swap
	.global	_drv_vg_create_path, _drv_vg_clear_path, _drv_vg_append, _drv_vg_draw_path, _drv_vg_destroy_path, _drv_vg_create_paint
	.global	_drv_vg_set_color, _drv_vg_set_paint, _drv_vg_destroy_paint, _drv_vg_seti, _drv_vg_setfv, _drv_vg_setf, _drv_vg_load_identity, _drv_vg_clear
	.global	_drv_tramp_ndp_frame, _drv_tramp_ndp_req, _drv_tramp_ndp_done
	.global	_drv_fw_buf_alloc, _drv_fw_buf_release, _drv_fw_buf_addr, _drv_fw_buf_free
	.global	_drv_fw_nd_merge, _drv_fw_nd_limit
	.global	_drv_fw_mode_changed, _drv_tramp_alloc, _drv_tramp_cc_key, _drv_tramp_cc_timer
	.global	_drv_gui_blk_read, _drv_gui_blk_write
	.global	_drv_tramp_grain_sel, _drv_tramp_grain_set, _drv_tramp_grain_h2, _drv_tramp_grain_h3
	.global	_drv_tramp_grain_wl, _drv_tramp_grain_det, _drv_fw_tex_build, _drv_fw_tex_release

	.section .text.start,"ax"
_start:
	mov	sp,a0
	mov	___stack_top,a1			# switch to core's 16 KB stack in RAM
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

_drv_fflush:
	mov	d0,a0
	add	-4,sp
	call	f_fflush,[d2,a2,a3],16
	add	4,sp
	rets

_drv_fseek:
	mov	d0,a0
	mov	d1,d0
	mov	2,d1				# origin 2 = SEEK_SET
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

_drv_remove:
	mov	d0,a0
	add	-4,sp
	call	f_remove,[d2,a2,a3],24
	add	4,sp
	rets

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

_drv_findfirst:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	f_findfirst,[d2,a2,a3],32
	add	4,sp
	rets

_drv_findnext:
	mov	d1,a0
	add	-4,sp
	call	f_findnext,[d2,a2,a3],16
	add	4,sp
	rets

_drv_findclose:
	add	-4,sp
	call	f_findclose,[d2,a2],12
	add	4,sp
	rets

_drv_sleep:
	add	-4,sp
	call	f_sleep,[d2],8
	add	4,sp
	rets

_drv_ev_create:
	mov	d0,a0
	mov	4,d0
	clr	d1
	add	-4,sp
	call	f_ev_create,[d2,d3,a2,a3],36
	add	4,sp
	exth	d0
	rets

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

_drv_ev_set:
	exth	d0
	mov	1,d1
	add	-4,sp
	call	f_ev_set,[d2,d3,a2],40
	add	4,sp
	rets

_drv_ev_clear:
	exth	d0
	mov	-2,d1
	add	-4,sp
	call	f_ev_clear,[d2,d3,a2],28
	add	4,sp
	rets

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

# Settings writer (UI -> raw + followers): d0 id, d1 value
_drv_setting_write:
	add	-4,sp
	call	f_setting_write,[],4
	add	4,sp
	rets

# Settings getter (raw -> UI): d0 id -> d0 value
_drv_setting_get:
	add	-4,sp
	call	f_setting_get,[],4
	add	4,sp
	rets

_drv_date:
	mov	d0,a0
	add	-4,sp
	call	f_date,[],4
	add	4,sp
	rets

_drv_key_up:
	add	-4,sp
	call	f_key_up,[d2,d3,a2,a3],24
	add	4,sp
	rets

_drv_dcache_wbinv_fw:
	add	-4,sp
	call	f_dcache_wbinv,[d2,d3,a2,a3],32
	add	4,sp
	rets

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

# API 0x80001 @ 0x6031f7c1 (entry 0x6031f7ae crosses 0x6031f7b0 and is used by emu loader;
# 0x6031f7c1 is reached unconditionally and lies strictly inside 0x6031f7c0..0x6031f7cf)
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
	.byte	0xfc,0xdc,0x01,0x00,0x08,0x00	# displaced: mov 0x80001,a0
	jmp	s1_back

# Default setting availability checker 0x602d7481 (OMK_EV_PICTMODE_CHECK).
# All 6 callers invoke call 0x602d7481,[d2,d3,a2],20; callee returns with ret [d2,d3,a2],20.
# d0 = setting id, d1 = kind (0 = availability), a0 = value/mode. First instruction clobbers d2.
_drv_tramp_pm:
	mov	d0,d2
	exthu	d2
	cmp	111,d2
	bne	1f
	mov	d1,d2
	extbu	d2
	cmp	0,d2
	bne	1f
	add	-24,sp
	mov	d0,(0,sp)
	mov	d1,(4,sp)
	mov	a0,(8,sp)
	mov	a1,(12,sp)
	clr	d0
	mov	d0,(16,sp)
	mov	sp,a0
	mov	a0,d0
	mov	(8,a0),a0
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
	mov	(20,sp),d0
	add	24,sp
	ret	[d2,d3,a2],20
1:	.byte	0xfc,0xaa,0x4c,0x7e,0x0d,0x62	# displaced: movbu (0x620d7e4c),d2
	jmp	pm_back

_drv_orig_pm:
	movm	[d2,d3,a2,a3],(sp)
	mov	d0,a2
	mov	(0,a2),d0
	mov	(4,a2),d1
	mov	(8,a2),a0
	mov	(12,a2),a1
	add	-4,sp
	call	orig_pm_body,[d2,d3,a2],20
	add	4,sp
	movm	(sp),[d2,d3,a2,a3]
	rets
orig_pm_body:
	.byte	0xfc,0xaa,0x4c,0x7e,0x0d,0x62	# displaced: movbu (0x620d7e4c),d2
	jmp	pm_back

# Power hooks (only the two single-icache-line verified sites for minimal bring-up)
	.macro	POWER_HOOK kind, arg
	movm	[d2,d3,a2,a3,other],(sp)
	.ifnc	\arg,d1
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

# CameraCommon::shutDown (entry 0x6089dfad crosses 0x6089dfb0; hooked at +5 inside 0x6089dfb0..0x6089dfbf).
# Prologue movm+add -28,sp already ran; d1 is still the untouched shutdown reason.
_drv_tramp_off:
	POWER_HOOK 1, d1
	.byte	0x97,0x43,0x18,0xf1,0xe6	# displaced: mov a1,a3; mov a0,(24,sp); mov d1,a2
	jmp	off_back

# Card unmount entry 0x601b1ba7 (mirrors om5m2 0x601b3267; leads to msg 53 -> FS queue 0x22)
_drv_tramp_card:
	POWER_HOOK 2, d0
	.byte	0xfc,0xdc,0xe1,0xdf,0x20,0x60	# displaced: mov 0x6020dfe1,a0
	jmp	card_back

# CameraCommon::startSleep (entry 0x6089e09c crosses 0x6089e0a0; hooked at +6 inside 0x6089e0a0..0x6089e0af)
_drv_tramp_sleep:
	POWER_HOOK 3, d0
	.byte	0xfc,0xcc,0x03,0x01,0x01,0x00	# displaced: mov 0x10103,d0
	jmp	sleep_back

_drv_tramp_gate:
	POWER_HOOK 4, d0
	.byte	0x82,0xfc,0xcc,0x01,0x00,0x0c,0x00	# displaced: mov d0,d2; mov 0xc0001,d0
	jmp	gate_back

_drv_tramp_wake:
	POWER_HOOK 5, d2
	.byte	0x00,0x42,0x14,0x8f,0x23	# displaced: clr d0; mov d0,(20,sp); mov 35,d3
	jmp	wake_back

# ISP colour table override (ispdrv.c, E144 v1.2).
_drv_fw_mode_tone:
	mov	d0,a0
	mov	d1,a1
	mov	d1,d0
	add	-4,sp
	call	fw_mode_tone,[d2,d3,a2,a3],24
	add	4,sp
	mov	a0,d0
	rets

_drv_fw_mode_k:
	mov	d0,a0
	mov	d1,a1
	mov	(12,sp),d0
	add	-4,sp
	call	fw_mode_k,[d2,d3,a2,a3],24
	add	4,sp
	rets

# H2, register writer entry 0x60377ac3: a0 register base, a1 = S, a3 = ctx, d3 mask.
_drv_tramp_isp_w:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-20,sp
	mov	a3,(12,sp)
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

# H1, colour builder at 0x603e4160 (mov a0,d3 already ran at 0x603e415e): a0 = d3 = ctx.
_drv_tramp_isp_b:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	call	_drv_isp_builder,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xf1,0xef,0x53,0xf0,0x07	# displaced: mov d3,a3; inc4 a3; mov (a3),a1
	jmp	isp_b_back

# ---------------------------------------------------------------------------------------------------------------
# Lightweight Live ND32 (nddrv.c, E144 v1.2): max=5 (ND32), 1/8 s frame cap (max 4 s total), no custom merge.

# Exposure step selector at 0x60239b03: displaced cmp 3,d0; beq +15; cmp 4,d0.
_drv_tramp_nd:
	cmp	3,d0
	beq	1f
	cmp	4,d0
	beq	2f
	cmp	5,d0
	bne	3f
	extb	d2
	mov	d2,d1
	asl2	d1
	add	d2,d1				# 5 * d2 EV steps
	mov	(84,sp),a0
	movbu	d1,(a0)
	jmp	nd_done
1:	jmp	nd_three
2:	jmp	nd_four
3:	jmp	nd_bad

# Slowest frame Tv for Live ND at 0x60238f72 (movbu (29,a0),d0 already ran).
# With SH_LONG == 0: case 5 -> 768 (1/8 s, 4 s total max for 32 frames).
# With SH_LONG != 0 (OMKit ISEQ merge active): case 5 -> -256 (2 s, 60 s total max) and fastest frame clamped to 1/32 s (1280).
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
_drv_tramp_nd_slow:
	cmp	5,d0
	beq	1f
	cmp	1,d0
	beq	2f
	cmp	2,d0
	jmp	nd_slow_back
1:	mov	(_drv_nd_long+0x40000000),d0
	cmp	0,d0
	beq	3f
	ND_FAST
	mov	const_nd_two,d0			# 2 s
	jmp	nd_slow_store
3:	mov	const_nd_eighth,d0		# 1/8 s
	jmp	nd_slow_store
2:	jmp	nd_slow_one

# Shot ND number read (prop 7761) at 0x6023afe5: virtualize 4 -> SH_NUMBER (5 for ND32).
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

# Helper: find index of 1/8 s (768) in table a0 if ND steps > 4 EV (sum > 1152).
# off = stack bytes pushed by caller trampoline (4 or 8). Clobbers d0, d1, d2.
	.macro	ND_EIGHTH_SP off
	mov	(_drv_nd_long+0x40000000),d0
	cmp	0,d0
	bne	nd_none\@
	movhu	(8,a0),d2
	exth	d2
	movhu	(6,a0),d0
	exth	d0
	sub	d0,d2
	movbu	(20+\off,sp),d1
	clr	d0
nd_ev\@:
	cmp	0,d1
	beq	nd_evd\@
	add	d2,d0
	add	-1,d1
	bra	nd_ev\@
nd_evd\@:
	cmp	1152,d0
	ble	nd_none\@
	movbu	(21+\off,sp),d2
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

# frame -> total lookup at 0x60239b75 (a0=table, d2=orig result).
_drv_tramp_nd_total:
	add	-4,sp
	mov	d2,(0,sp)
	movbu	(26,sp),d0
	cmp	3,d0
	bcs	1f
	ND_EIGHTH_SP 4
	cmp	0,d0
	beq	1f
	movbu	(26,sp),d1
	cmp	d0,d1
	bcc	1f
	movbu	(24,sp),d1
	sub	d1,d0
	add	d0,d0
	movhu	(d0,a0),d2
	bra	2f
1:	mov	(0,sp),d2
2:	add	4,sp
	.byte	0xfc,0xa5,0x64,0x08,0x6b,0xa2	# displaced: mov (0xa26b0864),d1
	jmp	nd_total_back

# total -> frame lookup at 0x60239bf5 (a0=table, d1=2*result_idx, d2=orig result).
_drv_tramp_nd_frame:
	add	-8,sp
	mov	d2,(0,sp)
	lsr	1,d1
	mov	d1,(4,sp)
	movbu	(30,sp),d0
	cmp	3,d0
	bcs	1f
	ND_EIGHTH_SP 8
	cmp	0,d0
	beq	1f
	mov	(4,sp),d1
	cmp	d0,d1
	bcc	1f
	add	d0,d0
	movhu	(d0,a0),d2
	bra	2f
1:	mov	(0,sp),d2
2:	add	8,sp
	.byte	0xfc,0xa5,0x64,0x08,0x6b,0xa2	# displaced: mov (0xa26b0864),d1
	jmp	nd_frame_back

# Unified UI_VT hooks (shared by pictprof.c and nddrv.c).
# Method +8 read: d0=id, a0=obj, a1=where -> d0=0 ok. Passes caller return address (ra) to _drv_ui_read_fix.
_drv_ui_read:
	movm	[d2,d3,a2,a3],(sp)
	add	-12,sp				# (0,sp) calls slot, (28,sp) caller return address
	mov	d0,d2
	mov	a1,a2
	mov	orig_ui_read,a3
	calls	(a3)
	mov	d0,d3
	cmp	0,d3
	bne	1f
	mov	d2,d0
	exthu	d0
	mov	a2,d1
	add	-32,sp
	mov	(60,sp),a0			# arg 2: ra (28 + 32)
	mov	a0,(12,sp)
	call	_drv_ui_read_fix,[],0
	add	32,sp
1:	mov	d3,d0
	ret	[d2,d3,a2,a3],28

# Method +0 write: d0=id, d1=kind (0=value), a0=obj, a1=value.
_drv_ui_write:
	movm	[d2,d3,a2,a3],(sp)
	add	-24,sp				# (40,sp) caller return address
	mov	d0,(4,sp)
	mov	d1,(8,sp)
	mov	a0,(12,sp)
	mov	a1,(16,sp)
	add	-32,sp
	mov	a1,(12,sp)			# arg 2: value
	mov	(72,sp),a0			# arg 3: ra (40 + 32)
	mov	a0,(16,sp)
	call	_drv_ui_swallow,[],0
	add	32,sp
	cmp	0,d0
	beq	2f
	clr	d0
	ret	[d2,d3,a2,a3],40
2:	mov	(4,sp),d0
	mov	(8,sp),d1
	mov	(16,sp),a1
	cmp	0,d1
	bne	1f
	exthu	d0
	mov	a1,d1
	add	-32,sp
	mov	(72,sp),a0			# arg 2: ra (40 + 32)
	mov	a0,(12,sp)
	call	_drv_ui_write_fix,[],0
	add	32,sp
	mov	d0,(16,sp)
1:	mov	(4,sp),d0
	mov	(8,sp),d1
	mov	(12,sp),a0
	mov	(16,sp),a1
	mov	orig_ui_write,a3
	calls	(a3)
	mov	d0,d2
	add	-12,sp
	call	_drv_ui_after_write,[],0
	add	12,sp
	mov	d2,d0
	ret	[d2,d3,a2,a3],40

# Method +4 write4: d0=id, a0=obj, a1=value. Always kind 0.
_drv_ui_write4:
	movm	[d2,d3,a2,a3],(sp)
	add	-24,sp				# (40,sp) caller return address
	mov	d0,(4,sp)
	mov	d1,(8,sp)
	mov	a0,(12,sp)
	mov	a1,(16,sp)
	add	-32,sp
	clr	d1				# kind = 0
	mov	a1,(12,sp)			# arg 2: value
	mov	(72,sp),a0			# arg 3: ra (40 + 32)
	mov	a0,(16,sp)
	call	_drv_ui_swallow,[],0
	add	32,sp
	cmp	0,d0
	beq	2f
	clr	d0
	ret	[d2,d3,a2,a3],40
2:	mov	(4,sp),d0
	exthu	d0
	mov	(16,sp),d1
	add	-32,sp
	mov	(72,sp),a0			# arg 2: ra (40 + 32)
	mov	a0,(12,sp)
	call	_drv_ui_write_fix,[],0
	add	32,sp
	mov	d0,a1
	mov	(4,sp),d0
	mov	(12,sp),a0
	mov	orig_ui_write4,a3
	calls	(a3)
	mov	d0,d2
	add	-12,sp
	call	_drv_ui_after_write,[],0
	add	12,sp
	mov	d2,d0
	ret	[d2,d3,a2,a3],40

# Shooting parameter reader hook at 0x602c91e3: a0 is dead (displaced: mov (20,sp),a0; clr d2; mov d0,(28840,a0)).
_drv_tramp_take:
	mov	(20,sp),a0
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	a0,d0
	call	_drv_take_filter,[],0
	add	32,sp
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0x5c,0x14,0x08,0xfa,0x10,0xa8,0x70	# displaced: mov (20,sp),a0; clr d2; mov d0,(28840,a0)
	jmp	take_back

# ---------------------------------------------------------------------------------------------------------------
# Live ND32 ISEQ job-11 batched merge (nddrv.c, E144 v1.2).

# 0x6067e244: a frame into the composition: d0 0 light / 1 dark, d1 buffer id, a0 ISEQ ctx
# -> drv_ndp_frame(type, id, ctx): 0 firmware adds it, 1 taken (return 0 via ndp_frame_ret)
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

# 0x6067e865: job-11 request: a0 = {callback, context, parameters}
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

	.ifdef	OMK_DEBUG
	.global	_drv_tramp_ndp_ldone, _drv_tramp_ndp_ddone, _drv_tramp_ndp_alloc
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

# 0x6040dc41 (mov a0,(28,sp) already ran at 0x6040dc3f): displaced mov 39682,d3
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
	.byte	0xfc,0xcf,0x02,0x9b,0x00,0x00	# displaced: mov 39682,d3
	jmp	ndp_alloc_back

	.global	_drv_rename, _drv_dcache_inv_fw, _drv_fw_reset
_drv_rename:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	f_rename,[d2,d3,a2,a3],36
	add	4,sp
	rets

_drv_dcache_inv_fw:
	add	-4,sp
	call	f_dcache_inv,[d2,d3,a2,a3],28
	add	4,sp
	rets

_drv_fw_reset:
	add	-4,sp
	call	f_reset_request,[],0
	add	4,sp
	rets
	.endif

# End callback of OMKit's own job-11 merge request: a0 ctx, d0 result
_drv_tramp_ndp_done:
	movm	[d2,d3,a2,a3],(sp)
	add	-16,sp
	call	_drv_ndp_done,[],0
	add	16,sp
	ret	[d2,d3,a2,a3],16

_drv_fw_buf_addr:
	add	-4,sp
	call	f_buf_addr,[d2,d3,a2,a3],44
	add	4,sp
	rets

_drv_fw_nd_merge:
	mov	d0,a0
	add	-4,sp
	call	f_nd_merge,[a2],12
	add	4,sp
	exthu	d0
	rets

_drv_fw_buf_alloc:
	mov	d1,a0
	add	-4,sp
	call	f_buf_alloc,[d2,d3,a2,a3],52
	add	4,sp
	exthu	d0
	rets

_drv_fw_buf_release:
	add	-4,sp
	call	f_buf_release,[],4
	add	4,sp
	exthu	d0
	rets

_drv_fw_buf_free:
	add	-4,sp
	call	f_buf_free,[d2,d3,a2,a3],48
	add	4,sp
	exthu	d0
	rets

_drv_fw_nd_limit:
	mov	d0,a0
	add	-4,sp
	call	f_nd_limit,[d2,d3,a2,a3],44
	add	4,sp
	exthu	d0
	rets

# C3D_MAIN Color Creator renderer hook @ 0x60ccf624 (CPU 1, single icache line 0x60ccf620..0x60ccf62f).
# Caller frame: call 0x60ccf61d,[d2,d3,a2,a3],212. At 0x60ccf624, a0->a2 and mov 0x60f712d0,a1 already ran.
_drv_tramp_c3d:
	mov	_drv_edp_shared+0x40000000,a1
	mov	(4,a1),d0
	inc	d0
	mov	d0,(4,a1)
	movhu	(0x8050),d0
	mov	d0,(8,a1)
	add	-32,sp
	call	_drv_edp_draw,[],0
	add	32,sp
	cmp	0,d0
	beq	1f
	ret	[d2,d3,a2,a3],212
1:	mov	0x60f712d0,a1
	.byte	0x3c,0x20,0x18,0x85,0xf0	# displaced: mov sp,a0; add 24,a0; mov -16,d1
	jmp	c3d_back

# OpenVG 1.1 direct entries (editor.c, CPU 1). Addresses in fw.ld (identical to om5m2 fw 1.1).
_drv_vg_create_path:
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

_drv_vg_clear_path:
	add	-4,sp
	call	vg_clear_path,[d2,d3],12
	add	4,sp
	rets

_drv_vg_append:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	vg_append,[d2,d3,a2,a3],28
	add	4,sp
	rets

_drv_vg_draw_path:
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

_drv_vg_set_color:
	add	-4,sp
	call	vg_set_color,[d2,d3],12
	add	4,sp
	rets

_drv_vg_set_paint:
	add	-4,sp
	call	vg_set_paint,[d2,d3],12
	add	4,sp
	rets

_drv_vg_destroy_paint:
	add	-4,sp
	call	vg_destroy_paint,[d2],8
	add	4,sp
	rets

_drv_vg_seti:
	add	-4,sp
	call	vg_seti,[d2,d3],12
	add	4,sp
	rets

_drv_vg_setfv:
	mov	(12,sp),a0
	add	-4,sp
	call	vg_setfv,[d2,d3,a2],16
	add	4,sp
	rets

_drv_vg_setf:
	add	-4,sp
	call	vg_setf,[d2,d3],12
	add	4,sp
	rets

_drv_vg_load_identity:
	add	-4,sp
	call	vg_load_identity,[],4
	add	4,sp
	rets

_drv_vg_clear:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	vg_clear,[d2,d3,a2,a3],28
	add	4,sp
	rets

_drv_c3d_swap:
	add	-4,sp
	call	c3d_swap,[],4
	add	4,sp
	rets

# ---------------------------------------------------------------------------------------------------------------
# Allocator large-layout hook & setting 111 rebuild (pictprof.c, E144 v1.2).
# Stock callback of setting 111 (calls convention, no arguments, keeps d2, d3, a2, a3).
_drv_fw_mode_changed:
	add	-4,sp
	mov	f_mode_changed,a0
	calls	(a0)
	add	4,sp
	rets

# 0x60421e81 (single icache line 0x60421e80..0x60421e8f): d3 holds raw setting 111 (untouched since 0x60421d6a).
# drv_alloc_filter(&d3) may replace it with 12 (ALLOC_RAW_LARGE) when large layout is requested.
_drv_tramp_alloc:
	add	-8,sp
	mov	d3,(0,sp)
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
	mov	(0,sp),d3
	add	8,sp
	.byte	0x17,0xf1,0xef,0x8d,0x84,0x14	# displaced: extbu d3; mov d3,a3; mov d3,d1; mov d1,d0; extbu d0
	jmp	alloc_back

# SS_REC/ID_ST_SETVAL (0x0202) key handler @ 0x60efaa82 (calls (reg): d0=msg, a1=arg -> d0 next state, 0=stay).
_drv_tramp_cc_key:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	mov	a1,d1
	call	_drv_cc_key,[],0
	add	32,sp
	cmp	0,d0
	bne	1f
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xcf,0xf0,0xf8,0xfe,0xe4	# displaced: movm [d2,d3,a2,a3],(sp); add -28,sp
	jmp	cc_key_back
1:
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	clr	d0
	rets

# Direct-select 8s inactivity auto-exit timer (timer 500) @ 0x60d7da66 (single icache line 0x60d7da60..0x60d7da6f).
# Always stops timer 500 first (exact displaced call); skips posting EVT_END_DIRECT_SELECT (0x972b) in Film Look 0x0202.
_drv_tramp_cc_timer:
	call	f_gui_timer_stop,[d2,d3,a2,a3],24
	movm	[d2,d3,a2,a3,other],(sp)
	mov	psw,d2
	add	-4,sp
	mov	d2,(sp)
	add	-32,sp
	call	_drv_cc_timer_skip,[],0
	add	32,sp
	cmp	0,d0
	bne	1f
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	jmp	cc_timer_back
1:
	mov	(sp),d2
	add	4,sp
	mov	d2,psw
	movm	(sp),[d2,d3,a2,a3,other]
	jmp	cc_timer_done

_drv_gui_blk_read:
	mov	(12,sp),a0
	add	-4,sp
	call	f_gui_blk_read,[],4
	add	4,sp
	rets

_drv_gui_blk_write:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	f_gui_blk_write,[d2,a2],16
	add	4,sp
	rets

# ---------------------------------------------------------------------------------------------------------------
# Film grain hooks & firmware texture helpers (graindrv.c, E144 v1.2).

# S: blend-case selector @ 0x603e7f45 (a0 = ctx; caller frame [d2,a2],12).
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

# A: blend setup @ 0x6036b230 (shifted +2B for single icache line 0x6036b230..3f; mov (a2),a0 already ran).
_drv_tramp_grain_set:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	(a2),d0
	mov	d2,d1
	call	_drv_grain_set,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	.byte	0xf8,0x20,0x18,0xf8,0x64,0x08	# displaced: mov (24,a0),a0; movhu (8,a0),d1
	jmp	grain_set_back

# H2: tile node builder @ 0x603a0824 (builder sp holds record at +44, tile descriptor at +72).
_drv_tramp_grain_h2:
	movm	[d2,d3,a2,a3,other],(sp)
	mov	sp,a0
	add	48,a0				# builder sp above the 48 bytes movm saved
	mov	a0,d0
	add	-12,sp
	call	_drv_grain_tex_fill,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	sp,a0
	add	164,a0
	jmp	grain_h2_back

# H3: cleanup gate @ 0x60385ae6 (a0 = h).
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

# W: planner selector @ 0x60385a47 (a2 = h, a3 = P). Returns 0 (stock) or 1 (ours: ART planner then restore key).
_drv_tramp_grain_wl:
	add	-4,sp
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a2,d0
	call	_drv_grain_wl,[],0
	add	12,sp
	mov	d0,(48,sp)
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(sp),d0
	cmp	0,d0
	bne	1f
	add	4,sp
	mov	(11308,a2),d0
	cmp	12,d0
	jmp	grain_wl_back
1:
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

# D: detail block gate @ 0x6036b175 (a0 = ctx; caller frame [d2],4).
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

_drv_fw_tex_build:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fw_tex_build,[d2,d3,a2,a3],28
	add	4,sp
	mov	a0,d0
	rets

_drv_fw_tex_release:
	mov	d0,a0
	mov	d1,a1
	add	-4,sp
	call	fw_tex_release,[a2,a3],12
	add	4,sp
	rets

# ---------------------------------------------------------------------------------------------------------------
# USB PTP vendor operations (ptp.c). _drv_rename already exists above under .ifdef OMK_DEBUG.
	.global	_drv_tramp_ptp_reg, _drv_ptp_reg_fw

# Common tail of USB class registration (0x614b89a2, CPU 0): register our table, then run the displaced call 0x614b9fd2.
_drv_tramp_ptp_reg:
	add	-12,sp
	call	_drv_ptp_reg_all,[],0
	add	12,sp
	call	f_ptp_post,[],4
	jmp	ptp_reg_back

# 0x614bddde(d0 code, d1 phase, a0 handler, a1 flag) -> d0 (u16). C: code, phase, handler, flag
_drv_ptp_reg_fw:
	mov	(12,sp),a0
	mov	(16,sp),a1
	add	-4,sp
	call	imp_ptp_reg,[d2,d3,a2,a3],20
	add	4,sp
	rets

	.ifdef	OMK_DEBUG
	.global	_drv_key_api, _drv_dial_slot, _drv_dial_step, _drv_app_event
	.global	_drv_scheap_alloc, _drv_camera_common, _drv_hfw_job_off, _drv_hfw_executor, _drv_hfw_post
	.global	_drv_tramp_usb

_drv_key_api:
	add	-4,sp
	call	f_key_api,[d2,d3],16
	add	4,sp
	rets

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

_drv_app_event:
	add	-4,sp
	call	f_app_event,[d2],8
	add	4,sp
	rets

_drv_scheap_alloc:
	add	-4,sp
	call	f_scheap_alloc,[],4
	add	4,sp
	mov	a0,d0
	rets

_drv_camera_common:
	add	-4,sp
	call	f_camera_common,[],4
	add	4,sp
	mov	a0,d0
	rets

_drv_hfw_job_off:
	add	-12,sp
	mov	d1,(4,sp)
	clr	d1
	mov	d1,(8,sp)
	mov	d0,a0
	mov	1,d0
	mov	11,d1
	mov	f_shutdown,a1
	call	f_hfw_job_new,[d2,a2],20
	add	12,sp
	mov	a0,d0
	rets

_drv_hfw_executor:
	add	-4,sp
	call	f_hfw_executor,[],4
	add	4,sp
	mov	a0,d0
	rets

_drv_hfw_post:
	mov	d0,a0
	mov	d1,a1
	clr	d0
	add	-4,sp
	call	f_hfw_post,[d2,d3,a2,a3],28
	add	4,sp
	rets

# checkPcMode 0x60d120c7 replaces call f_usb_choice_get,[],0 (7 bytes)
_drv_tramp_usb:
	call	f_usb_choice_get,[],0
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
	jmp	usb_back

	.global	_drv_ptp_entry, _drv_ptp_send_fw, _drv_ptp_recv_len_fw, _drv_ptp_recv_fw

# Dispatcher 0x614be197 calls (a2) with a0=req, a1=resp; preserve all callee-saved registers & other.
_drv_ptp_entry:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	mov	a0,d0
	mov	a1,d1
	call	_drv_ptp_call,[],0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	rets

# 0x614bdf5e(d0 piece, d1 total, a0 buffer) -> d0 (u16)
_drv_ptp_send_fw:
	mov	(12,sp),a0
	add	-4,sp
	call	ptp_send,[d2,d3,a2,a3],24
	add	4,sp
	rets

# 0x614be021() -> d0 length
_drv_ptp_recv_len_fw:
	add	-4,sp
	call	ptp_recv_len,[d2,a2],16
	add	4,sp
	rets

# 0x614be097(d0 length, a0 buffer) -> d0 (u16)
_drv_ptp_recv_fw:
	mov	d1,a0
	add	-4,sp
	call	ptp_recv,[d2,d3,a2],20
	add	4,sp
	rets
	.endif
