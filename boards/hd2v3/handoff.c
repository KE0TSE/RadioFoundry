// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "handoff.h"

bool hd2_reset_state(uint32_t psr, uint32_t sp, uint32_t floor, uint32_t top)
{
	return psr == 0x80000100u && sp == top && floor < top && !((floor | top) & 7u);
}

uint32_t hd2_remaining_ms(const hd2_watchdog_sample_t *sample)
{
	if (!sample || !sample->bounded || sample->high > 7 || !sample->max_hz)
		return 0;
	// docs/spec/watchdog.md 2.1. The 35-bit count ends at overflow.
	// Disregard reset latency. The numerator fits in 45 bits.
	uint64_t load = ((uint64_t)sample->high << 32) | sample->low;
	uint64_t ticks = (UINT64_C(1) << 35) - load;
	uint64_t ms = ticks * 1000 / sample->max_hz;
	if (sample->age_ms >= ms)
		return 0;
	ms -= sample->age_ms;
	return ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}
