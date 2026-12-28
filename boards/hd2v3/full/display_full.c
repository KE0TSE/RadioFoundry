// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The ST7735S-class panel on the SoC's LCD controller, and its backlight (docs/spec/hardware-hd2v3.md 7.2, 7.3).
//
// The lower side key holds data line 0 low, so nothing sent while it is down can be trusted, commands included. Rows
// due then are kept as a range and sent after the release (hd2_display_repair, from the key scan).
#include "display/st7735/st7735.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"

enum { WIDTH = 160, HEIGHT = 128 };
#define CONTROL_LINES (0x3fu << 3) // IO_DIPLEX2: the bus pins the keypad doesn't share

static bool ready;
static bool started;		// the panel took its set-up
static const uint8_t *frame;	// the core's buffer and colors, for a repair
static uint16_t colors[16];
static uint16_t stale_from, stale_to;	// rows not shown, none when equal

static void mark(uint16_t from, uint16_t to)
{
	if (stale_from == stale_to) {
		stale_from = from;
		stale_to = to;
		return;
	}
	stale_from = from < stale_from ? from : stale_from;
	stale_to = to > stale_to ? to : stale_to;
}

// With the bus lock.
static bool line_held(void)
{
	hd2_keypad_lines(true);
	hal_delay_us(10);
	bool held = !hrc_pin_read(HD2_SIDE_LOWER);
	hd2_keypad_lines(false);
	return held;
}

static void begin(void)
{
	hd2_lcdbus_lock();
}

static void end(void)
{
	hrc_lcdc_drain();
	hd2_lcdbus_unlock();
}

static void pixels(const uint16_t *px, uint32_t n, bool swap)
{
	(void)swap;	// this panel is RGB
	hrc_lcdc_pixels(px, n);
}

static void reset(bool high)
{
	hrc_pin_out(HD2_LCD_RESET, high);
}

static const st7735_bus_t bus = {
	.begin = begin, .end = end, .cmd = hrc_lcdc_cmd, .data = hrc_lcdc_data,
	.pixels = pixels, .reset = reset, .delay_ms = hal_delay_ms
};
static const st7735_t panel = {
	.bus = &bus, .type = 0, .width = WIDTH, .height = HEIGHT, .force_rgb = true
};

// With the bus lock. The set-up is repeated if the key went down during it.
static bool start(void)
{
	if (started)
		return true;
	if (line_held())
		return false;
	st7735_init(&panel);
	st7735_invert(&panel, false);
	started = !line_held();
	return started;
}

static void send(uint16_t from, uint16_t to)
{
	hd2_lcdbus_lock();
	if (!start() || line_held()) {
		mark(from, to);
	} else {
		st7735_write_rows_indexed(&panel, frame, colors, from, to);
		if (line_held())
			mark(from, to);
	}
	hd2_lcdbus_unlock();
}

void hd2_display_repair(void)
{
	if (stale_from == stale_to || frame == NULL)
		return;
	hd2_lcdbus_lock();
	uint16_t from = stale_from, to = stale_to;
	stale_from = stale_to = 0;
	if (from != to)
		send(from, to);
	hd2_lcdbus_unlock();
}

static void init(void)
{
	uint32_t s = hrc_irq_save();
	IO_DIPLEX2 &= ~CONTROL_LINES;
	hrc_irq_restore(s);
	hd2_keypad_lines(false);
	hrc_lcdc_start();
	REG32(LCDC_BASE + 0x10) = 0x050505;	// section 7.2, slower than the shared value
	REG32(LCDC_BASE + 0x14) = 0x050505;
	hd2_lcdbus_lock();
	start();
	hd2_lcdbus_unlock();
	ready = true;
}

static void flush(const void *fb, const uint16_t *palette, uint16_t from, uint16_t to)
{
	if (!ready || fb == NULL || from >= to)
		return;
	hd2_lcdbus_lock();
	frame = fb;
	for (unsigned i = 0; i < 16; ++i)
		colors[i] = palette[i];
	send(from, to);
	hd2_lcdbus_unlock();
}

static void set_backlight(uint8_t percent)
{
	static const hrc_backlight_t pwm = {
		.ch = HD2_BACKLIGHT_PWM, .cfg = 0x320, .rpt = 5, .period = HRC_APB_HZ / 5000u
	};
	if (percent == 0)
		REG32(PWM_BASE + 0x20u * HD2_BACKLIGHT_PWM) = 0;
	hrc_backlight_pwm(&pwm, percent);
}

const hal_display_t hd2_full_display = {
	.width = WIDTH, .height = HEIGHT, .bpp = 4,
	.init = init, .flush_indexed = flush, .set_backlight = set_backlight
};
