// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include "FreeRTOS.h"
#include "semphr.h"
#include "hal_display.h"
#include "hal_input.h"
#include "hal_time.h"
#include "display/st7735/st7735.h"
#include "input/quadrature/quadrature.h"
#include "pins.h"
#include "platform.h"
#include "ui_io.h"

// The input and UI tasks share PTC7-14. Hold ownership until the last LCD cycle has finished.
static SemaphoreHandle_t bus_lock;

static void bus_begin(void)
{
	xSemaphoreTake(bus_lock, portMAX_DELAY);
	hd2_lcd_select();
}

static void bus_end(void)
{
	hrc_lcdc_drain();
	xSemaphoreGive(bus_lock);
}

static const st7735_bus_t lcd_bus = {
	.begin = bus_begin,
	.end = bus_end,
	.cmd = hrc_lcdc_cmd,
	.data = hrc_lcdc_data,
	.pixels = hd2_lcd_pixels,
	.reset = hd2_lcd_reset,
	.delay_ms = hal_delay_ms,
};

static const st7735_t panel = {
	.bus = &lcd_bus,
	.width = HD2_LCD_WIDTH,
	.height = HD2_LCD_HEIGHT,
};

static void display_init(void)
{
	// The startup task initializes the display before starting the two users of the lock.
	bus_lock = xSemaphoreCreateMutex();
	configASSERT(bus_lock != NULL);
	hd2_lcd_init();
	st7735_init(&panel);
}

static void flush(const void *fb, uint16_t y0, uint16_t y1)
{
	st7735_write_rows(&panel, fb, y0, y1);
}

const hal_display_t hd2_display = {
	.width = HD2_LCD_WIDTH,
	.height = HD2_LCD_HEIGHT,
	.bpp = 16,
	.init = display_init,
	.flush = flush,
	.set_backlight = hrc_backlight,
};

// Both lines rest at the same level. Capture both edges in one bank read.
#define ENC_STEPS 2u
static quad_dec_t selector;
static int32_t taken;
static volatile bool selector_ready;

static uint8_t selector_levels(void)
{
	uint32_t levels = REG32(GPIOB_BASE + GPIO_EXT);
	return QUAD_AB(levels & hrc_gpio_bit(HD2_PIN_ENC_A), levels & hrc_gpio_bit(HD2_PIN_ENC_B));
}

// The 1 kHz tick is the sole owner of the decoder. Do not enable the
// GPIOB edge IRQ. Once two edges coalesce in that bank the direction is
// unknowable. On this selector the shortest measured edge spacing was 5 ms.
_Static_assert(configTICK_RATE_HZ == 1000 && configUSE_TICK_HOOK, "HD2 selector requires 1 ms sampling");
#ifndef HRC_ENCODER_TICK
#error HD2 selector tick missing
#endif

void hrc_encoder_sample(void)
{
#if HD2_TX_BENCH
	extern void hd2_tx_tick(void);
	hd2_tx_tick();
#endif
	if (selector_ready)
		quad_sample(&selector, selector_levels());
}

static void input_init(void)
{
	hd2_keys_init();
	hrc_pin_in(HD2_PIN_ENC_A);
	hrc_pin_in(HD2_PIN_ENC_B);
	uint32_t irq = hrc_irq_save();
	quad_init(&selector, ENC_STEPS, QUAD_REST_EQUAL, selector_levels());
	taken = 0;
	selector_ready = true;
	hrc_irq_restore(irq);
}

static int8_t encoder(void)
{
	return quad_take(&selector, &taken);
}

static void encoder_stats(hal_encoder_stats_t *st)
{
	st->detents = selector.detents;
	st->transitions = selector.transitions;
	st->illegal = selector.illegal;
	st->reversals = selector.reversals;
	st->steps_per_detent = ENC_STEPS;
	st->irq_watch = false;
}

static uint32_t scan(void)
{
	xSemaphoreTake(bus_lock, portMAX_DELAY);
	uint32_t pressed = hd2_keys_scan();
	xSemaphoreGive(bus_lock);
	return pressed;
}

const hal_input_t hd2_input = {
	.init = input_init,
	.scan = scan,
	.encoder = encoder,
	.encoder_stats = encoder_stats,
};

const keymap_entry_t hd2_keymap[KEY_COUNT] = {
	{ .bit = KEY_0, .short_action = ACT_DIGIT_0 },
	{ .bit = KEY_1, .short_action = ACT_DIGIT_1 },
	{ .bit = KEY_2, .short_action = ACT_DIGIT_2 },
	{ .bit = KEY_3, .short_action = ACT_DIGIT_3 },
	{ .bit = KEY_4, .short_action = ACT_DIGIT_4 },
	{ .bit = KEY_5, .short_action = ACT_DIGIT_5 },
	{ .bit = KEY_6, .short_action = ACT_DIGIT_6 },
	{ .bit = KEY_7, .short_action = ACT_DIGIT_7 },
	{ .bit = KEY_8, .short_action = ACT_DIGIT_8 },
	{ .bit = KEY_9, .short_action = ACT_DIGIT_9 },
	{ .bit = KEY_STAR, .short_action = ACT_QUICK, .long_action = ACT_QUICK },
	{ .bit = KEY_HASH, .short_action = ACT_CONTEXT, .long_action = ACT_CONTEXT },
	{ .bit = KEY_MENU, .short_action = ACT_SELECT, .long_action = ACT_SELECT },
	{ .bit = KEY_EXIT, .short_action = ACT_BACK, .long_action = ACT_BACK },
	{ .bit = KEY_UP, .short_action = ACT_NAV_UP, .long_action = ACT_NAV_UP, .repeat = true },
	{ .bit = KEY_DOWN, .short_action = ACT_NAV_DOWN, .long_action = ACT_NAV_DOWN, .repeat = true },
	{ .bit = KEY_PTT, .short_action = ACT_PTT, .raw_edges = true },
	{ .bit = KEY_SK1, .short_action = ACT_USER_1, .long_action = ACT_USER_1 },
	{ .bit = KEY_SK2, .short_action = ACT_USER_2, .long_action = ACT_USER_2 },
	{ .bit = KEY_EMERGENCY, .short_action = ACT_USER_3, .long_action = ACT_USER_3 },
};

const uint8_t hd2_side_keys[HD2_SIDE_KEY_COUNT] = { KEY_SK1, KEY_SK2, KEY_EMERGENCY };
const char *const hd2_side_key_names[HD2_SIDE_KEY_COUNT] = { "SK1", "SK2", "Emergency" };
