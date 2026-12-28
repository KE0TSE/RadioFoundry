// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stdio.h>
#include "boot_check.h"

// Host only. Read the ELF fixture's load bytes and reset model from stdin.
int main(void)
{
	_Alignas(4) static uint8_t load[16384], ram[16384];
	size_t code, data, used;
	assert(scanf("%zu %zu %zu", &code, &data, &used) == 3 && getchar() == '\n');
	assert(used <= sizeof ram && code < used && data < used - code);
	size_t copied = code + data;
	assert(fread(load, 1, copied, stdin) == copied);
	assert(fread(ram, 1, used, stdin) == used && getchar() == EOF);
	assert(hd2_boot_check(load, copied, ram, used, code, data) == HD2_BOOT_OK);
	assert(hd2_boot_check(load, copied-1, ram, used, code, data) == HD2_BOOT_LAYOUT);
	assert(hd2_boot_check(load, copied, ram, copied, code, data) == HD2_BOOT_LAYOUT);
	assert(hd2_boot_check(load, copied, ram, used, SIZE_MAX, data) == HD2_BOOT_LAYOUT);
	assert(hd2_boot_check(load, copied, ram+1, used-1, code, data) == HD2_BOOT_LAYOUT);
	for (size_t i = 0; i < used; i++) {
		hd2_boot_result_t expected = i < code ? HD2_BOOT_RAM_CODE :
		                             i < copied ? HD2_BOOT_DATA : HD2_BOOT_BSS;
		ram[i] ^= 1;
		assert(hd2_boot_check(load, copied, ram, used, code, data) == expected);
		ram[i] ^= 1;
	}
	assert(hd2_boot_check(load, copied, ram, used, code, data) == HD2_BOOT_OK);
	printf("Boot check rejected %zu single-byte faults (%zu code, %zu data, %zu BSS)\n",
	       used, code, data, used - copied);
}
