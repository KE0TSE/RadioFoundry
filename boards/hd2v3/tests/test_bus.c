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

void board_rf_safe(void)
{
	safe++;
}

static void capture(unsigned reg, unsigned v)
{
	assert(locked && resets == 3 && v <= 255);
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
	resets++;
	return fault != RESET;
}

static bool wait_slice(uint32_t ms)
{
	assert(!locked && ms && ms <= 10);
	return fault != WAIT;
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
	hd2_panel_io_t io = {service, acquire, finish, reset_pin, wait_slice, light};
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
