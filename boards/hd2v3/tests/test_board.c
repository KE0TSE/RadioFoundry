// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Linux host only. Anonymous memory at the register addresses exercises the real inline
// platform helpers. Never replace an existing mapping, even on an older kernel.
#define _GNU_SOURCE
#include <assert.h>
#include <sys/mman.h>
#include "board.h"
#include "platform.h"
#include "hd2v3.h"

static void page(uintptr_t address)
{
	void *want = (void *)address;
	void *got = mmap(want, 4096, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	assert(got == want);
}

static void shutdown_test(void)
{
	// TX switch, PA, receiver, amplifier control 2 and FM audio go low. The other
	// two amplifier controls are off when high.
	const uint32_t low = (1u << 22) | (1u << 3) | (1u << 4) | (1u << 10) | (1u << 17);
	const uint32_t high = (1u << 2) | (1u << 14);
	for (unsigned i = 0; i < 256; i++) {
		uint32_t dr = i * 0x01010101u;
		uint32_t ddr = ~dr;
		REG32(GPIOB_BASE + GPIO_DR) = dr;
		REG32(GPIOB_BASE + GPIO_DDR) = ddr;
		DAC_DATA_A = 1;
		DAC_DATA_B = 4095;
		DAC_DATA_C = 3;
		DAC_PD_CTRL = dr;
		board_rf_safe();
		board_rf_safe();
		assert(REG32(GPIOB_BASE + GPIO_DR) == ((dr & ~low) | high));
		assert(REG32(GPIOB_BASE + GPIO_DDR) == (ddr | low | high));
		assert(DAC_DATA_A == 1 && DAC_DATA_B == 0 && DAC_DATA_C == 3);
		assert(DAC_PD_CTRL == (dr | 2u));
	}
}

int main(void)
{
	page(GPIOB_BASE);
	page(DAC_BASE);
	page(SYS_BASE);
	IO_DIPLEX0 = 123;
	IO_DIPLEX1 = 456;
	IO_DIPLEX2 = 789;
	shutdown_test();
	REG32(GPIOB_BASE + GPIO_DR) = 5;
	REG32(GPIOB_BASE + GPIO_DDR) = 8;
	REG32(GPIOB_BASE + GPIO_EXT) = 0xA80;
	hd2_sample_t s;
	hd2_capture(&s);
	assert(s.levels_b == 0xA80 && s.direction_b == 8 && s.latch_b == 5);
	assert(s.mux[0] == 123 && s.mux[1] == 456 && s.mux[2] == 789);
	hd2_inputs_t in = {0};
	assert(hd2_track(&in, &s) && !in.changed_keys);
	for (unsigned i = 0; i < 3; i++) {
		int bit = 7 + 2 * i;
		hd2_sample_t held = s;
		held.levels_b ^= (1u << bit) | (1u << 25);
		assert(hd2_track(&in, &held) && in.changed_keys == (1u << i));
		assert(in.top == (bit == 7) && in.upper == (bit == 9) && in.ptt == (bit == 11));
		assert(hd2_identify(&s, &held, &s) == bit);
		assert(hd2_identify(&held, &s, &held) == bit);
		assert(hd2_identify(&s, &held, &held) == -1);
		held.mux[1]++;
		assert(hd2_identify(&s, &held, &s) == -1);
		held.mux[1]--;
		held.direction_b |= 1u << bit;
		assert(hd2_identify(&s, &held, &s) == -1);
		assert(!hd2_track(&in, &held) && !in.changed_keys);
		assert(hd2_track(&in, &s) && !in.changed_keys);
	}
	hd2_sample_t both = s;
	both.levels_b ^= 0x280;
	assert(hd2_identify(&s, &both, &s) == -1);
	assert(hd2_identify(&s, &s, &s) == -1);
	const unsigned sequence[] = {64, 96, 32, 0, 96};
	for (unsigned i = 0; i < 5; i++) {
		hd2_sample_t turn = s;
		turn.levels_b |= sequence[i];
		assert(hd2_track(&in, &turn) && !in.changed_keys);
	}
	assert(in.encoder.transitions == 4 && in.encoder.illegal == 1);
	// From rest 11, PTB5 first (with bounce), then PTB6. Reverse twice.
	hd2_inputs_t dial = {0};
	const unsigned levels[] = {96, 64, 96, 64, 0, 64, 96, 32, 0};
	const int clicks[] = {0, 0, 0, 0, 1, 1, 0, 0, -1};
	for (unsigned i = 0; i < sizeof levels / sizeof levels[0]; ++i) {
		hd2_sample_t t = s;
		t.levels_b |= levels[i];
		assert(hd2_track(&dial, &t) && dial.encoder.detents == clicks[i]);
	}
	assert(hd2_wrap_channel(31, 32, 1) == 0 && hd2_wrap_channel(0, 32, -1) == 31);
	assert(hd2_wrap_channel(1, 3, -8) == 2 && !hd2_wrap_channel(0, 0, 1));
	return 0;
}
