// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "boot_check.h"

// Temporary link only. No board I/O. Keep a known initialized word in .data.
static volatile unsigned sentinel = 0x12345678u;
extern const uint8_t __ramfunc_load[], __payload_end[];
extern const uint8_t __ramfunc_start[], __data_start[], __bss_start[], __bss_end[];

int main(void)
{
	hd2_boot_result_t result = hd2_boot_check(__ramfunc_load,
		(uintptr_t)__payload_end - (uintptr_t)__ramfunc_load,
		__ramfunc_start, (uintptr_t)__bss_end - (uintptr_t)__ramfunc_start,
		(uintptr_t)__data_start - (uintptr_t)__ramfunc_start,
		(uintptr_t)__bss_start - (uintptr_t)__data_start);
	if (result != HD2_BOOT_OK)
		return result;
	return sentinel == 0x12345678u ? HD2_BOOT_OK : HD2_BOOT_DATA;
}
