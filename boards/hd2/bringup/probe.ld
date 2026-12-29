/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
/* Loaded at the boot ROM's IRAM address. The usual crt0 uses empty copy ranges because code and data already live in RAM. */
ENTRY(Reset_Handler)
MEMORY { RAM (rwx) : ORIGIN = 0x10000, LENGTH = 0x8000 }

SECTIONS
{
	.text :
	{
		KEEP(*(.entry))
		. = 0x100;
		KEEP(*(.probe_id))
		*(.text .text.* .ramfunc .ramfunc.* .rodata .rodata.* .srodata .srodata.*)
		. = ALIGN(4);
	} >RAM
	.data :
	{
		*(.data .data.* .sdata .sdata.*)
		. = ALIGN(4);
	} >RAM
	.bss (NOLOAD) :
	{
		__bss_start = .;
		*(.bss .bss.* .sbss .sbss.* COMMON)
		. = ALIGN(4);
		__bss_end = .;
	} >RAM

	__ramfunc_load = __ramfunc_start;
	__ramfunc_start = ADDR(.text);
	__ramfunc_end = __ramfunc_start;
	__data_load = __data_start;
	__data_start = ADDR(.data);
	__data_end = __data_start;
	__ram_lo_bss_start = __bss_end;
	__ram_lo_bss_end = __bss_end;
	__modem_bss_start = __bss_end;
	__modem_bss_end = __bss_end;
	__stack_top = ORIGIN(RAM) + LENGTH(RAM);
	ASSERT(Reset_Handler == ORIGIN(RAM), "the boot ROM must enter at Reset_Handler")
	ASSERT(__bss_end <= __stack_top - 0x1000, "less than 4 KB remains for the stack")
}
