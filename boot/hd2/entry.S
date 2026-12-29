/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
/* The HR_C7000 ROM header is at flash offset zero (hardware-dm32.md 1.2).
 * The GPS V2 ROM gave 0x03001000 as its normal entry on the bench. */

	.section .boot_header, "a"
	.long	0x0c646874
	.long	hd2_boot_entry

	.section .entry, "ax"
	.align	2
	.global	hd2_boot_entry
	.type	hd2_boot_entry, @function
hd2_boot_entry:
	psrclr	ie
	lrw	r0, 0x80000100		/* supervisor mode, exceptions enabled, interrupts off */
	mtcr	r0, psr
	lrw	r0, hd2_boot_stack_top
	mov	sp, r0
	jbsr	hd2_boot_target
	jmp	r0
	.size	hd2_boot_entry, . - hd2_boot_entry
