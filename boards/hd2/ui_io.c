// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include "ui_io.h"
#include "input/keymatrix/keymatrix.h"
#include "platform.h"
#include "pins.h"

// HD2 V2 wiring reported in fenfir/hd2_infodump, Developer Handbook chapters 4, 10 and 11.
// PTC7–14 are shared by the LCD and the keypad. Only one owns them at a time.
#define LCD_RESET	66u	// PTC2, held on GPIO
#define LCD_PINS	(0xFFFFu << 3)	// IO_DIPLEX2 bits 3–18 belong to the i8080 controller
#define LCD_RESET_BIT	(1u << 2)	// PTC2 stays on GPIO
#define LCD_CS_BIT	(1u << 3)	// PTC3, active low
#define KEYPAD_PINS	(0xFFu << 7)	// GPIOC data and direction bits for the keypad
#define KEY_SENSE_MASK	(0x0Fu << 7)
#define FIRST_SENSE	71u	// PTC7
#define FIRST_DRIVE	75u	// PTC11
#define PIN_EMERGENCY	39u	// PTB7

// A drive column is a row from the shared decoder's point of view.
static const uint8_t positions[] = {
	KEY_1, KEY_2, KEY_3, KEY_STAR,
	KEY_4, KEY_5, KEY_6, KEY_0,
	KEY_7, KEY_8, KEY_9, KEY_HASH,
	KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT,
};
static const uint8_t direct[] = {
	KEY_SK2, KEYMATRIX_NONE, KEYMATRIX_NONE, KEYMATRIX_NONE,
};
static const keymatrix_t matrix = { .rows = 4, .cols = 4, .map = positions, .direct = direct };

void hd2_delay_us(uint32_t us)
{
	uint32_t start = hrc_cycles();
	uint32_t cycles = us * (HRC_APB_HZ / 1000000u);
	while (hrc_cycles() - start < cycles) {
	}
}

void hd2_lcd_select(void)
{
	IO_DIPLEX2 = (IO_DIPLEX2 & ~LCD_PINS) | LCD_RESET_BIT;
	hrc_barrier();
}

void hd2_lcd_reset(bool high)
{
	hrc_pin_write(LCD_RESET, high);
}

void hd2_lcd_pixels(const uint16_t *pixels, uint32_t count, bool swap_rb)
{
	(void)swap_rb;	// The type 0 panel sends RGB in native order.
	hrc_lcdc_pixels(pixels, count);
}

void hd2_lcd_init(void)
{
	hrc_pin_out(LCD_RESET, true);
	hd2_lcd_select();
	hrc_lcdc_start();
}

void hd2_keys_init(void)
{
	// The board's keypad sense pads need the GPIOC selector at offset 0x78.
	REG32(GPIOC_BASE + GPIO_BOTHEDGE) |= KEY_SENSE_MASK;
	hrc_pin_in(HD2_PIN_PTT);
	hrc_pin_in(HD2_PIN_SK1);
	hrc_pin_in(PIN_EMERGENCY);
}

static uint8_t sense_keys(void)
{
	uint8_t low = 0;
	for (uint8_t i = 0; i < matrix.cols; i++) {
		if (!hrc_pin_read(FIRST_SENSE + i)) {
			low |= 1u << i;
		}
	}
	return low;
}

uint32_t hd2_keys_scan(void)
{
	uint32_t mux = IO_DIPLEX2;
	uint32_t data = REG32(GPIOC_BASE + GPIO_DR);
	uint32_t direction = REG32(GPIOC_BASE + GPIO_DDR);
	REG32(GPIOC_BASE + GPIO_DR) = data | LCD_CS_BIT;
	REG32(GPIOC_BASE + GPIO_DDR) = (direction & ~KEYPAD_PINS) | LCD_CS_BIT;
	hrc_barrier();
	IO_DIPLEX2 = mux | LCD_PINS;
	hrc_barrier();
	hd2_delay_us(5);
	uint8_t idle = sense_keys();
	uint8_t driven[4];
	for (uint8_t i = 0; i < matrix.rows; i++) {
		hrc_pin_out(FIRST_DRIVE + i, false);
		hd2_delay_us(5);
		driven[i] = sense_keys();
		hrc_pin_in(FIRST_DRIVE + i);
	}
	// Return the shared pins to the display before restoring the GPIO latch.
	IO_DIPLEX2 = mux;
	hrc_barrier();
	REG32(GPIOC_BASE + GPIO_DR) = data;
	REG32(GPIOC_BASE + GPIO_DDR) = direction;
	hrc_barrier();

	uint32_t bits = keymatrix_decode(&matrix, idle, driven);
	bits |= (uint32_t)!hrc_pin_read(HD2_PIN_PTT) << KEY_PTT;
	bits |= (uint32_t)!hrc_pin_read(HD2_PIN_SK1) << KEY_SK1;
	bits |= (uint32_t)!hrc_pin_read(PIN_EMERGENCY) << KEY_EMERGENCY;
	return bits;
}
