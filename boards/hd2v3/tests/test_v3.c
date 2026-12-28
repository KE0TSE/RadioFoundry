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
#define hrc_clock_init shared_clock_init
#include "clock.c"
#undef hrc_clock_init
#define hal_watchdog_start shared_watchdog_start
#include "watchdog.c"
#undef hal_watchdog_start
#include "backlight.c"
static void capture(unsigned reg, unsigned v);
#define LCDC_WRITE(reg,v) capture(reg,v)
#include "lcdc.c"
#include "../v3.c"

#define SENSE REG32(GPIOB_BASE + GPIO_EXT)
#define IDLE 0x85fffff8u
#define EN REG32(LCDC_BASE + 0x28)
static hd2_startup_t state;
static unsigned stage, now, timeout, edges, release_time, cmd, frames, bytes, reads;
static bool bounce, expired, wrong_clock, inversion_off, lose_power;
static uint16_t raw;
static bool varying;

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
	CLK_MGR_CTRL = wrong_clock ? 0xc0000003 : 0xc000000f;
	CLK_MGR_PLL = wrong_clock ? 0xab040713 : 0xab000000;
	CLK_MGR_DIV = 0xabcdeff2;
	WDT_EN = 1;
	shared_clock_init();
	assert(!WDT_EN && LCSFC_BAUDR == 2);
}

void hrc_pin_out(uint8_t pin, bool high)
{
	if (pin == 0x2d) {
		assert(stage == 1 && high);
		stage = 2;
	} else if (pin == 0x42) {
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
	assert(pin == 0x2c && stage == 3);
	stage = 4;
}

void hal_delay_us(uint32_t us)
{
	assert(us % 1000 == 0 && !REG32(PWM_BASE));
	if (stage == 4) {
		assert(us == 50000 && SENSE);
		if (bounce)
			SENSE = 0;
	} else {
		assert(stage == 5 && us <= 10000);
		if (expired)
			now += timeout;
		if (lose_power)
			SENSE = 1u << 12;
	}
	now += us / 1000;
}

void hal_watchdog_start(void)
{
	assert(stage == 4 && !SENSE && !timeout);
	shared_watchdog_start();
	assert(WDT_EN == 1 && WDT_OT_LOAD_H == 7 && WDT_OT_LOAD_L == 0xfa472800u);
	timeout = hal_watchdog_timeout_ms();
	assert(timeout == 4000);
	stage = 5;
}


uint32_t hal_millis(void) { return now; }

uint16_t hrc_adc_read(uint8_t ch)
{
	assert(ch == 2);
	reads++;
	return raw + (varying && (reads & 1u) ? 100 : 0);
}

static void capture(unsigned reg, unsigned v)
{
	assert(IO_DIPLEX2 == (IDLE & ~0x7fff8u));
	assert(!REG32(PWM_BASE) && edges == 3);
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
	} else if (cmd == 0x36) {
		assert(v == 0xa0);
	} else if (cmd == 0x3a) {
		assert(v == 5);
	}
}

static void prepare(void)
{
	stage = edges = cmd = frames = bytes = 0;
	bounce = expired = wrong_clock = inversion_off = lose_power = false;
	now = UINT32_MAX - 100;
	EN = 2;
	IO_DIPLEX2 = IDLE;
	IO_DIPLEX0 = UINT32_MAX;
	REG32(PWM_BASE) = 1;
	SENSE = 0;
}

int main(void)
{
	map_page(GPIOB_BASE);
	map_page(CACHE_BASE);
	map_page(WDT_BASE);
	map_page(SYS_BASE);
	map_page(PWM_BASE);
	map_page(DAC_BASE);
	map_page(LCDC_BASE);
	prepare();
	wrong_clock = true;
	assert(!hd2_v3_start(&state) && stage == 2 && !REG32(PWM_BASE));
	prepare();
	SENSE = 1u << 12;
	assert(!hd2_v3_start(&state) && stage == 4 && !timeout && !edges);
	prepare();
	EN = 0;
	assert(!hd2_v3_start(&state) && !edges && !REG32(PWM_BASE));
	prepare();
	expired = true;
	assert(!hd2_v3_start(&state) && hd2_guard_fault() == HD2_GUARD_WATCHDOG);
	assert(!cmd && !REG32(PWM_BASE));
	prepare();
	lose_power = true;
	assert(!hd2_v3_start(&state) && hd2_guard_fault() == HD2_GUARD_POWER);
	assert(!cmd && !REG32(PWM_BASE));
	prepare();
	bounce = true;
	SENSE = 1u << 12;
	assert(hd2_v3_start(&state) && state.active);
	assert(now - armed_at == 382 && remaining() == 3617);
	assert(IO_DIPLEX2 == IDLE && CLK_MGR_PLL == 0xab040712 && CLK_MGR_DIV == 0xabcdeff2);
	assert(REG32(LCDC_BASE + 16) == 0x50505 && REG32(LCDC_BASE + 20) == 0x50505);
	assert(inversion_off && frames == 2 && bytes == 2 * 160 * 128 * 2);
	assert(REG32(PWM_BASE) == 0x325 && REG32(PWM_BASE + 4) == 5);
	assert(REG32(PWM_BASE + 8) == 16800 && REG32(PWM_BASE + 12) == 6720);
	assert(IO_DIPLEX0 == (UINT32_MAX ^ (1u << 17)));
	SENSE = 1u << 12;
	assert(power_good() && power_good());
	SENSE = 0;
	assert(power_good());
	SENSE = 1u << 12;
	assert(power_good() && power_good() && !power_good());
	hd2_stop(&state);
	assert(!REG32(PWM_BASE) && !state.active);
	uint16_t mv;
	raw = 825;
	assert(hd2_v3_battery(&mv) && reads == 10 && mv == 8000);
	raw = 619;
	assert(hd2_v3_battery(&mv) && reads == 20 && mv == 6003);
	raw = 700;
	varying = true;
	assert(hd2_v3_battery(&mv) && reads == 30 && mv == 7273);
	varying = false;
	raw = 1023;
	assert(!hd2_v3_battery(&mv) && !mv);
	raw = 0;
	assert(!hd2_v3_battery(&mv) && !mv);
	puts("HD2 V3 clock, power, LCD, PWM, watchdog and ADC checks passed");
}
