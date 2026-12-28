// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_PANEL_GUARD_H
#define HD2_PANEL_GUARD_H
#include "panel_bus.h"

// Single caller before scheduling. All callbacks must be bounded. The
// board supplies a validated clock profile and already configured LCDC.
// budget_ms returns a fresh conservative lower bound, zero if unknown.
// reserve_ms covers the longest step including cleanup and timing error.
typedef struct {
	uint32_t pll, div, gates, reserve_ms;
	bool (*power_good)(void);
	uint32_t (*budget_ms)(void);
	bool (*try_lock)(void);
	void (*unlock)(void);
	bool (*reset)(bool);
	bool (*wait_ms)(uint32_t);
	void (*light)(uint8_t);
} hd2_guard_t;

bool hd2_guard_start(hd2_startup_t *state, const st7735_t *panel, const hd2_guard_t *profile);
#endif
