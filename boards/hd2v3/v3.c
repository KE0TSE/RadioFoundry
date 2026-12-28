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

static const hd2_guard_t profile = {
	.pll = 0x040712, .div = 2, .gates = UINT32_MAX, .reserve_ms = 15,
	.power_good = power_good, .budget_ms = remaining,
	.try_lock = acquire, .unlock = release, .reset = reset,
	.wait_ms = wait_ms, .light = light, .reset_low_ms = 11
};

static const st7735_t panel = {
	.type = 0, .width = HD2_WIDTH, .height = HD2_HEIGHT,
	.col_offset = 0, .row_offset = 0, .madctl_xor = 0, .force_rgb = true
};

bool hd2_v3_start(hd2_startup_t *state)
{
	if (!state)
		return false;
	hrc_clock_init(); // Stops the inherited watchdog first.
	hrc_pin_out(HD2_POWER_HOLD, true);
	board_rf_safe();
	light(0);
	hd2_stop(state);
	if ((CLK_MGR_CTRL & 0xc000000eu) != 0xc0000002u ||
	    (CLK_MGR_PLL & HRC_PLL_FIELDS) != profile.pll ||
	    (CLK_MGR_DIV & 15u) != profile.div || CLK_MGR_GATES != profile.gates)
		return false;
	CLK_MGR_USB_SDIO = 0x00030006u;
	hrc_time_init();
	hrc_pin_in(HD2_POWER_SENSE);
	off_pending = false;
	armed_at = hal_millis();
	hal_watchdog_start();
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

	REG32(LCDC_BASE + 0x10) = 0x050505;
	REG32(LCDC_BASE + 0x14) = 0x050505;
	REG32(LCDC_BASE + 0x28) |= 1u;
	for (unsigned i = 0; i < 100000; ++i)
		if (REG32(LCDC_BASE + 0x28) & 2u)
			return hd2_guard_start(state, &panel, &profile);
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
