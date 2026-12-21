/* SPDX-License-Identifier: MIT */
/* the vDSO's image (vdso/vdso.c, linked by build.sh) */
	.section .rodata
	.balign 4
	.global vdso_image, vdso_image_end
vdso_image:
	.incbin "vdso.so"
vdso_image_end:
