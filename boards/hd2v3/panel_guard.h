// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_PANEL_GUARD_H
#define HD2_PANEL_GUARD_H
#include "panel_bus.h"

// First fault since the last guarded start. Shutdown preserves it.
// A clear result says nothing about input validation outside this guard.
typedef enum {
	HD2_GUARD_OK,
	HD2_GUARD_PROFILE,
	HD2_GUARD_PANEL,
	HD2_GUARD_POWER,
	HD2_GUARD_WATCHDOG,
	HD2_GUARD_CLOCK,
	HD2_GUARD_PLL,
	HD2_GUARD_DIVIDER,
	HD2_GUARD_GATES,
	HD2_GUARD_LOCK,
	HD2_GUARD_MUX,
	HD2_GUARD_LCD,
	HD2_GUARD_RESTORE,
	HD2_GUARD_RESET,
	HD2_GUARD_WAIT
} hd2_guard_fault_t;

hd2_guard_fault_t hd2_guard_fault(void);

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
	uint32_t reset_low_ms;
	bool (*sample_inputs)(hd2_inputs_t *inputs); // optional, between LCD chunks
} hd2_guard_t;

// Reuse the measured clock checks at entry and during transfers.
hd2_guard_fault_t hd2_clock_fault(const hd2_guard_t *p);
// Validate idle hardware before feeding when DB0 is held by the lower key.
bool hd2_guard_idle(void);
bool hd2_guard_start(hd2_startup_t *state, const st7735_t *panel, const hd2_guard_t *profile);
#endif
