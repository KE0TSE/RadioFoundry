// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "v3.h"
#include "platform.h"
#include "pins.h"

// Single ADC2 conversion following platform/hrc7000/adc.c without RTOS locks.
uint16_t hrc_adc_read(uint8_t ch)
{
	if (ch != HD2_BATTERY_ADC)
		return 0;
	const uint32_t bit = 1u << HD2_BATTERY_ADC;
	REG32(ADC_BASE + 0x24) = bit;
	REG32(ADC_BASE + 8) = 0x10000u | bit;
	REG32(ADC_BASE + 0x28) = 0xa20;
	REG32(ADC_BASE + 0xc) = bit;
	REG32(ADC_BASE + 0x14) = 1;
	uint16_t result = 0;
	for (unsigned i = 0; i < 200000; ++i) {
		if (REG32(ADC_BASE + 0xc) & bit) {
			result = REG32(ADC_BASE + 0x34) & 0x3ffu;
			break;
		}
	}
	REG32(ADC_BASE + 0xc) = bit;
	return result;
}

int main(void)
{
	static hd2_startup_t state;
	if (hd2_v3_start(&state))
		while (hd2_v3_poll(&state)) {
		}
	// Hold has been released. Never feed or restart from here.
	for (;;) {
	}
}
