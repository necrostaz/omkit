# HELLOX: a firmware call as the driver's thunks make it (thunks.s _drv_sleep). The call's 32-bit PC-relative field is
# in the extension's second relocation list (tools/mkmod.py --ext): the loader corrects it by the image's address
	.text
	.global	_hellox_nap
_hellox_nap:
	add	-4,sp
	call	f_sleep,[d2],8
	add	4,sp
	rets
