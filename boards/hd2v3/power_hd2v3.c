// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "receive.h"

// HR_C7000 ADC readings are 10 bits. Zero can mean a timeout. Exclude both rails.
// Feed only a successful conversion to display averaging once the divider is measured.
bool hd2_battery_mv(const hd2_scale_t *s, uint16_t raw, uint16_t *mv)
{
	if (!mv)
		return false;
	*mv = 0;
	if (!s || !s->low_raw || s->high_raw >= 1023 || s->low_raw >= s->high_raw ||
	    !s->low_mv || s->low_mv >= s->high_mv || raw < s->low_raw || raw > s->high_raw)
		return false;
	uint32_t span = s->high_raw - s->low_raw;
	uint32_t offset = (uint32_t)(raw - s->low_raw) * (s->high_mv - s->low_mv);
	*mv = (uint16_t)(s->low_mv + (offset + span / 2) / span);
	return true;
}
