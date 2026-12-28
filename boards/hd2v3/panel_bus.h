// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_PANEL_BUS_H
#define HD2_PANEL_BUS_H
#include "startup.h"

// No default pin mapping. The provider checks clocks, power and watchdog
// budget in service(). acquire() must return false with no lock held if
// the LCDC is not ready. finish() drains writes and restores keypad mux
// and lock even on error. All callbacks must be bounded and non-reentrant.
typedef struct {
	bool (*service)(void);
	bool (*acquire)(void);
	bool (*finish)(void);
	bool (*reset)(bool high);
	bool (*wait_ms)(uint32_t ms);
	void (*light)(uint8_t percent);
	// Explicit simulation candidate. No board default.
	uint32_t reset_low_ms;
	bool (*sample_inputs)(hd2_inputs_t *inputs); // optional, between LCD chunks
} hd2_panel_io_t;

static inline bool hd2_reset_candidate(uint32_t ms)
{
	return ms == 11 || ms == 20;
}

// Single owner. Use these instead of the raw startup API for the LCDC.
// The panel geometry is copied and its bus replaced by the HD2 adapter.
bool hd2_lcd_start(hd2_startup_t *state, const st7735_t *geometry, const hd2_panel_io_t *provider);
bool hd2_lcd_observe(hd2_startup_t *state, const hd2_sample_t *sample,
		     const hd2_scan_t *idle, const hd2_scan_t rows[4]);
#endif
