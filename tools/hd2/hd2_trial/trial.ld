/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
ENTRY(Reset_Handler)
MEMORY {
    FLASH (rx) : ORIGIN = 0x0300D000, LENGTH = 4096
    RAM (rwx) : ORIGIN = 0x10000, LENGTH = 0x8000
}
SECTIONS {
    .text : {
        KEEP(*(.entry))
        . = 0x100;
        KEEP(*(.trial_id))
        *(.text .text.* .rodata .rodata.* .srodata .srodata.*)
        . = ALIGN(4);
    } >FLASH
    .ramfunc : {
        __ramfunc_start = .;
        *(.ramfunc .ramfunc.*)
        . = ALIGN(4);
        __ramfunc_end = .;
    } >RAM AT>FLASH
    __ramfunc_load = LOADADDR(.ramfunc);
    .data : {
        __data_start = .;
        *(.data .data.* .sdata .sdata.*)
        . = ALIGN(4);
        __data_end = .;
    } >RAM AT>FLASH
    __data_load = LOADADDR(.data);
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } >RAM
    __ram_lo_bss_start = __bss_end;
    __ram_lo_bss_end = __bss_end;
    __modem_bss_start = __bss_end;
    __modem_bss_end = __bss_end;
    __stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(Reset_Handler == ORIGIN(FLASH), "wrong entry")
    ASSERT(__bss_end <= __stack_top - 0x1000, "stack too small")
}
