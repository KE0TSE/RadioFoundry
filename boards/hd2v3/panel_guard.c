// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "panel_guard.h"
#include "platform.h"

// Candidate PTC7..14 sharing only. Control lines and PTC0 stay untouched.
#define DATA_MUX (0xffu << 9)
#define LCD_STATUS REG32(LCDC_BASE + 0x28u)
static hd2_guard_t guard;
static bool locked;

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
	if ((IO_DIPLEX2 & DATA_MUX) != expected)
		return fail(HD2_GUARD_MUX);
	return (LCD_STATUS & 3u) == 3u || fail(HD2_GUARD_LCD);
}

static bool healthy(void)
{
	if (fault != HD2_GUARD_OK)
		return false;
	if (!guard.power_good())
		return fail(HD2_GUARD_POWER);
	if (guard.budget_ms() <= guard.reserve_ms)
		return fail(HD2_GUARD_WATCHDOG);
	// Require PLL lock, switch complete, system on PLL and BPLL out of reset.
	if ((CLK_MGR_CTRL & 0xc000000eu) != 0xc0000002u)
		return fail(HD2_GUARD_CLOCK);
	if (CLK_MGR_PLL != guard.pll)
		return fail(HD2_GUARD_PLL);
	if (CLK_MGR_DIV != guard.div)
		return fail(HD2_GUARD_DIVIDER);
	if (CLK_MGR_GATES != guard.gates)
		return fail(HD2_GUARD_GATES);
	return !locked || bus_ready(0);
}

static bool release(void)
{
	IO_DIPLEX2 |= DATA_MUX;
	bool restored = (IO_DIPLEX2 & DATA_MUX) == DATA_MUX;
	locked = false;
	guard.unlock();
	return restored || fail(HD2_GUARD_RESTORE);
}

static bool acquire(void)
{
	if (locked || !guard.try_lock())
		return fail(HD2_GUARD_LOCK);
	// A partial or display-owned mux means the keypad handoff is unknown.
	if (!healthy() || !bus_ready(DATA_MUX)) {
		guard.unlock();
		return false;
	}
	IO_DIPLEX2 &= ~DATA_MUX;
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
	return (!locked && ms <= 10 && guard.wait_ms(ms)) || fail(HD2_GUARD_WAIT);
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
	    p->reserve_ms < 10 || !p->gates || !(p->pll & (63u << 18)) ||
	    !(p->pll & (4095u << 6)) || !(p->pll & 56u) || !(p->pll & 7u))
		return fail(HD2_GUARD_PROFILE);
	guard = *p;
	const hd2_panel_io_t io = {healthy, acquire, finish, reset_pin, wait_slice, guard.light};
	return hd2_lcd_start(state, panel, &io) || fail(HD2_GUARD_PANEL);
}
