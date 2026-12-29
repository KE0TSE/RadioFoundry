// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_FM_LEVELS_H
#define HD2_FM_LEVELS_H
#include <stddef.h>
#include "fm_tx.h"
#include "modem/hrc7000/hrc7000.h"

// Chapter 9 of the HD2 handbook lists the four DAC counts and two driver
// codes. The split between Low and Medium is an unmeasured bench hypothesis.
// Keep the other FM settings identical across the four measurements.
#define HD2_PROFILE(n, dac, drv) { .level = n, .hz = 462637500u, .apc = dac, .driver = drv, \
	.center = 128, .balance = HRC7000_MODCAL_DEFAULT, .limiter = HRC7000_FM_TX_LIMIT_DEF, .mic_db = 0 }
static const hd2_fm_cal_t hd2_levels[] = {
	HD2_PROFILE(0,  96,  8),
	HD2_PROFILE(1, 256,  8),
	HD2_PROFILE(2, 512, 15),
	HD2_PROFILE(3,1024, 15),
};
#undef HD2_PROFILE
#define HD2_LEVEL_COUNT (sizeof hd2_levels / sizeof hd2_levels[0])

static inline const hd2_fm_cal_t *hd2_level_for(uint8_t level)
{
	return level < HD2_LEVEL_COUNT ? &hd2_levels[level] : NULL;
}

static inline const hd2_fm_cal_t *hd2_drive_for(uint16_t drive)
{
	for (unsigned i = 0; i < HD2_LEVEL_COUNT; i++)
		if (drive == hd2_levels[i].apc)
			return &hd2_levels[i];
	return NULL;
}
#endif
