/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
ENTRY(progress)
MEMORY { RAM (rx) : ORIGIN = 0x20000, LENGTH = 0x5ff0 }
SECTIONS {
    .text : {
        KEEP(*(.entry))
        *(.text .text.* .ramfunc .ramfunc.* .rodata .rodata.* .srodata .srodata.*)
        . = ALIGN(4);
    } > RAM
    .unexpected : { *(.data* .bss* .sdata* .sbss* COMMON) } > RAM
    ASSERT(SIZEOF(.unexpected) == 0, "must be stateless")
    ASSERT(progress == 0x20000, "entry moved")
}
