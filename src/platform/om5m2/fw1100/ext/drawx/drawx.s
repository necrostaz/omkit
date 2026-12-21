# DRAWX: the jump's target and two calls into the firmware
	.text
	.global	_drawx_tramp, _drawx_setting, _drawx_method

# In place of the first two instructions of the screen's action: drawx_key decides, then they run here and the action goes
# on with its registers as they came - or it returns 0, "nothing to do", for a key of ours
_drawx_tramp:
	add	-32,sp
	mov	d0,(12,sp)
	mov	d1,(16,sp)
	mov	a0,(20,sp)
	mov	a1,(24,sp)
	call	_drawx_key,[],0
	cmp	0,d0
	bne	1f
	mov	(12,sp),d0
	mov	(16,sp),d1
	mov	(20,sp),a0
	mov	(24,sp),a1
	add	32,sp
	.byte	0xcf,0xf0,0xf8,0xfe,0xc8	# displaced: movm [d2,d3,a2,a3],(sp); add -56,sp
	jmp	pm_action_on
1:	clr	d0
	add	32,sp
	rets

# d0 id -> d0: the firmware's raw settings read
_drawx_setting:
	add	-4,sp
	call	f_setting_read,[],4
	add	4,sp
	rets

# d0 a method, d1 its object
_drawx_method:
	movm	[d2,d3,a2,a3],(sp)
	mov	d0,a1
	mov	d1,a0
	add	-8,sp
	calls	(a1)
	add	8,sp
	movm	(sp),[d2,d3,a2,a3]
	rets
