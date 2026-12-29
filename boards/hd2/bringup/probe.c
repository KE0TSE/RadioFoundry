// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include "display/st7735/st7735.h"
#include "ui_io.h"
#include "modem/hrc7000/hrc7000.h"
#include "platform.h"

__attribute__((used, section(".probe_id")))
static const char probe_id[] = "RadioFoundry HD2 V2 RAM";

static const char *const keys[] = {
	"1", "2", "3", "*", "4", "5", "6", "0", "7", "8", "9", "#",
	"MENU", "UP", "DOWN", "EXIT", "PTT", "SK1", "SK2", "EMERGENCY",
};

static void delay_ms(uint32_t ms)
{
	hd2_delay_us(ms * 1000u);
}

static void uart_print(const char *message)
{
	for (; *message; message++) {
		uint32_t attempts = 200000;
		while (!hrc_uart_poll_tx(UART0_BASE, (uint8_t)*message)) {
			if (--attempts == 0) {
				return;
			}
		}
	}
}

static const st7735_bus_t lcd_bus = {
	.begin = hd2_lcd_select,
	.end = hrc_lcdc_drain,
	.cmd = hrc_lcdc_cmd,
	.data = hrc_lcdc_data,
	.pixels = hd2_lcd_pixels,
	.reset = hd2_lcd_reset,
	.delay_ms = delay_ms,
};

static const st7735_t lcd = { .bus = &lcd_bus, .width = HD2_LCD_WIDTH, .height = HD2_LCD_HEIGHT };

static void report_keys(uint32_t current, uint32_t previous)
{
	for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		uint32_t mask = 1u << i;
		if ((current ^ previous) & mask) {
			uart_print(current & mask ? "down " : "up ");
			uart_print(keys[i]);
			uart_print("\r\n");
		}
	}
	if ((current == 0) != (previous == 0)) {
		st7735_fill_raw(&lcd, 0, 112, HD2_LCD_WIDTH, HD2_LCD_HEIGHT, current ? 0xFFFFu : 0);
	}
}

int main(void)
{
	// The probe has no RF path. Hold the PA drive at zero and disable modem transmit before setting up the LCD.
	DAC_DATA_B = 0;
	DAC_PD_CTRL |= DAC_B_OFF;
	hrc_clock_init();
	REG32(HRC7000_REG_BASE + C7_FM_PTT) = 0;
	REG32(HRC7000_REG_BASE + C7_LAYER2_TXRX_CTRL) = 0;	// both slot directions idle
	hrc_barrier();
	hrc_host_uart_init();
	uart_print(probe_id);
	uart_print("\r\n");

	TMR_LOAD(TIMER_CLOCK) = UINT32_MAX;
	TMR_CTRL(TIMER_CLOCK) = TMR_CTRL_INT_MASK | TMR_CTRL_EN;
	hd2_keys_init();
	hd2_lcd_init();
	st7735_init(&lcd);
	st7735_fill_raw(&lcd, 0, 0, HD2_LCD_WIDTH / 3, 112, 0xF800u);
	st7735_fill_raw(&lcd, HD2_LCD_WIDTH / 3, 0, 2 * HD2_LCD_WIDTH / 3, 112, 0x07E0u);
	st7735_fill_raw(&lcd, 2 * HD2_LCD_WIDTH / 3, 0, HD2_LCD_WIDTH, 112, 0x001Fu);
	hrc_backlight(100);
	uart_print("LCD initialized. Key scans follow.\r\n");

	uint32_t last = 0;
	uint32_t stable = 0;
	for (;;) {
		uint32_t raw = hd2_keys_scan();
		if (raw == last && raw != stable) {
			report_keys(raw, stable);
			stable = raw;
		}
		last = raw;
		delay_ms(10);
	}
}
