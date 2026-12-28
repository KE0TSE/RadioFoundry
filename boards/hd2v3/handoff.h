// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_HANDOFF_H
#define HD2_HANDOFF_H
#include <stdbool.h>
#include <stdint.h>

// Inputs for offline replay only. Age is an upper bound from the last
// confirmed reload, including any time in the loader and reset routine.
// Unknown reload or age must leave bounded false. No register access.
typedef struct {
	bool bounded;
	uint32_t high, low, max_hz;
	uint64_t age_ms;
} hd2_watchdog_sample_t;

uint32_t hd2_remaining_ms(const hd2_watchdog_sample_t *sample);

// Exact contract of the test reset trace just before jbsr main.
// This does not describe the loader's state on entry to Reset_Handler.
bool hd2_reset_state(uint32_t psr, uint32_t sp, uint32_t floor, uint32_t top);
#endif
