// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "panel_guard.h"
#include "platform.h"

// Save control ownership across each transfer. PTC0 remains untouched.
#define LCD_MUX (0xffffu << 3)
static uint32_t saved_mux;
#define DATA_MUX (0xffu << 9)
#define LCD_STATUS REG32(LCDC_BASE + 0x28u)
static hd2_guard_t guard;
static bool locked;
// Remaining explicit delays in the candidate ST7735 sequence.
// The provider must still account for elapsed CPU and bus time.
static uint32_t waits_left;

static hd2_guard_fault_t fault;

hd2_guard_fault_t hd2_guard_fault(void)
{
	return fault;
}

static bool fail(hd2_guard_fault_t cause)
{
	if (fault == HD2_GUARD_OK)
		fault = cause;
	return false;
}

static bool bus_ready(uint32_t expected)
{
	if ((IO_DIPLEX2 & LCD_MUX) != expected)
		return fail(HD2_GUARD_MUX);
	return (LCD_STATUS & 3u) == 3u || fail(HD2_GUARD_LCD);
}

hd2_guard_fault_t hd2_clock_fault(const hd2_guard_t *p)
{
	// HD2 spec 7.9: reset bits 1:0 read zero even after release.
	if ((CLK_MGR_CTRL & 0xc000000cu) != 0xc0000000u)
		return HD2_GUARD_CLOCK;
	if (((CLK_MGR_PLL ^ p->pll) & HRC_PLL_FIELDS) != 0)
		return HD2_GUARD_PLL;
	if (((CLK_MGR_DIV ^ p->div) & 0xfu) != 0)
		return HD2_GUARD_DIVIDER;
	return CLK_MGR_GATES == p->gates ? HD2_GUARD_OK : HD2_GUARD_GATES;
}

static bool healthy(void)
{
	if (fault != HD2_GUARD_OK)
		return false;
	if (!guard.power_good())
		return fail(HD2_GUARD_POWER);
	uint32_t available = guard.budget_ms();
	if (available <= guard.reserve_ms || available - guard.reserve_ms <= waits_left)
		return fail(HD2_GUARD_WATCHDOG);
	hd2_guard_fault_t clock = hd2_clock_fault(&guard);
	if (clock != HD2_GUARD_OK)
		return fail(clock);
	return !locked || bus_ready(0);
}

bool hd2_guard_idle(void)
{
	return guard.power_good && !locked && healthy() &&
	       bus_ready((IO_DIPLEX2 & LCD_MUX) | DATA_MUX);
}

static bool release(void)
{
	IO_DIPLEX2 = (IO_DIPLEX2 & ~LCD_MUX) | saved_mux;
	bool restored = (IO_DIPLEX2 & LCD_MUX) == saved_mux;
	locked = false;
	guard.unlock();
	return restored || fail(HD2_GUARD_RESTORE);
}

static bool acquire(void)
{
	if (locked || !guard.try_lock())
		return fail(HD2_GUARD_LOCK);
	// A partial or display-owned mux means the keypad handoff is unknown.
	saved_mux = IO_DIPLEX2 & LCD_MUX;
	if (!healthy() || !bus_ready(saved_mux | DATA_MUX)) {
		guard.unlock();
		return false;
	}
	IO_DIPLEX2 &= ~LCD_MUX;
	locked = true;
	if (healthy())
		return true;
	release();
	return false;
}

static bool finish(void)
{
	if (!locked)
		return fail(HD2_GUARD_LOCK);
	hrc_lcdc_drain();
	bool ok = healthy();
	bool restored = release();
	return restored && ok;
}

static bool wait_slice(uint32_t ms)
{
	if (locked || ms > 10 || ms > waits_left || !guard.wait_ms(ms))
		return fail(HD2_GUARD_WAIT);
	waits_left -= ms;
	return true;
}

static bool reset_pin(bool high)
{
	return guard.reset(high) || fail(HD2_GUARD_RESET);
}

bool hd2_guard_start(hd2_startup_t *state, const st7735_t *panel, const hd2_guard_t *p)
{
	// Shut down using the previous binding before replacing its callbacks.
	hd2_stop(state);
	fault = HD2_GUARD_OK;
	if (!state || !panel || !p || !p->power_good || !p->budget_ms ||
	    !p->try_lock || !p->unlock || !p->reset || !p->wait_ms || !p->light ||
	    !hd2_reset_candidate(p->reset_low_ms) || p->reserve_ms < 10 || !p->gates || !(p->pll & (63u << 18)) ||
	    !(p->pll & (4095u << 6)) || !(p->pll & 56u) || !(p->pll & 7u))
		return fail(HD2_GUARD_PROFILE);
	guard = *p;
	// 11 + low + recovery (120/20) + table (120/20) + final 120.
	waits_left = guard.reset_low_ms + (panel->type < 2 ? 371u : 171u);
	const hd2_panel_io_t io = {healthy, acquire, finish, reset_pin, wait_slice, guard.light,
				   guard.reset_low_ms, guard.sample_inputs};
	return hd2_lcd_start(state, panel, &io) || fail(HD2_GUARD_PANEL);
}
