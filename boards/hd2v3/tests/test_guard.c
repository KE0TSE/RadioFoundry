// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include "panel_guard.h"
#include "platform.h"

#define DATA_MASK 0x1fe00u
#define STATUS REG32(LCDC_BASE + 0x28u)
#define IDLE (0xa5080041u | DATA_MASK)
static unsigned level, sessions, releases, checks, budget, resets;
static bool power, busy, held;
enum failure { NONE, CLOCK, MUX, LCD, POWER, WATCHDOG };
static enum failure inject;

static void page(uintptr_t addr)
{
	void *p = mmap((void *)addr, 4096, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	assert(p == (void *)addr);
}

// Simulated registers only. Start with both transmit controls asserted.
static void seed_rf(void)
{
	REG32(GPIOB_BASE + GPIO_DR) = 0xffffffffu;
	REG32(GPIOB_BASE + GPIO_DDR) = 0;
	DAC_DATA_B = 4095;
	DAC_PD_CTRL = 0;
}

static void check_rf(void)
{
	const uint32_t tx = (1u << 22) | (1u << 3);
	assert(REG32(GPIOB_BASE + GPIO_DR) == ~tx);
	assert(REG32(GPIOB_BASE + GPIO_DDR) == tx);
	assert(DAC_DATA_B == 0 && DAC_PD_CTRL == DAC_B_OFF);
}

static bool power_good(void)
{
	check_rf();
	if (held && !(IO_DIPLEX2 & DATA_MASK) && ++checks == 100) {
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
	if (inject == POWER && !power)
		seed_rf();
	held = false;
	releases++;
}

static bool reset_pin(bool high)
{
	check_rf();
	assert(!held && !level && high == (resets % 3 != 1));
	resets++;
	return true;
}

static bool wait_ms(uint32_t ms)
{
	assert(!held && ms && ms <= 10);
	return true;
}

static void light(uint8_t percent)
{
	assert(!held);
	check_rf();
	level = percent;
}

static hd2_guard_t profile = {
	.pll = (2u << 18) | (60u << 6) | (3u << 3) | 2u, .div = 2, .gates = 0x132,
	.reserve_ms = 15, .power_good = power_good, .budget_ms = remaining,
	.try_lock = take, .unlock = give, .reset = reset_pin, .wait_ms = wait_ms, .light = light
};
static hd2_startup_t state;
static const st7735_t panel = {.width = 160, .height = 128};

static void setup(void)
{
	seed_rf();
	CLK_MGR_CTRL = 0xc0000003u;
	CLK_MGR_PLL = profile.pll;
	CLK_MGR_DIV = profile.div;
	CLK_MGR_GATES = profile.gates;
	IO_DIPLEX2 = IDLE;
	STATUS = 3;
	checks = resets = 0;
	power = true;
	busy = false;
	budget = 16;
}

static void reject(uint32_t expected)
{
	assert(!hd2_guard_start(&state, &panel, &profile));
	assert(!state.active && !level && !held && sessions == releases);
	check_rf();
	assert(IO_DIPLEX2 == expected);
}

int main(void)
{
	page(GPIOB_BASE);
	page(DAC_BASE);
	page(SYS_BASE);
	page(LCDC_BASE);
	setup();
	assert(hd2_guard_start(&state, &panel, &profile));
	assert(state.active && level == 35 && checks > 100 && sessions == releases);
	assert(IO_DIPLEX2 == IDLE && !held);
	budget = 0;
	reject(IDLE);
	setup();
	budget = 15;
	reject(IDLE);
	power = false;
	budget = 16;
	reject(IDLE);
	assert(!resets);
	volatile uint32_t *regs[] = {&CLK_MGR_CTRL, &CLK_MGR_CTRL, &CLK_MGR_CTRL,
				     &CLK_MGR_PLL, &CLK_MGR_DIV, &CLK_MGR_GATES};
	unsigned bits[] = {31, 30, 3, 8, 1, 4};
	for (unsigned i = 0; i < sizeof bits / sizeof bits[0]; i++) {
		setup();
		*regs[i] ^= 1u << bits[i];
		reject(IDLE);
		assert(!resets);
	}
	setup();
	busy = true;
	reject(IDLE);
	setup();
	STATUS = 1;
	reject(IDLE);
	for (unsigned i = 0; i < 255; i++) {
		setup();
		uint32_t pattern = (IDLE & ~DATA_MASK) | (i << 9);
		IO_DIPLEX2 = pattern;
		reject(pattern);
	}
	for (inject = CLOCK; inject <= WATCHDOG; inject++) {
		setup();
		reject(IDLE);
		assert(checks >= 100);
	}
	setup();
	assert(hd2_guard_start(&state, &panel, &profile));
	seed_rf();
	hd2_stop(&state);
	check_rf();
	assert(!level && !held && sessions == releases);
	puts("HD2 clock, watchdog, power and keypad handoff checks passed");
}
