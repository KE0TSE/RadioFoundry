// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_STARTUP_H
#define HD2_STARTUP_H
#include "front_panel.h"
#include "hd2v3.h"

// Caller keeps the buffer alive until hd2_stop. No allocation or live key scanning.
typedef struct {
	uint8_t frame[HD2_WIDTH * HD2_HEIGHT / 2];
	hd2_inputs_t inputs;
	uint16_t keys, battery_mv, rf_id;
	bool rf_id_read, rf_id_ok;
	uint8_t signal[7], noise[7], valid, channel;
	bool listening, rx_failed;
	bool sound_on, squelch_open, speaker_open; // MENU, noise, amplifier
	bool active, lower_seen; // DB0 press retained for display after release
} hd2_startup_t;

bool hd2_start(hd2_startup_t *state, const st7735_t *candidate, void (*light)(uint8_t));
bool hd2_observe(hd2_startup_t *state, const hd2_sample_t *sample,
		 const hd2_scan_t *idle, const hd2_scan_t rows[4]);
void hd2_stop(hd2_startup_t *state);
#endif
