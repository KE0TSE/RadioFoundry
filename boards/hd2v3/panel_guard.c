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

static bool healthy(void)
{
	if (!guard.power_good() || guard.budget_ms() <= guard.reserve_ms)
		return false;
	// Require PLL lock, switch complete, system on PLL and BPLL out of reset.
	if ((CLK_MGR_CTRL & 0xc000000eu) != 0xc0000002u ||
	    CLK_MGR_PLL != guard.pll || CLK_MGR_DIV != guard.div ||
	    CLK_MGR_GATES != guard.gates)
		return false;
	return !locked || ((IO_DIPLEX2 & DATA_MUX) == 0 && (LCD_STATUS & 3u) == 3u);
}

static bool release(void)
{
	IO_DIPLEX2 |= DATA_MUX;
	bool restored = (IO_DIPLEX2 & DATA_MUX) == DATA_MUX;
	locked = false;
	guard.unlock();
	return restored;
}

static bool acquire(void)
{
	if (locked || !guard.try_lock())
		return false;
	// A partial or display-owned mux means the keypad handoff is unknown.
	if (!healthy() || (IO_DIPLEX2 & DATA_MUX) != DATA_MUX || (LCD_STATUS & 3u) != 3u) {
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
		return false;
	hrc_lcdc_drain();
	bool ok = healthy();
	bool restored = release();
	return restored && ok;
}

static bool wait_slice(uint32_t ms)
{
	return !locked && ms <= 10 && guard.wait_ms(ms);
}

bool hd2_guard_start(hd2_startup_t *state, const st7735_t *panel, const hd2_guard_t *p)
{
	// Shut down using the previous binding before replacing its callbacks.
	hd2_stop(state);
	if (!state || !panel || !p || !p->power_good || !p->budget_ms ||
	    !p->try_lock || !p->unlock || !p->reset || !p->wait_ms || !p->light ||
	    p->reserve_ms < 10 || !p->gates || !(p->pll & (63u << 18)) ||
	    !(p->pll & (4095u << 6)) || !(p->pll & 56u) || !(p->pll & 7u))
		return false;
	guard = *p;
	const hd2_panel_io_t io = {healthy, acquire, finish, guard.reset, wait_slice, guard.light};
	return hd2_lcd_start(state, panel, &io);
}
