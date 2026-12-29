// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 shared LCD/keypad pads and key decoding with a simulated switch matrix.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define PLATFORM_HRC7000_H
#define GPIOC_BASE 0u
#define GPIO_DR 0x00u
#define GPIO_DDR 0x04u
#define GPIO_BOTHEDGE 0x78u
#define HRC_APB_HZ 84000000u

static uint32_t bank_c[31];
static uint32_t diplex2, input_b = UINT32_MAX;
static uint8_t contacts[4], grounded;
#define REG32(address) (bank_c[(address) / 4u])
#define IO_DIPLEX2 diplex2

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static void hrc_pin_write(uint8_t pin, bool high)
{
	uint32_t bit = 1u << (pin - 64u);
	REG32(GPIO_DR) = high ? REG32(GPIO_DR) | bit : REG32(GPIO_DR) & ~bit;
}

static void hrc_pin_out(uint8_t pin, bool high)
{
	hrc_pin_write(pin, high);
	REG32(GPIO_DDR) |= 1u << (pin - 64u);
}

static void hrc_pin_in(uint8_t pin)
{
	if (pin >= 64u) {
		REG32(GPIO_DDR) &= ~(1u << (pin - 64u));
	}
}

static bool hrc_pin_read(uint8_t pin)
{
	if (pin < 64u) {
		return (input_b & (1u << (pin - 32u))) != 0;
	}
	uint32_t outputs = (REG32(GPIO_DDR) >> 11) & 0xFu;
	CHECK((diplex2 & (0xFFFFu << 3)) == (0xFFFFu << 3));
	CHECK((REG32(GPIO_DR) & (1u << 3)) != 0);	// LCD CS stays inactive during the scan
	CHECK((outputs & (outputs - 1u)) == 0);	// at most one column drives
	uint8_t low = grounded;
	for (unsigned column = 0; column < 4; column++) {
		if ((outputs & (1u << column)) != 0) {
			CHECK((REG32(GPIO_DR) & (1u << (11 + column))) == 0);
			low |= contacts[column];
		}
	}
	return (low & (1u << (pin - 71u))) == 0;
}

static uint32_t hrc_cycles(void)
{
	static uint32_t cycles;
	cycles += 420;
	return cycles;
}

static void hrc_barrier(void) {}
static void hrc_lcdc_start(void) {}
static void hrc_lcdc_pixels(const uint16_t *pixels, uint32_t count)
{
	(void)pixels;
	(void)count;
}

#include "../../boards/hd2/ui_io.c"

int main(void)
{
	const uint32_t lcd_mux = 0x00500004u;
	const uint32_t lcd_data = 0x00001004u;
	const uint32_t lcd_dir = 0x00000804u;
	diplex2 = lcd_mux;
	REG32(GPIO_DR) = lcd_data;
	REG32(GPIO_DDR) = lcd_dir;

	hd2_keys_init();
	CHECK((REG32(GPIO_BOTHEDGE) & 0x780u) == 0x780u);
	CHECK(hd2_keys_scan() == 0);
	contacts[0] = 0x1u;	// 1
	contacts[1] = 0x8u;	// 0
	contacts[2] = 0x4u;	// 9
	contacts[3] = 0x2u;	// up
	CHECK(hd2_keys_scan() == ((1u << KEY_1) | (1u << KEY_0) | (1u << KEY_9) | (1u << KEY_UP)));

	grounded = 0x1u;	// SK2 grounds the first sense line for all four columns
	input_b &= ~((1u << 11) | (1u << 9) | (1u << 7));
	CHECK(hd2_keys_scan() == ((1u << KEY_SK2) | (1u << KEY_0) | (1u << KEY_9) | (1u << KEY_UP) |
				 (1u << KEY_PTT) | (1u << KEY_SK1) | (1u << KEY_EMERGENCY)));

	CHECK(diplex2 == lcd_mux);
	CHECK(REG32(GPIO_DR) == lcd_data);
	CHECK(REG32(GPIO_DDR) == lcd_dir);
	if (failures != 0) {
		return 1;
	}
	puts("hd2KeysTest: all passed");
	return 0;
}
