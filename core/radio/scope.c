// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The spectrum scope's sweep (scope.h)
#include <string.h>
#include "scope.h"

scope_t radio_scope;
volatile scope_cfg_t radio_scope_want;

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

scope_cfg_t scope_cfg_fixed(scope_cfg_t want)
{
	scope_cfg_t c = want;
	c.bins = (uint8_t)clamp_u32(want.bins, SCOPE_BINS_MIN, SCOPE_BINS_MAX);
	c.step_hz = clamp_u32(want.step_hz, SCOPE_STEP_MIN_HZ, SCOPE_STEP_MAX_HZ);
	c.dwell_ms = (uint16_t)clamp_u32(want.dwell_ms, SCOPE_DWELL_MIN_MS, SCOPE_DWELL_MAX_MS);
	c.listen = want.listen != 0;
	return c;
}

uint32_t scope_bin_hz(const scope_cfg_t *c, uint8_t i)
{
	if (c->center_hz == 0 || i >= c->bins)
		return 0;
	int64_t hz = (int64_t)c->center_hz + ((int64_t)i - (int64_t)(c->bins / 2u)) * (int64_t)c->step_hz;
	return hz <= 0 || hz > UINT32_MAX ? 0 : (uint32_t)hz;
}

static void take(scope_t *s, const scope_cfg_t *want)
{
	scope_cfg_t c = *want;	// one copy: the UI may be writing it
	s->cfg = scope_cfg_fixed(c);
}

void scope_begin(scope_t *s, const scope_cfg_t *want)
{
	memset(s, 0, sizeof *s);
	take(s, want);
}

uint32_t scope_point_hz(const scope_t *s)
{
	if (s->cfg.center_hz == 0)
		return 0;
	return scope_bin_hz(&s->cfg, s->next);
}

bool scope_put(scope_t *s, int16_t dbm, const scope_cfg_t *want)
{
	if (s->next < SCOPE_BINS_MAX) {
		int v = dbm == INT16_MIN ? 0 : dbm + SCOPE_DBM_OFFSET;
		s->level[s->next] = (uint8_t)(dbm == INT16_MIN ? 0 : v < 1 ? 1 : v > 255 ? 255 : v);
	}
	s->next++;
	if (s->next < s->cfg.bins)
		return false;
	s->next = 0;
	s->sweeps++;
	if (want != NULL) {
		scope_cfg_t old = s->cfg;
		take(s, want);
		if (old.center_hz != s->cfg.center_hz || old.step_hz != s->cfg.step_hz || old.bins != s->cfg.bins)
			memset(s->level, 0, sizeof s->level);	// another band: the old levels mean nothing there
	}
	return true;
}

uint8_t scope_batch(const scope_cfg_t *c)
{
	uint32_t n = c->dwell_ms != 0 ? SCOPE_BATCH_MS / c->dwell_ms : c->bins;
	return (uint8_t)(n < 1u ? 1u : n > c->bins ? c->bins : n);
}

uint8_t scope_peak_bin(const scope_t *s)
{
	uint8_t best = 0;
	for (uint8_t i = 1; i < s->cfg.bins && i < SCOPE_BINS_MAX; i++)
		if (s->level[i] > s->level[best])
			best = i;
	return best;
}
