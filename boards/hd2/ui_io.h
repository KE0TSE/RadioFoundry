// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_UI_IO_H
#define HD2_UI_IO_H

#include <stdbool.h>
#include <stdint.h>

#define HD2_LCD_WIDTH 160u
#define HD2_LCD_HEIGHT 128u
#define HD2_SIDE_KEY_COUNT 3u

enum {
	KEY_1, KEY_2, KEY_3, KEY_STAR,
	KEY_4, KEY_5, KEY_6, KEY_0,
	KEY_7, KEY_8, KEY_9, KEY_HASH,
	KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT,
	KEY_PTT, KEY_SK1, KEY_SK2, KEY_EMERGENCY, KEY_COUNT,
};

void hd2_lcd_init(void);
void hd2_lcd_select(void);
void hd2_lcd_reset(bool high);
void hd2_lcd_pixels(const uint16_t *pixels, uint32_t count, bool swap_rb);
void hd2_keys_init(void);
// Caller owns the LCD/keypad bus. LCDC must be idle before switching the pads to GPIO.
uint32_t hd2_keys_scan(void);
void hd2_delay_us(uint32_t us);

#endif
