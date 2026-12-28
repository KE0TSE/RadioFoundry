// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The spectrum scope (Tools > Spectrum scope, docs/spec/radio-features.md 2.3): the receiver's level across a band of
// frequencies around a center, swept one point at a time by the radio core while the receiver is idle. No hardware
// here: the radio core (radio_sm.c) tunes the board to each point (hal_radio_t.scope_tune), reads its level a dwell
// later (scope_level) and puts it in.
//
// The UI writes what it wants into radio_scope_want and starts the scope (radio_req_scope); each sweep starts from a
// copy of it, so a change takes effect at the next sweep. radio_scope holds the last level of every bin; seq moves on
// each batch, so the UI knows when to draw
#ifndef RADIO_SCOPE_H
#define RADIO_SCOPE_H

#include <stdint.h>
#include <stdbool.h>

#define SCOPE_BINS_MIN		16u
#define SCOPE_BINS_MAX		128u
#define SCOPE_STEP_MIN_HZ	1000u
#define SCOPE_STEP_MAX_HZ	1000000u
// A receiver's level can take tens of milliseconds to follow a retune (the slowest measured so far: 35-50 ms), so a
// point is read at least this long after its tune. The radio task tunes, goes on with its polls, and reads once the dwell has passed
#define SCOPE_DWELL_MIN_MS	40u
#define SCOPE_DWELL_MAX_MS	250u
#define SCOPE_DWELL_DEFAULT_MS	50u
#define SCOPE_DBM_OFFSET	160	// level[]: dBm + this (1..255), 0 = no reading (a frequency the receiver can't tune)
// Listen (and dual watch): the receiver goes back to its channel after about this long of points
#define SCOPE_BATCH_MS		400u

typedef struct {
	uint32_t center_hz;	// the frequency at bin bins / 2
	uint32_t step_hz;	// between bins
	uint16_t dwell_ms;	// the receiver settles this long at a point before its level is read
	uint8_t bins;
	uint8_t listen;		// 1: back on the channel between batches, and the sweep pauses while it is heard
} scope_cfg_t;

typedef struct {
	scope_cfg_t cfg;	// this sweep's
	uint8_t level[SCOPE_BINS_MAX];
	uint8_t next;		// the next bin read
	uint16_t sweeps;	// sweeps finished
	uint16_t seq;		// moves on each batch
} scope_t;

extern scope_t radio_scope;			// the radio task's: read by the UI
extern volatile scope_cfg_t radio_scope_want;	// the UI's: copied at each sweep's start

// want made valid: bins, step and dwell held to their ranges, a center of 0 left 0 (no sweep)
scope_cfg_t scope_cfg_fixed(scope_cfg_t want);
// Only display samples from the requested frequency grid.
static inline bool scope_matches(const scope_cfg_t *c, uint32_t center, uint32_t step, uint8_t bins)
{
	return center != 0 && c->center_hz == center && c->step_hz == step && c->bins == bins;
}

// Distances from the center bin to the first and last samples.
static inline uint32_t scope_span_hz(uint8_t bins, uint32_t step, bool upper)
{
	unsigned mid = bins / 2u;
	return bins == 0 ? 0 : (upper ? bins - 1u - mid : mid) * step;
}

// Bin i's frequency (0 below the bottom of the scale)
uint32_t scope_bin_hz(const scope_cfg_t *c, uint8_t i);
// A new scope: every bin cleared, the first sweep from want
void scope_begin(scope_t *s, const scope_cfg_t *want);
// The next point's frequency; 0: nothing to sweep (center 0)
uint32_t scope_point_hz(const scope_t *s);
// The level read at that point (INT16_MIN: not tunable): stored, and on to the next. At the end of a sweep the next
// starts from want (NULL: the same). True when a sweep ended
bool scope_put(scope_t *s, int16_t dbm, const scope_cfg_t *want);
// How many points between returns to the channel when listening (at least 1, at most a sweep)
uint8_t scope_batch(const scope_cfg_t *c);
// The strongest bin (0 when none read)
uint8_t scope_peak_bin(const scope_t *s);

#endif
