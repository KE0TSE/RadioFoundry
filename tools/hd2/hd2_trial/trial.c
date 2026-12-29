// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 V2 GPS one-sector XIP display test. No flash, modem traffic or input handlers.
#include "display/st7735/st7735.h"
#include "ui_io.h"
#include "modem/hrc7000/hrc7000.h"
#include "platform.h"

__attribute__((used, section(".trial_id")))
static const char id[] = "RadioFoundry HD2 V2 XIP 01\r\n";

static void delay_ms(uint32_t ms)
{
    hd2_delay_us(ms * 1000u);
}

static const st7735_bus_t bus = {
    .begin = hd2_lcd_select, .end = hrc_lcdc_drain, .cmd = hrc_lcdc_cmd,
    .data = hrc_lcdc_data, .pixels = hd2_lcd_pixels, .reset = hd2_lcd_reset, .delay_ms = delay_ms,
};
static const st7735_t lcd = { .bus = &bus, .width = HD2_LCD_WIDTH, .height = HD2_LCD_HEIGHT };

int main(void)
{
    DAC_DATA_B = 0;
    DAC_PD_CTRL |= DAC_B_OFF;
    hrc_clock_init();
    REG32(HRC7000_REG_BASE + C7_FM_PTT) = 0;
    REG32(HRC7000_REG_BASE + C7_LAYER2_TXRX_CTRL) = 0;
    hrc_barrier();
    hrc_host_uart_init();
    TMR_LOAD(TIMER_CLOCK) = UINT32_MAX;
    TMR_CTRL(TIMER_CLOCK) = TMR_CTRL_INT_MASK | TMR_CTRL_EN;
    hd2_lcd_init();
    st7735_init(&lcd);
    st7735_fill_raw(&lcd, 0, 0, 160, 128, 0);
    st7735_fill_raw(&lcd, 6, 6, 154, 34, 0x07ffu);
    st7735_fill_raw(&lcd, 6, 38, 154, 66, 0xf81fu);
    st7735_fill_raw(&lcd, 6, 70, 154, 98, 0xffe0u);
    hrc_backlight(100);
    for (;;) {
        for (unsigned i = 0; i < sizeof(id)-1; i++) {
            unsigned wait = 200000;
            while (!hrc_uart_poll_tx(UART0_BASE, id[i]) && --wait) {}
        }
        st7735_fill_raw(&lcd, 6, 108, 154, 122, 0xffffu);
        delay_ms(500);
        st7735_fill_raw(&lcd, 6, 108, 154, 122, 0);
        delay_ms(500);
    }
}
