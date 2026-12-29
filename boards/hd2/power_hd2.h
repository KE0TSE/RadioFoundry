// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_POWER_H
#define HD2_POWER_H
#include <stdbool.h>
#include <stdint.h>
#include "pins.h"

typedef struct {
	bool permitted, seen_on;
	uint8_t off_samples;
} hd2_switch_t;

static inline hd2_switch_t hd2_switch_init(uint32_t ddr, uint32_t dr)
{
	uint32_t hold = 1u << (HD2_PIN_HOLD - 32u);
	uint32_t sense = 1u << (HD2_PIN_SWITCH - 32u);
	return (hd2_switch_t){ .permitted = (ddr & (hold | sense)) == hold && (dr & hold) != 0 };
}

// Called at 100 ms intervals. An unrecognised board or a floating high
// input at boot must not shut down during recovery or the splash screen.
static inline bool hd2_switch_sample(hd2_switch_t *s, bool off)
{
	if (!off) {
		s->seen_on = true;
		s->off_samples = 0;
	} else if (s->permitted && s->seen_on && s->off_samples < 3) {
		s->off_samples++;
	}
	return s->off_samples < 3;
}
#endif
