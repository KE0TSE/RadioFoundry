// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stdio.h>
#include "panel_bus.h"

static void capture(unsigned reg, unsigned value);
#define LCDC_WRITE(reg, v) capture((reg), (v))
#include "lcdc.c"

enum fault { OK, POWER, RESET, WAIT, BUSY, DRAIN, MID_FRAME };
static enum fault fault;
static bool locked, bgr;
static unsigned cmd, bytes, frames, starts, ends, level, resets, safe, lit;
enum { FRAME_BYTES = HD2_WIDTH * HD2_HEIGHT * 2 };

static uint16_t trace[2 * FRAME_BYTES + 1024];
static unsigned pos, elapsed, low_ms;
static bool record, compare;
static unsigned released_at, first_command, sleep_outs, last_sleep_out, fail_at;

void board_rf_safe(void)
{
	safe++;
}

static void capture(unsigned reg, unsigned v)
{
	assert(locked && resets == 3 && v <= 255);
	if (record || compare) {
		if (pos == 0) {
			assert(reg == 0 && v == first_command);
			assert(elapsed - released_at == (v == 0x11 ? 120u : 20u));
		}
		if (reg == 0 && v == 0x11) {
			if (first_command == 0x11)
				assert(elapsed - released_at >= 120);
			last_sleep_out = elapsed;
			sleep_outs++;
		}
		if (reg == 0 && v == 0x2c)
			assert(sleep_outs && elapsed - last_sleep_out >= 120);
		assert(pos < sizeof trace / sizeof *trace);
		uint16_t event = (reg << 8) | v;
		if (record)
			trace[pos] = event;
		else
			assert(trace[pos] == event);
		pos++;
	}
	if (reg == 0) {
		if (cmd == 0x2c)
			assert(bytes == FRAME_BYTES);
		cmd = v;
		if (cmd == 0x2c) {
			frames++;
			bytes = 0;
		}
		return;
	}
	assert(reg == 4);
	if (cmd != 0x2c)
		return;
	assert(bytes < FRAME_BYTES);
	if (frames == 1)
		assert(v == 0);
	else {
		unsigned center = 2 * (42 * HD2_WIDTH + 79);
		if (bytes == 0) assert(v == (bgr ? 0x18 : 0x08));
		if (bytes == 1) assert(v == (bgr ? 0x61 : 0x63));
		if (bytes == center) assert(v == (bgr ? 0x34 : 0xfc));
		if (bytes == center+1) assert(v == (bgr ? 0x1f : 0x06));
	}
	bytes++;
}

static bool service(void)
{
	return fault != POWER && !(fault == MID_FRAME && locked && cmd == 0x2c && bytes >= 64);
}

static bool acquire(void)
{
	assert(!locked);
	if (fault == BUSY)
		return false;
	starts++;
	locked = true;
	return true;
}

static bool finish(void)
{
	assert(locked);
	locked = false;
	ends++;
	return fault != DRAIN;
}

static bool reset_pin(bool high)
{
	assert(!locked && !level && high == (resets != 1));
	if (record || compare) {
		assert(resets < 3);
		assert(elapsed == (resets == 0 ? 0 : resets == 1 ? 11 : 11 + low_ms));
	}
	if (resets == 2)
		released_at = elapsed;
	resets++;
	return fault != RESET;
}

static bool wait_slice(uint32_t ms)
{
	assert(!locked && ms && ms <= 10);
	elapsed += ms;
	return fault != WAIT && !(fail_at && resets == 3 && elapsed - released_at == fail_at);
}

static void light(uint8_t percent)
{
	assert(!locked);
	if (percent) {
		assert(frames == 2 && bytes == FRAME_BYTES && percent == 35);
		lit++;
	}
	level = percent;
}

int main(void)
{
	static hd2_startup_t state;
	hd2_panel_io_t io = {service, acquire, finish, reset_pin, wait_slice, light, 20, NULL};
	st7735_t panel = {.width = HD2_WIDTH, .height = HD2_HEIGHT};
	hd2_panel_io_t broken = io;
	broken.finish = NULL;
	assert(!hd2_lcd_start(&state, &panel, &broken));
	panel.row_offset = 65535;
	assert(!hd2_lcd_start(&state, &panel, &io));
	panel.row_offset = 0;
	for (fault = POWER; fault <= MID_FRAME; fault++) {
		cmd = resets = bytes = frames = starts = ends = 0;
		assert(!hd2_lcd_start(&state, &panel, &io));
		assert(!state.active && !level && !lit && !locked && starts == ends);
		if (fault == MID_FRAME)
			assert(frames == 1 && bytes == 64);
		if (fault == DRAIN)
			assert(ends == 1);
		if (fault == BUSY || fault == POWER)
			assert(!starts);
	}
	fault = OK;
	for (unsigned type = 0; type < 4; type++) {
		unsigned count = 0;
		for (unsigned trial = 0; trial < 2; trial++) {
			record = trial == 0;
			compare = !record;
			first_command = type < 2 ? 0x11 : 0xfe;
			sleep_outs = 0;
			pos = elapsed = cmd = resets = bytes = frames = 0;
			panel.type = type;
			bgr = type == 3;
			io.reset_low_ms = low_ms = record ? 20 : 11;
			assert(hd2_lcd_start(&state, &panel, &io));
			assert(frames == 2 && bytes == FRAME_BYTES);
			assert(elapsed == low_ms + (type < 2 ? 371 : 171));
			assert(sleep_outs == (type < 2 ? 2u : 1u));
			if (record)
				count = pos;
			else
				assert(pos == count);
			hd2_stop(&state);
		}
		printf("Panel %u matched %u command/data writes for both reset pulses\n", type, count);
	}
	record = compare = false;
	io.reset_low_ms = 20;
	// Fail each recovery slice, including the last, before any bus access.
	panel.type = 0;
	for (fail_at = 10; fail_at <= 120; fail_at += 10) {
		starts = ends = resets = elapsed = 0;
		assert(!hd2_lcd_start(&state, &panel, &io));
		assert(resets == 3 && !starts && !ends && !locked && !level && !state.active);
	}
	fail_at = 0;
	puts("HD2 reset recovery passed 12 interrupted waits without bus access");
	hd2_sample_t sample = {0};
	hd2_scan_t idle = {.mux = 0x1fe00, .levels = 0x7f80}, rows[4];
	for (unsigned i = 0; i < 4; i++) {
		rows[i] = idle;
		rows[i].direction = 1u << (11+i);
		rows[i].levels &= ~rows[i].direction;
	}
	for (unsigned i = 0; i < 3; i++) {
		cmd = resets = bytes = frames = 0;
		fault = OK;
		panel.type = i ? 3 : 0;
		panel.force_rgb = i == 2;
		bgr = i == 1;
		assert(hd2_lcd_start(&state, &panel, &io));
		assert(state.active && level == 35 && starts == ends);
		assert(hd2_lcd_observe(&state, &sample, &idle, rows));
		assert(frames == 3 && bytes == FRAME_BYTES);
		fault = POWER;
		unsigned before = safe;
		assert(!hd2_lcd_observe(&state, &sample, &idle, rows));
		assert(!level && !state.active && !locked && safe > before && starts == ends);
	}
	puts("HD2 LCDC byte stream and fault checks passed");
}
