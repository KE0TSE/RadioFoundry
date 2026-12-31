// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The frequency search's count by sweeping (freq_sweep.h)
#include "config.h"
#if CONFIG_FREQ_SEARCH	// the whole file
#include "radio/freq_sweep.h"

enum { IDLE, PASS, NEAR, AGAIN, DONE, NONE };
#define NEAR_STEP_HZ	6250u
#define NEAR_SIDE	6u		// steps on each side of the pass's best point
#define NEAR_N		(2u * NEAR_SIDE + 1u)
#define NEAR_LOSS_DB	16		// a signal halfway between two points of the pass reads this much lower
#define NEAR_DOWN_DB	20		// how far under its top a level still counts
#define AGAIN_MS	2000u		// how long a result is worth another look
#define PAST_STEPS	8u		// a near signal's own skirts: steps past the best before the pass ends

static struct {
	const freq_sweep_board_t *b;
	uint8_t state;
	bool tuned;
	uint8_t range;
	uint32_t at_hz, tune_ms;
	uint32_t best_hz;
	int16_t best;
	uint8_t past;		// steps since the best
	uint8_t i;		// NEAR
	int16_t lvl[NEAR_N];
	uint32_t found_hz, found_ms;	// the last result
} sw;

uint32_t freq_sweep_grid(uint32_t hz)
{
	static const struct { uint16_t step, within; } grids[] = { { 12500, 1600 }, { 5000, 2500 }, { 6250, 3125 } };
	uint32_t best = hz, best_d = UINT32_MAX;
	for (unsigned i = 0; i < sizeof grids / sizeof grids[0]; i++) {
		uint32_t g = (hz + grids[i].step / 2u) / grids[i].step * grids[i].step;
		uint32_t d = g > hz ? g - hz : hz - g;
		if (i == 0 && d <= grids[0].within) {
			return g;
		}
		if (i != 0 && d <= grids[i].within && d < best_d) {
			best_d = d;
			best = g;
		}
	}
	return best;
}

static void pass(void)
{
	sw.state = PASS;
	sw.tuned = false;
	sw.range = 0;
	sw.at_hz = sw.b->ranges[0].lo_hz;
	sw.best = INT16_MIN;
	sw.best_hz = 0;
	sw.past = 0;
}

void freq_sweep_start(const freq_sweep_board_t *b, uint32_t now_ms)
{
	sw.b = b;
	pass();
	if (sw.found_hz != 0 && now_ms - sw.found_ms < AGAIN_MS) {
		sw.state = AGAIN;
		sw.at_hz = sw.found_hz;
	}
}

static void over(uint8_t state)
{
	if (sw.state != IDLE) {
		sw.b->end();
	}
	sw.state = state;
	sw.tuned = false;
}

bool freq_sweep_running(void)
{
	return sw.state == PASS || sw.state == NEAR || sw.state == AGAIN;
}

static bool in_ranges(uint32_t hz)
{
	for (uint8_t i = 0; i < sw.b->count; i++) {
		if (hz >= sw.b->ranges[i].lo_hz && hz <= sw.b->ranges[i].hi_hz) {
			return true;
		}
	}
	return false;
}

// Around the best point, or nothing: what was heard isn't a transmitter close by
static void near_begin(void)
{
	if (sw.best < FREQ_SWEEP_MIN_DBM - NEAR_LOSS_DB) {
		over(NONE);
		return;
	}
	sw.state = NEAR;
	sw.i = 0;
}

// The next point to tune in the pass. False: it is over
static bool pass_next(void)
{
	const freq_sweep_range_t *r = &sw.b->ranges[sw.range];
	if (sw.at_hz + FREQ_SWEEP_STEP_HZ <= r->hi_hz) {
		sw.at_hz += FREQ_SWEEP_STEP_HZ;
		return true;
	}
	if (sw.best >= FREQ_SWEEP_NEAR_DBM || ++sw.range >= sw.b->count) {
		return false;
	}
	sw.at_hz = sw.b->ranges[sw.range].lo_hz;
	return true;
}

// The middle of what the levels stand on: each point weighs what it has over NEAR_DOWN_DB under the top, so both sides
// of the receiver's filter are compared, and a flat top doesn't matter. 0: too weak
static uint32_t near_center(void)
{
	int16_t top = FREQ_SWEEP_MIN_DBM - 1;
	for (uint8_t i = 0; i < NEAR_N; i++) {
		top = sw.lvl[i] > top ? sw.lvl[i] : top;
	}
	if (top < FREQ_SWEEP_MIN_DBM) {
		return 0;
	}
	int32_t sum = 0, at = 0;
	for (uint8_t i = 0; i < NEAR_N; i++) {
		int32_t w = sw.lvl[i] == INT16_MIN ? 0 : sw.lvl[i] - (top - NEAR_DOWN_DB);
		if (w > 0) {
			sum += w;
			at += w * ((int32_t)i - (int32_t)NEAR_SIDE);
		}
	}
	return (uint32_t)((int32_t)sw.best_hz + at * (int32_t)NEAR_STEP_HZ / sum);
}

static void found(uint32_t hz, uint32_t now_ms)
{
	over(DONE);
	sw.found_hz = hz;
	sw.found_ms = now_ms;
}

static void reading(int16_t dbm, uint32_t now_ms)
{
	switch (sw.state) {
	case PASS:
		if (dbm > sw.best) {
			sw.best = dbm;
			sw.best_hz = sw.at_hz;
			sw.past = 0;
		} else if (sw.past < 255u) {
			sw.past++;
		}
		if ((sw.best >= FREQ_SWEEP_NEAR_DBM && sw.past >= PAST_STEPS) || !pass_next()) {
			near_begin();
		}
		break;
	case NEAR:
		sw.lvl[sw.i++] = dbm;
		if (sw.i >= NEAR_N) {
			uint32_t hz = near_center();
			if (hz == 0) {
				over(NONE);
				break;
			}
			hz = freq_sweep_grid(hz);
			found(in_ranges(hz) ? hz : sw.best_hz, now_ms);
		}
		break;
	default:		// AGAIN
		if (dbm >= FREQ_SWEEP_MIN_DBM) {
			found(sw.at_hz, now_ms);
		} else {
			sw.found_hz = 0;
			pass();
		}
		break;
	}
}

uint8_t freq_sweep_step(uint32_t now_ms)
{
	if (!freq_sweep_running()) {
		return 0;
	}
	uint8_t wait = sw.state == PASS ? sw.b->settle_ms : sw.b->near_ms;
	if (sw.tuned) {
		uint32_t gone = now_ms - sw.tune_ms;
		if (gone < wait) {
			return (uint8_t)(wait - gone);
		}
		sw.tuned = false;
		reading(sw.b->level(), now_ms);
		if (!freq_sweep_running()) {
			return 0;
		}
		wait = sw.state == PASS ? sw.b->settle_ms : sw.b->near_ms;
	}
	uint32_t hz = sw.state == NEAR ? sw.best_hz + sw.i * NEAR_STEP_HZ - NEAR_SIDE * NEAR_STEP_HZ : sw.at_hz;
	if (!sw.b->tune(hz)) {
		if (sw.state == NEAR) {
			reading(INT16_MIN, now_ms);	// past the receiver's edge
			return freq_sweep_running();
		}
		over(NONE);		// no receiver now: the core asks again
		return 0;
	}
	sw.tuned = true;
	sw.tune_ms = now_ms;
	return wait != 0 ? wait : 1u;
}

int8_t freq_sweep_poll(uint32_t *hz)
{
	if (freq_sweep_running()) {
		return 0;
	}
	bool ok = sw.state == DONE;
	sw.state = IDLE;
	if (ok) {
		*hz = sw.found_hz;
	}
	return ok ? 1 : -1;
}

void freq_sweep_stop(void)
{
	if (freq_sweep_running()) {
		over(IDLE);
	}
	sw.state = IDLE;
	sw.found_hz = 0;
}
#endif
