// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The frequency search's count (hal_freq_search_t.count_*) on a radio without a frequency counter: the receiver swept over
// the board's ranges for the strongest signal, through the board's spectrum scope hooks (docs/spec/radio-features.md 2.4).
// One sweep at a time, in the radio task.
#ifndef RADIO_FREQ_SWEEP_H
#define RADIO_FREQ_SWEEP_H

#include <stdint.h>
#include <stdbool.h>

#define FREQ_SWEEP_STEP_HZ	25000u
#define FREQ_SWEEP_MIN_DBM	(-80)	// a pass that heard nothing stronger found nothing (freq_search.h FS_RSSI_MIN)
#define FREQ_SWEEP_NEAR_DBM	(-50)	// this strong ends the pass, once the level is falling again

typedef struct {
	uint32_t lo_hz, hi_hz;		// swept from lo to hi, both included
} freq_sweep_range_t;

typedef struct {
	bool (*tune)(uint32_t hz);	// hal_radio_t.scope_tune, scope_level and scope_end
	int16_t (*level)(void);
	void (*end)(void);
	const freq_sweep_range_t *ranges;	// in the order that they are swept
	uint8_t count;
	uint8_t settle_ms;		// from a tune to its reading in the pass
	uint8_t near_ms;		// the same around the signal found, where the levels are compared
} freq_sweep_board_t;

// Start a count. Soon after one that found something it first looks there again, so the core's second count is quick
void freq_sweep_start(const freq_sweep_board_t *b, uint32_t now_ms);
// One reading and one tune at most, when due. The milliseconds to the next call, 0: no sweep runs
uint8_t freq_sweep_step(uint32_t now_ms);
// hal_freq_search_t.count_poll and count_stop
int8_t freq_sweep_poll(uint32_t *hz);
void freq_sweep_stop(void);
bool freq_sweep_running(void);
// The channel that a measured center belongs to: 12.5 kHz steps first, else the nearest of 5 and 6.25 kHz ones
uint32_t freq_sweep_grid(uint32_t hz);

#endif
