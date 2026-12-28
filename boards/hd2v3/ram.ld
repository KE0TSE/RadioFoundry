/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 MM ComTech */
ENTRY(Reset_Handler)
MEMORY { RAM (rwx) : ORIGIN = 0x10000, LENGTH = 0x48000 }
PHDRS {
	code PT_LOAD FLAGS(5);
	state PT_LOAD FLAGS(6);
}
SECTIONS {
	.text : {
		KEEP(*(.entry))
		*(.text .text.* .rodata .rodata.* .srodata .srodata.*)
		*(.ramfunc .ramfunc.*)
		. = ALIGN(4);
	} >RAM :code
	.data : {
		*(.data .data.* .sdata .sdata.*)
		. = ALIGN(4);
	} >RAM :state
	__load_end = .;
	/* crt0 has no copies to perform. The ROM places initialized bytes in RAM. */
	__ramfunc_load = __load_end;
	__ramfunc_start = __load_end;
	__ramfunc_end = __load_end;
	__data_load = __load_end;
	__data_start = __load_end;
	__data_end = __load_end;
	.bss (NOLOAD) : {
		__bss_start = .;
		*(.bss .bss.* .sbss .sbss.* COMMON)
		. = ALIGN(8);
		__bss_end = .;
	} >RAM :state
	__ram_lo_bss_start = .;
	__ram_lo_bss_end = .;
	__modem_bss_start = .;
	__modem_bss_end = .;
	.stack (NOLOAD) : {
		__stack_floor = .;
		. += 8192;
		__stack_top = .;
	} >RAM :state
}
ASSERT(Reset_Handler == 0x10000, "wrong RAM entry")
ASSERT(__stack_top <= 0x57fff && __bss_end == __stack_floor, "unsafe stack")
ASSERT(__load_end == __bss_start, "unexpected gap")
