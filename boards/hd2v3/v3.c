// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// HD2 GPS V3.2.1, docs/spec/hardware-hd2v3.md section 7.
// Single caller, interrupts disabled, no concurrent keypad scanning.
#include "v3.h"
#include "panel_guard.h"
#include "pins.h"
#include "platform.h"
#include "hal_watchdog.h"
#include "hal_time.h"
#include "board.h"

_Static_assert(HRC_CPU_HZ == 168000000u && HRC_APB_HZ == 84000000u, "HD2 clock profile");
_Static_assert(HD2_BACKLIGHT_PIN == 0x0f + HD2_BACKLIGHT_PWM, "PWM pin");

static uint32_t armed_at;
static bool owned;
static bool off_pending, battery_first;
static uint32_t off_since;

static bool power_good(void)
{
	if (!hrc_pin_read(HD2_POWER_SENSE)) {
		off_pending = false;
		return true;
	}
	uint32_t now = hal_millis();
	if (!off_pending) {
		off_since = now;
		off_pending = true;
	}
	// Section 7.4: three intervals after the first observed change.
	return now - off_since < 3u * 170u;
}

static uint32_t remaining(void)
{
	// Record time before arming and round elapsed time up by one tick.
	// The only reader runs within a single watchdog period, even at wrap.
	uint32_t timeout = hal_watchdog_timeout_ms();
	uint32_t elapsed = hal_millis() - armed_at;
	return elapsed < timeout ? timeout - elapsed - 1u : 0;
}

static bool acquire(void)
{
	if (owned)
		return false;
	owned = true;
	return true;
}

static void release(void)
{
	owned = false;
}

static bool reset(bool high)
{
	hrc_pin_out(HD2_LCD_RESET, high);
	return true;
}

static bool wait_ms(uint32_t ms)
{
	// hal_delay_ms feeds the watchdog before the scheduler starts.
	hal_delay_us(ms * 1000u);
	return true;
}

static void light(uint8_t percent)
{
	static const hrc_backlight_t pwm = {
		.ch = HD2_BACKLIGHT_PWM, .cfg = 0x320, .rpt = 5, .period = HRC_APB_HZ / 5000u
	};
	if (!percent)
		REG32(PWM_BASE + 0x20u * HD2_BACKLIGHT_PWM) = 0;
	// Round diagnostic brightness to the nearest of ten nonzero steps.
	hrc_backlight_pwm(&pwm, ((percent + 5u) / 10u) * 10u);
}

static bool sample_inputs(hd2_inputs_t *inputs)
{
	hd2_sample_t sample = {0};
	sample.direction_b = REG32(GPIOB_BASE + GPIO_DDR);
	sample.levels_b = REG32(GPIOB_BASE + GPIO_EXT);
	return hd2_track(inputs, &sample);
}

static const hd2_guard_t profile = {
	.sample_inputs = sample_inputs,
	.pll = 0x040712, .div = 2, .gates = 0x00ff07ffu, .reserve_ms = 15,
	.power_good = power_good, .budget_ms = remaining,
	.try_lock = acquire, .unlock = release, .reset = reset,
	.wait_ms = wait_ms, .light = light, .reset_low_ms = 11
};

static const st7735_t panel = {
	.type = 0, .width = HD2_WIDTH, .height = HD2_HEIGHT,
	.col_offset = 0, .row_offset = 0, .madctl_xor = 0, .force_rgb = true
};

static hd2_guard_fault_t start_fault;

unsigned hd2_v3_start_fault(void)
{
	return start_fault;
}

static bool start_panel(hd2_startup_t *state)
{
	hrc_clock_init(); // Stops the inherited watchdog first.
	hrc_pin_out(HD2_POWER_HOLD, true);
	board_rf_safe();
	light(0);
	hd2_stop(state);
	start_fault = hd2_clock_fault(&profile);
	if (start_fault != HD2_GUARD_OK)
		return false;
	CLK_MGR_USB_SDIO = 0x00030006u;
	hrc_time_init();
	hrc_pin_in(HD2_POWER_SENSE);
	hrc_pin_in(HD2_ENCODER_A);
	hrc_pin_in(HD2_ENCODER_B);
	hrc_pin_in(HD2_TOP);
	hrc_pin_in(HD2_SIDE_UPPER);
	hrc_pin_in(HD2_PTT);
	off_pending = false;
	armed_at = hal_millis();
	hal_watchdog_start();
	start_fault = HD2_GUARD_WATCHDOG;
	if (hal_watchdog_timeout_ms() != 4000u)
		return false;
	// Establish GPIO idle before the first guard saves the shared mux.
	hrc_pin_out(HD2_PTC0, true);
	for (unsigned i = 0; i < 4; ++i)
		hrc_pin_in(HD2_KEY_COL_FIRST + i);
	for (unsigned i = 0; i < 4; ++i)
		hrc_pin_out(HD2_KEY_ROW_FIRST + i, true);
	IO_DIPLEX2 = (IO_DIPLEX2 | (0x3ffu << 9)) & ~(7u << 19);

	// ADC0..2 analog. Single caller before scheduling, no RTOS mutex needed.
	REG32(ADC_BASE) = 8;
	REG32(ADC_BASE) = 0;
	REG32(ADC_BASE + 0x28) = 0xa20;
	battery_first = true;

	// Never start an LCD transaction with the lower key already pulling DB0 low.
	start_fault = HD2_GUARD_MUX;
	if (!hrc_pin_read(HD2_SIDE_LOWER))
		return false;
	REG32(LCDC_BASE + 0x10) = 0x050505;
	REG32(LCDC_BASE + 0x14) = 0x050505;
	REG32(LCDC_BASE + 0x28) |= 1u;
	start_fault = HD2_GUARD_LCD;
	for (unsigned i = 0; i < 100000; ++i) {
		if (REG32(LCDC_BASE + 0x28) & 2u) {
			bool ok = hd2_guard_start(state, &panel, &profile);
			start_fault = hd2_guard_fault();
			return ok;
		}
	}
	return false;
}

bool hd2_v3_battery(uint16_t *mv)
{
	if (!mv)
		return false;
	*mv = 0;
	unsigned count = battery_first ? 1 : 10;
	uint32_t sum = 0;
	for (unsigned i = 0; i < count; ++i) {
		uint16_t raw = hrc_adc_read(HD2_BATTERY_ADC);
		if (!raw || raw >= 1023)
			return false;
		sum += raw;
	}
	// Truncate first to a whole ADC count, then to a whole 10 mV unit.
	*mv = (uint16_t)((sum / count * 993u / 1024u) * 10u);
	battery_first = false;
	return true;
}

static uint32_t last_draw, last_battery, lower_at;

// Only during bounded RF initialization, between completed delay slices.
bool hd2_setup_feed(void)
{
	if (!hd2_guard_idle())
		return false;
	armed_at = hal_millis();
	hal_watchdog_feed();
	return true;
}

static bool shutdown_panel(hd2_startup_t *state)
{
	hd2_stop(state); // The amplifier is off from here, before the hold goes.
	// Bus timing needs a running delay timer. Never let a mute keep the power on.
	hd2_weather_stop(state, hd2_clock_fault(&profile) == HD2_GUARD_OK);
	hrc_pin_out(HD2_POWER_HOLD, false);
	return false;
}

bool hd2_v3_start(hd2_startup_t *state)
{
	start_fault = HD2_GUARD_PROFILE;
	if (!state)
		return false;
	state->listening = false; // Nothing to mute if this start fails.
	if (!start_panel(state))
		return shutdown_panel(state);
	last_draw = hal_millis() - 100u;
	last_battery = last_draw - 1000u;
	return true;
}

static hd2_scan_t sample_c(void)
{
	return (hd2_scan_t){IO_DIPLEX2, REG32(GPIOC_BASE + GPIO_DDR),
			    REG32(GPIOC_BASE + GPIO_EXT)};
}

static bool lower_held(hd2_startup_t *state)
{
	if (hrc_pin_read(HD2_SIDE_LOWER))
		return false;
	state->lower_seen = true;
	lower_at = hal_millis();
	return true;
}

static bool redraw(hd2_startup_t *state, const hd2_sample_t *sample)
{
	const uint32_t mux = 0x3ffu << 9;
	hd2_scan_t idle = sample_c(), rows[4];
	if ((idle.mux & mux) != mux || (idle.direction & 0x7f80u) != 0x7800u ||
	    (idle.levels & 0x7800u) != 0x7800u)
		return false;
	if (lower_held(state))
		return hd2_guard_idle();
	for (unsigned i = 0; i < 4; ++i) {
		uint8_t pin = HD2_KEY_ROW_FIRST + i;
		hrc_pin_write(pin, false);
		hal_delay_us(10); // Provisional settle time, verify on the bench.
		rows[i] = sample_c();
		hrc_pin_write(pin, true);
		hal_delay_us(10);
	}
	// Check again after restoring the last row. A row-low sample can be a matrix key.
	if (lower_held(state))
		return hd2_guard_idle();
	if (state->lower_seen && hal_millis() - lower_at >= 1000u)
		state->lower_seen = false;
	return hd2_lcd_observe(state, sample, &idle, rows);
}

bool hd2_v3_poll(hd2_startup_t *state)
{
	if (!state || !state->active)
		return false;
	hd2_sample_t sample;
	hd2_capture(&sample);
	if (!power_good() || remaining() <= profile.reserve_ms || !hd2_track(&state->inputs, &sample))
		return shutdown_panel(state);
	uint32_t now = hal_millis();
	// Catch short presses between frames, only with all four rows high.
	if ((REG32(GPIOC_BASE + GPIO_EXT) & 0x7800u) == 0x7800u)
		lower_held(state);
	if (now - last_battery >= 1000u) {
		last_battery = now;
		// A failed conversion leaves the voltage field blank.
		hd2_v3_battery(&state->battery_mv);
	}
	if (now - last_draw >= 100u) {
		last_draw = now;
		if (!redraw(state, &sample) || !power_good() || remaining() <= profile.reserve_ms)
			return shutdown_panel(state);
		// Feed after a guarded frame or a healthy idle check while DB0 is held.
		armed_at = hal_millis();
		hal_watchdog_feed();
	}
	hal_delay_us(2000);
	return true;
}
