// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include "platform.h"
#include "recovery.h"

// Use the reported factory IAP entry (fenfir/hd2_infodump, Developer Handbook
// ch. 2). The first stage leaves clocks and the flash controller as the ROM left
// them. The two destinations perform their own initialization.
extern const uint32_t hd2_app_entry[];
extern const uint8_t hd2_iap_entry[];

uintptr_t hd2_boot_target(void)
{
	DAC_DATA_B = 0;
	DAC_PD_CTRL |= DAC_B_OFF;
	REG32(GPIOB_BASE + GPIO_DDR) &= ~HD2_UPDATE_MASK;
	hrc_barrier();

	uint32_t keys = REG32(GPIOB_BASE + GPIO_EXT);
	return hd2_boot_recovery(keys, hd2_app_entry) ?
	       (uintptr_t)hd2_iap_entry : (uintptr_t)hd2_app_entry;
}
