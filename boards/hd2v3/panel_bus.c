// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "panel_bus.h"
#include "board.h"
#include "platform.h"
#include <stddef.h>

static hd2_panel_io_t io;
static bool failed, held, reset_low, released, ready;
static uint32_t release_wait;
static hd2_startup_t *owner;

static bool service(void)
{
	if (!failed && !io.service())
		failed = true;
	return !failed;
}

static void begin(void)
{
	if (held || !ready || !service()) {
		failed = true;
		return;
	}
	if (!io.acquire()) {
		// The provider may already have released the keypad lock.
		board_rf_safe();
		failed = true;
		return;
	}
	held = true;
}

static void end(void)
{
	// Finish even after a service failure in the middle of a transfer.
	if (!held)
		return;
	if (!io.finish())
		failed = true;
	held = false;
	// A failed transfer may have lost RF output state during release.
	if (failed)
		board_rf_safe();
}

static void command(uint8_t c)
{
	if (held && service())
		hrc_lcdc_cmd(c);
}

static void data(const uint8_t *p, uint32_t n)
{
	if (held && service())
		hrc_lcdc_data(p, n);
}

static void pixels(const uint16_t *p, uint32_t n, bool swap)
{
	if (!held || !service())
		return;
	// The indexed driver sends at most 32 pixels per chunk. Only sample
	// the independent port B inputs here, never the shared keypad lines.
	if (owner && io.sample_inputs && !io.sample_inputs(&owner->inputs)) {
		failed = true;
		return;
	}
	if (!swap) {
		hrc_lcdc_pixels(p, n);
		return;
	}
	for (uint32_t i = 0; i < n; i++) {
		uint16_t c = p[i];
		uint16_t bgr = (c >> 11) | (c & 0x07e0u) | ((c & 31u) << 11);
		hrc_lcdc_pixels(&bgr, 1);
	}
}

static void reset(bool high)
{
	if (!service())
		return;
	if (!io.reset(high))
		failed = true;
	else {
		released = high && reset_low;
		reset_low = !high;
		ready = false;
	}
}

static void wait_ms(uint32_t ms)
{
	// HD2 section 7.2 holds reset high for 11 ms before asserting it.
	if (!ready && !released && !reset_low)
		ms = 11;
	if (reset_low) {
		if (ms != 20) {
			failed = true;
			return;
		}
		ms = io.reset_low_ms;
	}
	// ST7735S v1.3 section 9.17 note 7. The first command of the
	// standard sequence is Sleep Out. Keep the bus free during recovery.
	if (released) {
		if (ms < release_wait)
			ms = release_wait;
		released = false;
		ready = true;
	}
	while (ms && service()) {
		uint32_t part = ms > 10 ? 10 : ms;
		if (!io.wait_ms(part))
			failed = true;
		ms -= part;
	}
}

static void light(uint8_t percent)
{
	if (!percent)
		owner = NULL;
	io.light(percent && service() ? percent : 0);
}

static bool complete(hd2_startup_t *s)
{
	if (!held && service())
		return true;
	end();
	hd2_stop(s);
	return false;
}

bool hd2_lcd_start(hd2_startup_t *s, const st7735_t *geometry, const hd2_panel_io_t *provider)
{
	static const st7735_bus_t bus = {begin, end, command, data, pixels, reset, wait_ms};
	hd2_stop(s);
	if (!s || !geometry || geometry->col_offset > HD2_WIDTH ||
	    geometry->row_offset > HD2_HEIGHT || !provider || !provider->service || !provider->acquire ||
	    !provider->finish || !provider->reset || !provider->wait_ms || !provider->light ||
	    !hd2_reset_candidate(provider->reset_low_ms))
		return false;
	io = *provider;
	failed = reset_low = released = ready = false;
	release_wait = geometry->type < 2 ? 120u : 20u;
	io.light(0);
	st7735_t panel = *geometry;
	panel.bus = &bus;
	if (!service() || !hd2_start(s, &panel, light) || !complete(s))
		return false;
	owner = s;
	return true;
}

bool hd2_lcd_observe(hd2_startup_t *s, const hd2_sample_t *sample,
		     const hd2_scan_t *idle, const hd2_scan_t rows[4])
{
	if (!s || owner != s || !service()) {
		hd2_stop(s);
		return false;
	}
	return hd2_observe(s, sample, idle, rows) && complete(s);
}
