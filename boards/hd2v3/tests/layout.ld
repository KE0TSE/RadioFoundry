/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 MM ComTech */
/* Link test only. Synthetic budgets within the draft's observed spans. */
ENTRY(Reset_Handler)
MEMORY
{
	FLASH (rx) : ORIGIN = 0x0300D000, LENGTH = 32K
	RAM (rwx) : ORIGIN = 0x00010000, LENGTH = 16K
}
__stack_top = ORIGIN(RAM) + LENGTH(RAM);
__stack_floor = __stack_top - 4096;
PHDRS
{
	rom PT_LOAD FLAGS(5);
	code PT_LOAD FLAGS(5);
	state PT_LOAD FLAGS(6);
}
SECTIONS
{
	.text :
	{
		KEEP(*(.entry))
		*(.text .text.* .rodata .rodata.* .srodata .srodata.*)
		. = ALIGN(4);
	} >FLASH :rom
	.ramfunc :
	{
		__ramfunc_start = .;
		*(.ramfunc .ramfunc.*)
		. = ALIGN(4);
		__ramfunc_end = .;
	} >RAM AT>FLASH :code
	__ramfunc_load = LOADADDR(.ramfunc);
	.data :
	{
		__data_start = .;
		*(.data .data.* .sdata .sdata.*)
		. = ALIGN(4);
		__data_end = .;
	} >RAM AT>FLASH :state
	__data_load = LOADADDR(.data);
	__payload_end = __data_load + SIZEOF(.data);
	.bss (NOLOAD) :
	{
		__bss_start = .;
		*(.bss .bss.* .sbss .sbss.* COMMON)
		. = ALIGN(8);
		__bss_end = .;
	} >RAM :state
	__ram_lo_bss_start = __bss_end;
	__ram_lo_bss_end = __bss_end;
	__modem_bss_start = __bss_end;
	__modem_bss_end = __bss_end;
}
ASSERT(Reset_Handler == 0x0300D000, "unexpected entry")
ASSERT(__payload_end <= ORIGIN(FLASH) + LENGTH(FLASH), "payload overflow")
ASSERT(__bss_end <= __stack_floor, "stack overlap")
ASSERT(board_rf_safe >= __ramfunc_start && board_rf_safe < __ramfunc_end, "shutdown outside RAM code")
ASSERT(((__ramfunc_load | __ramfunc_start | __ramfunc_end | __data_load | __data_start |
         __data_end | __bss_start | __bss_end) & 3) == 0, "unaligned startup range")
ASSERT(__ramfunc_end == __data_start && __data_end == __bss_start, "RAM gap")
ASSERT(__ramfunc_load + SIZEOF(.ramfunc) == __data_load, "load gap")
ASSERT(main >= ORIGIN(FLASH) && main < __ramfunc_load, "boot check outside XIP")
