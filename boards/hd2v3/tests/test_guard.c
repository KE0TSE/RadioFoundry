// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include "panel_guard.h"
#include "handoff.h"
#include "platform.h"

#define DATA_MASK 0x1fe00u
#define STATUS REG32(LCDC_BASE + 0x28u)
#define IDLE (0xa5080041u | DATA_MASK)
static unsigned level, sessions, releases, checks, budget, resets;
static hd2_watchdog_sample_t timer;
static unsigned overhead;
static bool power, busy, held, bad_reset, bad_wait;
enum failure { NONE, CLOCK, MUX, LCD, POWER, WATCHDOG };
static enum failure inject;
static uint32_t stuck;
static bool restoring, stuck_seen;

static void page(uintptr_t addr)
{
	void *p = mmap((void *)addr, 4096, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	assert(p == (void *)addr);
}

// Simulated registers only. Start with both transmit controls and the speaker on.
#define AMP_OFF_HIGH ((1u << 2) | (1u << 14))
static void seed_rf(void)
{
	REG32(GPIOB_BASE + GPIO_DR) = ~AMP_OFF_HIGH;
	REG32(GPIOB_BASE + GPIO_DDR) = 0;
	DAC_DATA_B = 4095;
	DAC_PD_CTRL = 0;
}

static void check_rf(void)
{
	const uint32_t paths = (1u << 22) | (1u << 3) | (1u << 4) | (1u << 10) | (1u << 17);
	assert(REG32(GPIOB_BASE + GPIO_DR) == ~paths);
	assert(REG32(GPIOB_BASE + GPIO_DDR) == (paths | AMP_OFF_HIGH));
	assert(DAC_DATA_B == 0 && DAC_PD_CTRL == DAC_B_OFF);
}

static bool power_good(void)
{
	check_rf();
	if (held && !(IO_DIPLEX2 & DATA_MASK) && ++checks == 100) {
		restoring = stuck != 0;
		switch (inject) {
		case CLOCK: CLK_MGR_CTRL ^= 1u << 31; break;
		case MUX: IO_DIPLEX2 |= 1u << 9; break;
		case LCD: STATUS = 1; break;
		case POWER: power = false; break;
		case WATCHDOG: budget = 15; break;
		case NONE: break;
		}
	}
	return power;
}

static uint32_t remaining(void) { return budget; }

static bool take(void)
{
	assert(!held);
	if (busy)
		return false;
	sessions++;
	held = true;
	return true;
}

static void give(void)
{
	assert(held);
	// Model a lost output state at release. Shutdown must reassert it.
	if (stuck_seen || (inject == POWER && !power))
		seed_rf();
	held = false;
	releases++;
}

static bool mock_reset_pin(bool high)
{
	check_rf();
	assert(!held && !level && high == (resets % 3 != 1));
	resets++;
	return !bad_reset;
}

static bool wait_ms(uint32_t ms)
{
	assert(!held && ms && ms <= 10);
	if (timer.bounded)
		timer.age_ms += ms + overhead;
	return !bad_wait;
}

static void light(uint8_t percent)
{
	assert(!held);
	check_rf();
	level = percent;
}

static hd2_guard_t profile = {
	.pll = (2u << 18) | (60u << 6) | (3u << 3) | 2u, .div = 2, .gates = 0x132,
	.reset_low_ms = 20, .reserve_ms = 15, .power_good = power_good, .budget_ms = remaining,
	.try_lock = take, .unlock = give, .reset = mock_reset_pin, .wait_ms = wait_ms, .light = light
};
static hd2_startup_t state;
static const st7735_t panel = {.width = 160, .height = 128};

static void setup(void)
{
	stuck = 0;
	stuck_seen = restoring = false;
	seed_rf();
	CLK_MGR_CTRL = 0xc0000000u;
	CLK_MGR_PLL = profile.pll | 0xab000000u;
	CLK_MGR_DIV = profile.div | 0xabcdef00u;
	CLK_MGR_GATES = profile.gates;
	IO_DIPLEX2 = IDLE;
	STATUS = 3;
	checks = resets = 0;
	power = true;
	busy = false;
	budget = 4000;
}

static void reject(uint32_t expected, hd2_guard_fault_t cause)
{
	assert(!hd2_guard_start(&state, &panel, &profile));
	assert(!state.active && !level && !held && sessions == releases);
	check_rf();
	assert(IO_DIPLEX2 == expected);
	assert(hd2_guard_fault() == cause);
	hd2_stop(&state);
	assert(hd2_guard_fault() == cause);
}

static uint32_t timed_remaining(void)
{
	return hd2_remaining_ms(&timer);
}

static void timing_test(void)
{
	// Synthetic load only. Other work costs zero in this delay-only model.
	timer = (hd2_watchdog_sample_t){true, 7, 0xfa472800u, 24000000, 0};
	assert(hd2_remaining_ms(&timer) == 4000);
	assert(hd2_remaining_ms(NULL) == 0);
	timer.max_hz++;
	assert(hd2_remaining_ms(&timer) == 3999);
	timer.max_hz = 0;
	assert(!hd2_remaining_ms(&timer));
	timer.max_hz = 24000000;
	timer.high = 8;
	assert(!hd2_remaining_ms(&timer));
	timer.high = 7;
	timer.age_ms = UINT64_MAX;
	assert(!hd2_remaining_ms(&timer));
	timer.age_ms = 4000;
	assert(!hd2_remaining_ms(&timer));
	timer.age_ms = 3999;
	assert(hd2_remaining_ms(&timer) == 1);
	timer.bounded = false;
	assert(!hd2_remaining_ms(&timer));
	hd2_watchdog_sample_t longest = {true, 0, 0, 1, 0};
	assert(hd2_remaining_ms(&longest) == UINT32_MAX);
	profile.budget_ms = timed_remaining;
	setup();
	reject(IDLE, HD2_GUARD_WATCHDOG);
	assert(!resets);
	timer.bounded = true;
	for (unsigned scenario = 0; scenario < 8; scenario++) {
		unsigned type = scenario % 4;
		profile.reset_low_ms = scenario < 4 ? 11 : 20;
		st7735_t candidate = panel;
		candidate.type = type;
		unsigned delays = scenario < 4 ? (type < 2 ? 382 : 182) : (type < 2 ? 391 : 191);
		for (unsigned extra = 0; extra <= 1; extra++) {
			setup();
			uint32_t age = 4000 - delays - profile.reserve_ms - extra;
			timer.age_ms = age;
			bool ok = hd2_guard_start(&state, &candidate, &profile);
			assert(ok == (extra == 1));
			assert(timer.age_ms == age + (ok ? delays : 0));
			assert(resets == (ok ? 3u : 0u));
			assert(hd2_guard_fault() == (ok ? HD2_GUARD_OK : HD2_GUARD_WATCHDOG));
			assert(level == (ok ? 35u : 0u) && state.active == ok);
			assert(!held && sessions == releases && IO_DIPLEX2 == IDLE);
			check_rf();
			hd2_stop(&state);
		}
		// One unplanned millisecond consumes the only spare millisecond.
		setup();
		timer.age_ms = 4000 - delays - profile.reserve_ms - 1;
		overhead = 1;
		assert(!hd2_guard_start(&state, &candidate, &profile));
		overhead = 0;
		assert(hd2_guard_fault() == HD2_GUARD_WATCHDOG);
		assert(resets == 1 && !level && !state.active && !held);
		assert(IO_DIPLEX2 == IDLE && sessions == releases);
		check_rf();
		hd2_stop(&state);
		printf("Panel type %u, reset %u ms, waits %u ms, reserve boundary passed\n",
		       type, profile.reset_low_ms, delays);
	}
	setup();
	timer = longest;
	profile.reserve_ms = UINT32_MAX - 1;
	reject(IDLE, HD2_GUARD_WATCHDOG);
	assert(!resets);
	profile.reserve_ms = 15;
	timer.bounded = false;
	profile.budget_ms = remaining;
	puts("HD2 pre-reset, elapsed overhead and overflow checks passed");
}

int main(void)
{
	page(GPIOB_BASE);
	page(DAC_BASE);
	page(SYS_BASE);
	page(LCDC_BASE);
	for (unsigned i = 0; i <= 21; ++i) {
		if (i == 11 || i == 20)
			continue;
		setup();
		profile.reset_low_ms = i;
		reject(IDLE, HD2_GUARD_PROFILE);
		assert(!resets);
	}
	profile.reset_low_ms = 20;
	timing_test();
	setup();
	assert(hd2_guard_start(&state, &panel, &profile));
	assert(hd2_guard_fault() == HD2_GUARD_OK);
	assert(state.active && level == 35 && checks > 100 && sessions == releases);
	assert(IO_DIPLEX2 == IDLE && !held);
	hd2_sample_t sample = {0};
	hd2_scan_t idle = {.mux = IDLE, .levels = 0x7f80}, rows[4];
	for (unsigned i = 0; i < 4; i++) {
		rows[i] = idle;
		rows[i].direction = 1u << (11+i);
		rows[i].levels &= ~rows[i].direction;
	}
	assert(hd2_lcd_observe(&state, &sample, &idle, rows));
	checks = 0;
	inject = LCD;
	assert(!hd2_lcd_observe(&state, &sample, &idle, rows));
	assert(!state.active && !level && !held && sessions == releases);
	assert(IO_DIPLEX2 == IDLE && hd2_guard_fault() == HD2_GUARD_LCD);
	power = false;
	hd2_stop(&state);
	assert(hd2_guard_fault() == HD2_GUARD_LCD);
	inject = NONE;
	// Lose each shared line on release during redraw, then combine
	// the same failure with an earlier controller fault.
	for (unsigned bit = 9; bit <= 16; bit++) {
		for (unsigned prior = 0; prior < 2; prior++) {
			setup();
			inject = NONE;
			assert(hd2_guard_start(&state, &panel, &profile));
			assert(hd2_guard_fault() == HD2_GUARD_OK && level == 35);
			checks = 0;
			stuck = 1u << bit;
			inject = prior ? LCD : NONE;
			unsigned before = releases;
			assert(!hd2_lcd_observe(&state, &sample, &idle, rows));
			assert(stuck_seen && IO_DIPLEX2 == (IDLE & ~stuck));
			assert(!held && releases == before + 1 && sessions == releases);
			assert(!level && !state.active);
			check_rf();
			hd2_stop(&state);
			assert(hd2_guard_fault() == (prior ? HD2_GUARD_LCD : HD2_GUARD_RESTORE));
			// A fresh start cannot use the lines while one is still missing.
			// Keep RF loss injection armed for this failed acquisition too.
			STATUS = 3;
			reject(IDLE & ~stuck, HD2_GUARD_MUX);
		}
	}
	puts("HD2 keypad restore and first-fault checks passed (16 cases)");
	inject = NONE;
	setup();
	budget = 0;
	reject(IDLE, HD2_GUARD_WATCHDOG);
	setup();
	budget = 15;
	reject(IDLE, HD2_GUARD_WATCHDOG);
	power = false;
	budget = 16;
	reject(IDLE, HD2_GUARD_POWER);
	assert(!resets);
	volatile uint32_t *regs[] = {&CLK_MGR_CTRL, &CLK_MGR_CTRL, &CLK_MGR_CTRL, &CLK_MGR_CTRL,
				     &CLK_MGR_PLL, &CLK_MGR_DIV, &CLK_MGR_GATES};
	const hd2_guard_fault_t clock_faults[] = {
		HD2_GUARD_CLOCK, HD2_GUARD_CLOCK, HD2_GUARD_CLOCK, HD2_GUARD_CLOCK,
		HD2_GUARD_PLL, HD2_GUARD_DIVIDER, HD2_GUARD_GATES
	};
	unsigned bits[] = {31, 30, 3, 2, 8, 1, 4};
	for (unsigned i = 0; i < sizeof bits / sizeof bits[0]; i++) {
		setup();
		*regs[i] ^= 1u << bits[i];
		reject(IDLE, clock_faults[i]);
		assert(!resets);
	}
	setup();
	profile.reserve_ms = 1;
	reject(IDLE, HD2_GUARD_PROFILE);
	profile.reserve_ms = 15;
	st7735_t invalid = panel;
	invalid.height = 0;
	assert(!hd2_guard_start(&state, &invalid, &profile));
	assert(hd2_guard_fault() == HD2_GUARD_PANEL);
	bad_reset = true;
	reject(IDLE, HD2_GUARD_RESET);
	bad_reset = false;
	setup();
	bad_wait = true;
	reject(IDLE, HD2_GUARD_WAIT);
	bad_wait = false;
	setup();
	busy = true;
	reject(IDLE, HD2_GUARD_LOCK);
	setup();
	STATUS = 1;
	reject(IDLE, HD2_GUARD_LCD);
	for (unsigned i = 0; i < 255; i++) {
		setup();
		uint32_t pattern = (IDLE & ~DATA_MASK) | (i << 9);
		IO_DIPLEX2 = pattern;
		reject(pattern, HD2_GUARD_MUX);
	}
	const hd2_guard_fault_t faults[] = {
		[CLOCK] = HD2_GUARD_CLOCK, [MUX] = HD2_GUARD_MUX, [LCD] = HD2_GUARD_LCD,
		[POWER] = HD2_GUARD_POWER, [WATCHDOG] = HD2_GUARD_WATCHDOG
	};
	for (inject = CLOCK; inject <= WATCHDOG; inject++) {
		setup();
		reject(IDLE, faults[inject]);
		assert(checks >= 100);
	}
	setup();
	assert(hd2_guard_start(&state, &panel, &profile));
	assert(hd2_guard_fault() == HD2_GUARD_OK);
	seed_rf();
	hd2_stop(&state);
	check_rf();
	assert(!level && !held && sessions == releases);
	puts("HD2 clock, watchdog, power and keypad handoff checks passed");
}

// Intercept only the guard's register accesses in this host translation
// unit. Once a transfer is underway, drop one bit on restore readback.
static volatile uint32_t *mux_register(void)
{
	volatile uint32_t *reg = &IO_DIPLEX2;
	if (held && restoring && (*reg & DATA_MASK) == DATA_MASK) {
		*reg &= ~stuck;
		stuck_seen = true;
		restoring = false;
	}
	return reg;
}

#undef IO_DIPLEX2
#define IO_DIPLEX2 (*mux_register())
#include "../panel_guard.c"
