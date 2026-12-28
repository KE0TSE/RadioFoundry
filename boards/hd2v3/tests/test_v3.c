// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include "v3.h"
#include "pins.h"
#include "platform.h"
#include "hal_time.h"
#include "hal_watchdog.h"
#include "panel_guard.h"

// Exercise the platform PWM and display drivers on anonymous pages.
#define hrc_irq_save() 0u
#define hrc_irq_restore(s) ((void)(s))
#define hrc_barrier() ((void)0)
// Model the lock/switch status after reset release at ROM startup.
static volatile uint32_t *clock_control(void)
{
	if ((CLK_MGR_CTRL & 15u) == 15u)
		CLK_MGR_CTRL |= 0xc0000000u;
	return &CLK_MGR_CTRL;
}
#undef CLK_MGR_CTRL
#define CLK_MGR_CTRL (*clock_control())
#define hrc_clock_init shared_clock_init
#include "clock.c"
#undef hrc_clock_init
#define hal_watchdog_start shared_watchdog_start
#include "watchdog.c"
#undef hal_watchdog_start
#define hrc_pin_in shared_pin_in
#define hrc_pin_out shared_pin_out
#include "gpio.c"
#undef hrc_pin_in
#undef hrc_pin_out
#include "backlight.c"
static void capture(unsigned reg, unsigned v);
#define LCDC_WRITE(reg,v) capture(reg,v)
#include "lcdc.c"

// Observe the previous value at each control access to check the ADC pulse.
static unsigned adc_accesses;
static volatile uint32_t *observe_reg(uintptr_t addr)
{
	if (addr == ADC_BASE) {
		assert(adc_accesses < 2);
		assert(REG32(ADC_BASE) == (adc_accesses ? 8u : UINT32_MAX));
		adc_accesses++;
	}
	return &REG32(addr);
}
#undef REG32
#define REG32(a) (*observe_reg(a))
#include "../v3.c"
#undef REG32
#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))

#define main ram_entry
#define hrc_adc_read ram_adc_read
#include "../ram_main.c"
#undef hrc_adc_read
#undef main

#define SENSE REG32(GPIOB_BASE + GPIO_EXT)
#define ENTRY 0x85f80158u
#define IDLE ((ENTRY & ~(7u << 19)) | (0x3ffu << 9))
#define DIR REG32(GPIOC_BASE + GPIO_DDR)
#define DATA REG32(GPIOC_BASE + GPIO_DR)
static unsigned ptc0;
#define HOLD (REG32(GPIOB_BASE + GPIO_DR) & (1u << 13))
#define PORT_C REG32(GPIOC_BASE + GPIO_EXT)
#define EN REG32(LCDC_BASE + 0x28)
static hd2_startup_t state;
static unsigned stage, now, timeout, edges, release_time, cmd, frames, bytes, reads;
static bool loader_72, expired, wrong_clock, inversion_off, lose_power;
static uint16_t raw;
static bool varying, lower, bad_gates;
static unsigned matrix_key;

static void map_page(uintptr_t addr)
{
	assert(mmap((void *)addr, 4096, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void *)addr);
}

void hrc_clock_init(void)
{
	assert(stage == 0);
	stage = 1;
	timeout = 0;
	CLK_MGR_CTRL = loader_72 ? 0xc0000003 : 0x0c;
	CLK_MGR_PLL = loader_72 ? hrc_pll_word(0xab000000u, 1, 12, 2, 2) : 0xb1080a12;
	if (loader_72)
		assert(hrc_pll_out_hz(CLK_MGR_PLL, HRC_XTAL_HZ) == 72000000u);
	CLK_MGR_DIV = loader_72 ? 0xabcdeff2 : 0x001808a2;
	CLK_MGR_GATES = 0;
	CLK_MGR_USB_SDIO = 0x20004;
	WDT_EN = 1;
	shared_clock_init();
	assert(CLK_MGR_GATES == UINT32_MAX && (CLK_MGR_CTRL & 3u) == 3u);
	CLK_MGR_CTRL &= ~3u;
	CLK_MGR_GATES &= 0x00ff07ffu;
	if (bad_gates)
		CLK_MGR_GATES &= ~1u;
	if (wrong_clock)
		CLK_MGR_CTRL &= ~(1u << 31);
	assert(!WDT_EN && LCSFC_BAUDR == 2);
}

void hrc_pin_out(uint8_t pin, bool high)
{
	shared_pin_out(pin, high);
	if (pin == 0x2d) {
		if (!high) {
			assert(!(REG32(GPIOB_BASE + GPIO_DR) & (1u << 4)));
			assert(stage >= 2 && !REG32(PWM_BASE) && !state.active);
			return;
		}
		assert(stage == 1);
		stage = 2;
	} else if (pin == 0x40) {
		assert(stage == 5 && !edges && high && !ptc0);
		ptc0++;
	} else if (pin >= 0x4b && pin <= 0x4e) {
		assert(stage == 5 && high);
	} else if (pin == 0x42) {
		assert(ptc0 == 1 && (DIR & DATA & 1u));
		assert((DIR & 0x7f80) == 0x7800 && (DATA & 0x7800) == 0x7800);
		assert(stage == 5 && high == (edges != 1));
		assert(now - armed_at == 11 * edges);
		if (++edges == 3)
			release_time = now;
	} else {
		assert(pin == 0x0f && !high && !REG32(PWM_BASE));
	}
}

void hrc_time_init(void)
{
	assert(stage == 2 && CLK_MGR_USB_SDIO == 0x30006);
	stage = 3;
}

void hrc_pin_in(uint8_t pin)
{
	shared_pin_in(pin);
	if (pin >= 0x47 && pin <= 0x4a) {
		assert(stage == 5);
		return;
	}
	if (pin == 0x25 || pin == 0x26 || pin == 0x27 || pin == 0x29 || pin == 0x2b) {
		assert(stage == 4);
		return;
	}
	assert(pin == 0x2c && stage == 3);
	stage = 4;
}

void hal_delay_us(uint32_t us)
{
	if (REG32(PWM_BASE)) {
		assert(us == 10 || us == 2000);
		PORT_C = (DATA & 0x7800) | 0x780;
		if (lower)
			PORT_C &= ~(1u << 7);
		if (!(DATA & (1u << (11 + matrix_key / 4))))
			PORT_C &= ~(1u << (7 + matrix_key % 4));
		now += us / 1000;
		return;
	}
	assert(us % 1000 == 0 && !REG32(PWM_BASE));
	assert(stage == 5 && us <= 10000);
	if (expired)
		now += timeout;
	if (lose_power)
		now += 510;
	now += us / 1000;
}

void hal_watchdog_start(void)
{
	assert(stage == 4 && !timeout);
	shared_watchdog_start();
	assert(WDT_EN == 1 && WDT_OT_LOAD_H == 7 && WDT_OT_LOAD_L == 0xfa472800u);
	WDT_KNOCK = 0; // Detect a later feed in the mock register page.
	timeout = hal_watchdog_timeout_ms();
	assert(timeout == 4000);
	stage = 5;
}


uint32_t hal_millis(void) { return now; }

uint16_t hrc_adc_read(uint8_t ch)
{
	assert(ch == 2);
	reads++;
	return raw + (varying && (reads & 1u) ? 1 : 0);
}

static void capture(unsigned reg, unsigned v)
{
	assert(IO_DIPLEX2 == (IDLE & ~0x7fff8u));
	assert((frames >= 2 || !REG32(PWM_BASE)) && edges == 3);
	if (!cmd)
		assert(reg == 0 && v == 0x11 && now - release_time == 120);
	if (!reg) {
		cmd = v;
		if (cmd == 0x20)
			inversion_off = true;
		if (cmd == 0x2c)
			frames++;
	} else if (cmd == 0x2c) {
		bytes++;
		// Both edges occur during one redraw. Sampling just before/after
		// the frame would see an illegal 11 -> 00 transition.
		if (frames == 3 && bytes % 40960u == 320)
			SENSE &= ~(1u << 5);
		if (frames == 3 && bytes % 40960u == 960)
			SENSE &= ~(1u << 6);
	} else if (cmd == 0x36) {
		assert(v == 0xa0);
	} else if (cmd == 0x3a) {
		assert(v == 5);
	}
}

static void prepare(void)
{
	stage = edges = cmd = frames = bytes = 0;
	loader_72 = expired = wrong_clock = inversion_off = lose_power = false;
	lower = bad_gates = false;
	PORT_C = 0x7f80;
	now = UINT32_MAX - 100;
	EN = 2;
	IO_DIPLEX2 = ENTRY;
	adc_accesses = ptc0 = 0;
	DIR = 0x780;
	DATA = 0;
	REG32(ADC_BASE) = UINT32_MAX;
	REG32(ADC_BASE + 0x28) = 0;
	IO_DIPLEX0 = UINT32_MAX;
	REG32(PWM_BASE) = 1;
	SENSE = 0;
}

int main(void)
{
	map_page(GPIOA_BASE);
	map_page(GPIOC_BASE);
	map_page(ADC_BASE);
	map_page(GPIOB_BASE);
	map_page(UART0_BASE);
	map_page(CACHE_BASE);
	map_page(WDT_BASE);
	map_page(SYS_BASE);
	map_page(PWM_BASE);
	map_page(DAC_BASE);
	map_page(LCDC_BASE);
	prepare();
	wrong_clock = true;
	assert(!hd2_v3_start(&state) && stage == 2 && !REG32(PWM_BASE));
	assert(!HOLD && !WDT_EN && !timeout);
	assert(hd2_v3_start_fault() == HD2_GUARD_CLOCK);
	REG32(UART0_BASE + 0x7c) = 2;
	report_start_fault();
	assert(REG32(UART0_BASE) == '5');
	prepare();
	bad_gates = true;
	assert(!hd2_v3_start(&state) && !HOLD && !WDT_EN);
	assert(hd2_v3_start_fault() == HD2_GUARD_GATES);
	REG32(UART0_BASE + 0x7c) = 0;
	report_start_fault();
	assert(REG32(UART0_BASE) == 46); // divisor only, FIFO stayed full
	prepare();
	PORT_C &= ~(1u << 7);
	assert(!hd2_v3_start(&state) && !HOLD && !edges && !cmd);
	prepare();
	EN = 0; // LCD never ready after arming.
	assert(!hd2_v3_start(&state) && !edges && !REG32(PWM_BASE));
	assert(!HOLD && WDT_EN == 1 && WDT_KNOCK == 0 && timeout == 4000 && remaining() == 3999);
	prepare();
	expired = true;
	assert(!hd2_v3_start(&state) && hd2_guard_fault() == HD2_GUARD_WATCHDOG);
	assert(!HOLD && !cmd && !REG32(PWM_BASE));
	prepare();
	lose_power = true;
	SENSE = 1u << 12;
	assert(!hd2_v3_start(&state) && hd2_guard_fault() == HD2_GUARD_POWER);
	assert(!HOLD && !cmd && !REG32(PWM_BASE));
	prepare();
	loader_72 = true;
	SENSE = 1u << 12;
	assert(hd2_v3_start(&state) && state.active);
	assert(loader.changed && hrc_pll_out_hz(CLK_MGR_PLL, HRC_XTAL_HZ) == 168000000u);
	assert(ptc0 == 1 && adc_accesses == 2 && !REG32(ADC_BASE) && REG32(ADC_BASE + 0x28) == 0xa20);
	assert(now - armed_at == 382 && remaining() == 3617);
	assert(IO_DIPLEX2 == IDLE && CLK_MGR_PLL == 0xab040712 && CLK_MGR_DIV == 0xabcdeff2);
	assert(REG32(LCDC_BASE + 16) == 0x50505 && REG32(LCDC_BASE + 20) == 0x50505);
	assert(inversion_off && frames == 2 && bytes == 2 * 160 * 128 * 2);
	assert(REG32(PWM_BASE) == 0x325 && REG32(PWM_BASE + 4) == 5);
	assert(REG32(PWM_BASE + 8) == 16800 && REG32(PWM_BASE + 12) == 6720);
	assert(IO_DIPLEX0 == (UINT32_MAX ^ (1u << 17)));
	SENSE = 1u << 12;
	assert(power_good() && power_good() && power_good());
	assert(off_since == armed_at);
	now += 127;
	assert(power_good()); // 509 ms since entry, including tick wrap.
	SENSE = 0;
	assert(power_good());
	SENSE = 1u << 12;
	assert(power_good());
	now += 509;
	assert(power_good());
	now++;
	assert(!power_good());
	hd2_stop(&state);
	assert(!REG32(PWM_BASE) && !state.active);
	uint16_t mv;
	assert(!hd2_v3_battery(&mv) && !mv);
	reads = 0;
	raw = 825;
	assert(hd2_v3_battery(&mv) && reads == 1 && mv == 8000);
	raw = 619;
	assert(hd2_v3_battery(&mv) && reads == 11 && mv == 6000);
	// 700.5 must truncate before scaling (otherwise 6790 mV).
	raw = 700;
	varying = true;
	assert(hd2_v3_battery(&mv) && reads == 21 && mv == 6780);
	varying = false;
	raw = 1023;
	assert(!hd2_v3_battery(&mv) && !mv);
	raw = 0;
	assert(!hd2_v3_battery(&mv) && !mv);
	// ROM entry on the oscillator. Poll past two watchdog periods.
	prepare();
	SENSE = 0xae0;
	assert(hd2_v3_start(&state) && HOLD && !loader.changed);
	assert(hd2_v3_start_fault() == HD2_GUARD_OK);
	assert(CLK_MGR_CTRL == 0xc0000000 && CLK_MGR_PLL == 0xb1040712);
	assert(CLK_MGR_DIV == 0x1808a2 && CLK_MGR_GATES == 0xff07ff);
	assert(hd2_setup_feed() && WDT_KNOCK == WDT_FEED);
	WDT_KNOCK = 0;
	PORT_C = 0x7f80;
	raw = 825;
	reads = 0;
	assert(hd2_v3_poll(&state) && state.keys == 1 && state.battery_mv == 8000);
	assert(reads == 1 && frames == 3 && WDT_KNOCK == WDT_FEED);
	assert(!state.inputs.ptt && !state.inputs.upper && !state.lower_seen);
	assert(state.inputs.encoder.detents == 1 && !state.inputs.encoder.illegal);
	SENSE |= 1u << 6;
	SENSE &= ~(1u << 7);
	WDT_KNOCK = 0;
	assert(hd2_v3_poll(&state) && state.inputs.encoder.transitions == 3 && state.inputs.top);
	assert(state.inputs.changed_keys == 1 && !WDT_KNOCK);
	raw = 619;
	for (unsigned i = 0; i < 9; ++i) {
		now += 1000;
		assert(hd2_v3_poll(&state) && HOLD && remaining() == 3997);
	}
	assert(reads == 91 && state.battery_mv == 6000 && frames == 12);
	for (matrix_key = 0; matrix_key < 16; ++matrix_key) {
		now += 100;
		assert(hd2_v3_poll(&state) && state.keys == (1u << matrix_key));
		assert(!state.lower_seen);
	}
	matrix_key = 5;
	unsigned before_hold = frames;
	// A held lower button spans a watchdog period without sending frames.
	lower = true;
	PORT_C &= ~(1u << 7);
	SENSE &= ~(1u << 11);
	for (unsigned i = 0; i < 5; ++i) {
		now += 1000;
		WDT_KNOCK = 0;
		assert(hd2_v3_poll(&state) && WDT_KNOCK == WDT_FEED);
		assert(state.lower_seen && frames == before_hold && IO_DIPLEX2 == IDLE);
		assert(state.inputs.ptt && !state.inputs.upper);
		assert(!(REG32(GPIOB_BASE + GPIO_DR) & ((1u << 22) | (1u << 3))));
	}
	SENSE ^= (1u << 11) | (1u << 9);
	lower = false;
	PORT_C |= 1u << 7;
	now += 100;
	assert(hd2_v3_poll(&state) && frames == before_hold + 1 && state.lower_seen && state.keys == 0x20);
	assert(!state.inputs.ptt && state.inputs.upper);
	now += 1000;
	assert(hd2_v3_poll(&state) && !state.lower_seen);
	SENSE |= 1u << 12;
	assert(hd2_v3_poll(&state));
	now += 508;
	REG32(GPIOB_BASE + GPIO_DR) |= 1u << 4;
	WDT_KNOCK = 0;
	assert(!hd2_v3_poll(&state) && !HOLD && !state.active && !WDT_KNOCK);
	prepare();
	assert(hd2_v3_start(&state));
	PORT_C &= ~(1u << 7);
	CLK_MGR_GATES ^= 1u;
	assert(!hd2_setup_feed() && !WDT_KNOCK);
	assert(!hd2_v3_poll(&state) && !WDT_KNOCK && !HOLD);
	assert(hd2_guard_fault() == HD2_GUARD_GATES);
	prepare();
	assert(hd2_v3_start(&state));
	IO_DIPLEX2 &= ~(1u << 9);
	assert(!hd2_v3_poll(&state) && !HOLD && !WDT_KNOCK && !(DATA & ~0x7805u));
	puts("HD2 V3 clock, power, LCD, PWM, watchdog and ADC checks passed");
}
