// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_BOOT_CHECK_H
#define HD2_BOOT_CHECK_H
#include <stddef.h>
#include <stdint.h>

typedef enum {
	HD2_BOOT_OK,
	HD2_BOOT_LAYOUT,
	HD2_BOOT_RAM_CODE,
	HD2_BOOT_DATA,
	HD2_BOOT_BSS
} hd2_boot_result_t;

// Contiguous test layout only. The caller supplies trusted readable spans.
// Run from XIP before any code writes globals or uses a RAM routine.
static inline hd2_boot_result_t hd2_boot_check(const volatile uint8_t *load, size_t load_bytes,
		const volatile uint8_t *ram, size_t ram_bytes, size_t code_bytes, size_t data_bytes)
{
	if (!load || !ram || !code_bytes || !data_bytes || code_bytes >= load_bytes ||
	    data_bytes != load_bytes - code_bytes || load_bytes >= ram_bytes ||
	    (((uintptr_t)load | (uintptr_t)ram | code_bytes | data_bytes | ram_bytes) & 3u))
		return HD2_BOOT_LAYOUT;

	for (size_t i = 0; i < load_bytes; i++)
		if (ram[i] != load[i])
			return i < code_bytes ? HD2_BOOT_RAM_CODE : HD2_BOOT_DATA;
	for (size_t i = load_bytes; i < ram_bytes; i++)
		if (ram[i])
			return HD2_BOOT_BSS;
	return HD2_BOOT_OK;
}
#endif
