/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
ENTRY(hd2_boot_entry)
MEMORY
{
	FLASH (rx) : ORIGIN = hd2_flash_base, LENGTH = hd2_app_entry - hd2_flash_base
}

/* Use the end of the first 192 KB of SRAM, the same window as the app. */
hd2_boot_stack_top = 0x00040000;

SECTIONS
{
	.boot_header ORIGIN(FLASH) : { KEEP(*(.boot_header)) } > FLASH
	.text hd2_stage_entry :
	{
		KEEP(*(.entry))
		*(.text .text.* .rodata .rodata.* .srodata .srodata.*)
	} > FLASH

	.state (NOLOAD) : { *(.data .data.* .sdata .sdata.* .bss .bss.* .sbss .sbss.* COMMON) } > FLASH

	ASSERT(SIZEOF(.boot_header) == 8, "HD2 ROM header must contain the marker and entry address")
	ASSERT(hd2_boot_entry == hd2_stage_entry, "HD2 reset code must be at the address in the ROM header")
	ASSERT(SIZEOF(.state) == 0, "HD2 first stage has no data or BSS initialization")
	ASSERT(ORIGIN(FLASH) + hd2_update_size <= hd2_iap_base, "HD2 candidate overlaps the factory IAP entry")
}
