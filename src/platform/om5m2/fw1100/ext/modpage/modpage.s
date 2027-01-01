# MODPAGE: the functions the firmware's OK calls, one per row, a call into the firmware, the page the closing menu keeps
# and the one the opening menu goes to
	.text
	.global	_modpage_page_ok, _modpage_list_ok, _modpage_mods_ok, _modpage_sets_ok, _modpage_post, _modpage_kept, _modpage_keep, _modpage_opens

# d0: what the firmware does then - 0 nothing more, 4 the row's transition (it opens a list). Every other register as it came
	.irp	r,0,1,2,3,4
page\r:	mov	\r,d0
	bra	common
	.endr
	.irp	k,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
list\k:	mov	16+\k,d0
	bra	common
	.endr
	.irp	k,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
mods\k:	mov	32+\k,d0
	bra	common
	.endr
	.irp	k,0,1,2,3,4,5,6,7
sets\k:	mov	48+\k,d0
	bra	common
	.endr
common:
	movm	[d2,d3,a2,a3,other],(sp)
	add	-12,sp
	call	_modpage_ok,[],0
	mov	d0,(_modpage_then)		# the registers come back with the old d0
	add	12,sp
	movm	(sp),[d2,d3,a2,a3,other]
	mov	(_modpage_then),d0
	rets

# d0 event, d1 data
_modpage_post:
	add	-8,sp
	call	f_gui_post,[a2],64
	add	8,sp
	rets

# The closing menu keeps its tab and page in settings 1909 and 1910, and the next one opens there, at the next power-on too
# and without looking whether there is such a page: with ours kept and not loaded (no card, or not yet) MENU restarts the
# camera. So ours is never kept: the last page of the firmware's own is, in both places the closing code takes the page
# from. a3 -> the page's index, the tab's before it; registers free in both: d0 and a1 (a0 is the settings' object in the second)
	.macro	keep_page			# d0: the page to keep, from 1
	movhu	(a3),d0
	inc	d0
	mov	d0,a1
	movhu	(-2,a3),d0
	cmp	5,d0				# the Gear tab
	bne	9f
	mov	(_modpage_builtin),d0
	cmp	d0,a1
	bls	9f
	mov	d0,a1
9:	mov	a1,d0
	.endm

# Is it another than the one kept? Then on to the write
_modpage_kept:
	mov	(24,sp),a3			# displaced: 6 bytes
	mov	(36,sp),d1
	add	88,a3
	keep_page
	movhu	(a3),d0				# the mark for the next opening: 1 - ours, which is not kept; 0 - any other
	inc	d0
	sub	a1,d0
	mov	d0,(_modpage_left)
	mov	a1,d0
	cmp	d0,d1
	beq	1f
	jmp	menu_keep_write
1:	jmp	menu_keep_same

# The value to write, less one: the firmware adds it
_modpage_keep:
	keep_page
	mov	(a2),a2				# displaced: movhu (a3),d0; mov (a2),a2; mov d0,a1
	add	-1,d0
	mov	d0,a1
	jmp	menu_keep_on

# The menu opens by the settings: (4,sp) 1907, the start position, 0 - where it was; (12,sp) 1910, the page from 1
_modpage_opens:
	mov	(4,sp),d0
	cmp	0,d0
	bne	1f
	mov	(12,sp),d0
	movhu	(86,a3),d1
	add	-12,sp
	call	_modpage_reopen,[],0
	add	12,sp
	mov	1,d1
	jmp	menu_opens_on
1:	mov	(12,sp),d0			# displaced
	mov	1,d1
	sub	d1,d0
	jmp	menu_opens_on

	.section .rodata
	.align	2
_modpage_page_ok:
	.long	page0,page1,page2,page3,page4
_modpage_list_ok:
	.long	list0,list1,list2,list3,list4,list5,list6,list7,list8,list9,list10,list11,list12,list13,list14,list15
_modpage_mods_ok:
	.long	mods0,mods1,mods2,mods3,mods4,mods5,mods6,mods7,mods8,mods9,mods10,mods11,mods12,mods13,mods14,mods15
_modpage_sets_ok:
	.long	sets0,sets1,sets2,sets3,sets4,sets5,sets6,sets7
