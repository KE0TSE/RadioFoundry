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
static unsigned off_reads;

static bool power_good(void)
{
	if (!hrc_pin_read(HD2_POWER_SENSE))
		off_reads = 0;
	else if (off_reads < 3)
		off_reads++;
	return off_reads < 3;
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
	off_reads = 0;
	if (hrc_pin_read(HD2_POWER_SENSE)) {
		hal_delay_us(50000);
		if (hrc_pin_read(HD2_POWER_SENSE))
			return false;
	}
	armed_at = hal_millis();
	hal_watchdog_start();
	if (hal_watchdog_timeout_ms() != 4000u)
		return false;
	// The caller must supply idle keypad data pins. The guard checks
	// readiness and takes ownership of control and data for each transfer.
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
	uint32_t sum = 0;
	for (unsigned i = 0; i < 10; ++i) {
		uint16_t raw = hrc_adc_read(HD2_BATTERY_ADC);
		if (!raw || raw >= 1023)
			return false;
		sum += raw;
	}
	// Ten samples and 10 mV per scaled unit cancel. Round only once.
	*mv = (uint16_t)((sum * 993u + 512u) / 1024u);
	return true;
}
