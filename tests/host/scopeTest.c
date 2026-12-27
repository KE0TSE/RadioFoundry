// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The spectrum scope's sweep (core/radio/scope.c, docs/spec/radio-features.md 2.4): the bins' frequencies, the limits on
// what the UI asks for, a sweep's levels, a new band at the next sweep, and the batch a poll sweeps
#include <stdio.h>
#include <string.h>
#include "radio/scope.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static void testBins(void)
{
	scope_cfg_t c = { .center_hz = 146520000u, .step_hz = 12500u, .dwell_ms = 50u, .bins = 128u, .listen = 0 };
	CHECK(scope_bin_hz(&c, 64) == 146520000u, "the middle bin is the center");
	CHECK(scope_bin_hz(&c, 0) == 146520000u - 64u * 12500u, "the first bin");
	CHECK(scope_bin_hz(&c, 127) == 146520000u + 63u * 12500u, "the last bin");
	CHECK(scope_bin_hz(&c, 128) == 0, "past the last bin");
	c.center_hz = 300000u;	// near 0: the bins below it read 0 (no frequency)
	c.step_hz = 10000u;
	CHECK(scope_bin_hz(&c, 34) == 0 && scope_bin_hz(&c, 35) == 10000u, "below 0 Hz: %u", (unsigned)scope_bin_hz(&c, 35));
	c.center_hz = 0;
	CHECK(scope_bin_hz(&c, 64) == 0, "no center, no frequency");
}

static void testFixed(void)
{
	scope_cfg_t w = { .center_hz = 446000000u, .step_hz = 1u, .dwell_ms = 1u, .bins = 2u, .listen = 7 };
	scope_cfg_t c = scope_cfg_fixed(w);
	CHECK(c.step_hz == SCOPE_STEP_MIN_HZ && c.dwell_ms == SCOPE_DWELL_MIN_MS && c.bins == SCOPE_BINS_MIN && c.listen == 1,
	      "held at the bottom");
	w.step_hz = 50000000u;
	w.dwell_ms = 60000u;
	w.bins = 255u;
	c = scope_cfg_fixed(w);
	CHECK(c.step_hz == SCOPE_STEP_MAX_HZ && c.dwell_ms == SCOPE_DWELL_MAX_MS && c.bins == SCOPE_BINS_MAX, "held at the top");
	CHECK(c.center_hz == 446000000u, "the center kept");
}

static void testSweep(void)
{
	scope_t s;
	scope_cfg_t w = { .center_hz = 446000000u, .step_hz = 12500u, .dwell_ms = 50u, .bins = 16u, .listen = 0 };
	scope_begin(&s, &w);
	CHECK(s.next == 0 && s.sweeps == 0 && scope_point_hz(&s) == 446000000u - 8u * 12500u, "a sweep starts at the bottom");
	for (uint8_t i = 0; i < 16; i++) {
		int16_t dbm = i == 8 ? -60 : i == 3 ? INT16_MIN : (int16_t)(-125 + i);
		bool end = scope_put(&s, dbm, &w);
		CHECK(end == (i == 15), "bin %u ends the sweep: %d", i, end);
	}
	CHECK(s.sweeps == 1 && s.next == 0, "one sweep");
	CHECK(s.level[8] == (uint8_t)(-60 + SCOPE_DBM_OFFSET) && s.level[3] == 0 && s.level[0] == 35, "levels kept");
	CHECK(scope_peak_bin(&s) == 8, "the peak: %u", scope_peak_bin(&s));
	scope_put(&s, -300, &w);	// held at 1: still a reading
	CHECK(s.level[0] == 1, "below the scale: %u", s.level[0]);

	// The UI asks for another band: it counts from the next sweep, and the old levels go
	for (uint8_t i = 1; i < 16; i++)
		scope_put(&s, -100, &w);
	CHECK(s.cfg.center_hz == 446000000u, "the same band");
	w.center_hz = 145000000u;
	for (uint8_t i = 0; i < 15; i++)
		scope_put(&s, -100, &w);
	CHECK(s.cfg.center_hz == 446000000u && s.level[0] == 60, "the sweep finishes on its own band");
	scope_put(&s, -100, &w);
	CHECK(s.cfg.center_hz == 145000000u && s.level[0] == 0 && s.level[8] == 0, "the next sweep is the new band, cleared");
	// A dwell change only: the levels stay
	s.level[5] = 77;
	w.dwell_ms = 120u;
	for (uint8_t i = 0; i < 16; i++)
		scope_put(&s, INT16_MIN, &w);
	w.center_hz = 0;
	CHECK(s.cfg.dwell_ms == 120u, "the new dwell");
	scope_begin(&s, &w);
	CHECK(scope_point_hz(&s) == 0, "no center: nothing to sweep");
}

static void testBatch(void)
{
	scope_cfg_t c = { .center_hz = 1, .step_hz = 12500u, .dwell_ms = 50u, .bins = 128u };
	CHECK(scope_batch(&c) == SCOPE_BATCH_MS / 50u, "50 ms: %u", scope_batch(&c));
	c.dwell_ms = 1000u;
	CHECK(scope_batch(&c) == 1, "a long dwell: one point between returns");
	c.dwell_ms = 0;
	c.bins = 16;
	CHECK(scope_batch(&c) == 16, "never past a sweep");
}

static void testDisplay(void)
{
	scope_cfg_t c = { .center_hz = 146520000u, .step_hz = 12500u, .bins = 64 };
	CHECK(scope_matches(&c, c.center_hz, c.step_hz, 64), "same grid");
	CHECK(!scope_matches(&c, c.center_hz + 1, c.step_hz, 64), "pending pan");
	CHECK(!scope_matches(&c, c.center_hz, 25000u, 64), "pending zoom");
	CHECK(!scope_matches(&c, c.center_hz, c.step_hz, 63), "pending resize");
	for (unsigned n = SCOPE_BINS_MIN; n <= SCOPE_BINS_MAX; n++) {
		c.bins = (uint8_t)n;
		CHECK(scope_span_hz(c.bins, c.step_hz, false) == c.center_hz - scope_bin_hz(&c, 0), "low %u", n);
		CHECK(scope_span_hz(c.bins, c.step_hz, true) == scope_bin_hz(&c, c.bins - 1) - c.center_hz, "high %u", n);
	}
}

int main(void)
{
	testDisplay();
	testBins();
	testFixed();
	testSweep();
	testBatch();
	printf("scopeTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
