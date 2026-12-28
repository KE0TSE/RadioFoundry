// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_RECEIVE_H
#define HD2_RECEIVE_H
#include "rf/at1846s/at1846s.h"

// A single owner supplies an initialized chip and simulated board paths.
// No hardware bus or GPIO callbacks are registered for this target.
typedef struct {
	at1846s_t *chip;
	void (*enable)(bool on);
	void (*band)(bool uhf);
} hd2_receiver_t;

bool hd2_receive(const hd2_receiver_t *rx, uint32_t hz, at1846s_mode_t mode, at1846s_bw_t bw);
bool hd2_receive_stop(const hd2_receiver_t *rx);

// Two measured points from the same ADC input. No extrapolation or low-voltage shutdown.
typedef struct {
	uint16_t low_raw, low_mv, high_raw, high_mv;
} hd2_scale_t;

bool hd2_battery_mv(const hd2_scale_t *scale, uint16_t raw, uint16_t *mv);
#endif
