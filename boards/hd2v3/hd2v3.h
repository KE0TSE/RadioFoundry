// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2V3_H
#define HD2V3_H
#include <stdbool.h>
#include <stdint.h>
#include "quadrature.h"

// Passive observations only. A GPIO latch reading does not prove the pad is in GPIO mode.
typedef struct {
	uint32_t mux[3];
	uint32_t direction_b;
	uint32_t latch_b;
	uint32_t levels_b;
} hd2_sample_t;

typedef struct {
	quad_dec_t encoder;
	bool ptt, upper, top; // Measured active-low inputs. No TX action.
	uint8_t idle_keys;
	uint8_t changed_keys;	// XOR vs idle, bit 0/1/2 = PTB7/9/11. No polarity assumed.
	bool tracking;
} hd2_inputs_t;

// Apply relative clicks to a zero-based list. An empty list returns zero.
uint16_t hd2_wrap_channel(uint16_t index, uint16_t count, int32_t clicks);
void hd2_capture(hd2_sample_t *s);
// Zero-initialize the tracker. Start at rest. Right is positive, two transitions per click.
bool hd2_track(hd2_inputs_t *inputs, const hd2_sample_t *s);
// Returns PTB index for one isolated press with matching release, or -1 if ambiguous.
int hd2_identify(const hd2_sample_t *idle, const hd2_sample_t *held, const hd2_sample_t *released);

#endif
