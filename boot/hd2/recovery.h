// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_BOOT_RECOVERY_H
#define HD2_BOOT_RECOVERY_H

#include <stdbool.h>
#include <stdint.h>
#include "pins.h"

static inline bool hd2_boot_recovery(uint32_t keys, const volatile uint32_t *app_entry)
{
	// Honor the physical recovery chord before touching the application.
	if ((keys & HD2_UPDATE_MASK) == 0) {
		return true;
	}
	uint32_t first_word = *app_entry;
	return first_word == UINT32_MAX || first_word == 0;
}

#endif
