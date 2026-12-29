// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include <stdio.h>

#include "../../boot/hd2/recovery.h"

int main(void)
{
	const uint32_t released = UINT32_MAX;
	const uint32_t ptt = 1u << 11;
	const uint32_t sk1 = 1u << 9;
	const uint32_t present = 1u;
	const uint32_t erased = UINT32_MAX;
	const uint32_t zero = 0;
	if (hd2_boot_recovery(released, &present) ||
	    hd2_boot_recovery(released & ~ptt, &present) ||
	    hd2_boot_recovery(released & ~sk1, &present) ||
	    !hd2_boot_recovery(released & ~(ptt | sk1), NULL) ||
	    !hd2_boot_recovery(released, &erased) ||
	    !hd2_boot_recovery(released, &zero)) {
		fputs("hd2BootTest: invalid recovery selection\n", stderr);
		return 1;
	}
	puts("hd2BootTest: all passed");
	return 0;
}
