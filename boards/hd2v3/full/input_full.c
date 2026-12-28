// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Keypad, side keys, PTT and channel knob (docs/spec/hardware-hd2v3.md 7.6, 7.9), decoded by the files tested from RAM.
#include "hal_time.h"
#include "front_panel.h"
#include "hd2_full.h"
#include "hd2v3.h"
#include "pins.h"
#include "platform.h"

static hd2_inputs_t inputs;	// knob and keys on port B, updated by the interrupt and the scan
static int32_t taken;
static uint32_t last_raw, stable;

static void track(void)
{
	hd2_sample_t s = {0};
	s.direction_b = REG32(GPIOB_BASE + GPIO_DDR);
	s.levels_b = REG32(GPIOB_BASE + GPIO_EXT);
	hd2_track(&inputs, &s);
}

// Acked before the lines are read, so an edge during the read raises it again.
static void gpiob_isr(void)
{
	hrc_gpio_ack(GPIOB_BASE, hrc_gpio_pending(GPIOB_BASE));
	track();
}

static const hrc_gpio_watch_t watch = {
	.bank = GPIOB_BASE,
	.bits = (1u << (HD2_ENCODER_A & 31)) | (1u << (HD2_ENCODER_B & 31)),
	.isr = gpiob_isr,
	.source = IRQ_GPIOB,
};

static void init(void)
{
	track();
	hrc_gpio_watch_register(&watch);
	hrc_pin_irq(HD2_ENCODER_A, true, true, false);
	hrc_pin_irq(HD2_ENCODER_B, true, true, false);
	hrc_irq_enable(IRQ_GPIOB, true);
}

static hd2_scan_t lines(void)
{
	return (hd2_scan_t){IO_DIPLEX2, REG32(GPIOC_BASE + GPIO_DDR), REG32(GPIOC_BASE + GPIO_EXT)};
}

static uint32_t matrix(void)
{
	hd2_scan_t rows[4];
	uint16_t positions = 0;
	hd2_lcdbus_lock();
	hd2_keypad_lines(true);
	hal_delay_us(10);
	hd2_scan_t idle = lines();
	for (unsigned i = 0; i < 4; ++i) {
		hrc_pin_write(HD2_KEY_ROW_FIRST + i, false);
		hal_delay_us(10);
		rows[i] = lines();
		hrc_pin_write(HD2_KEY_ROW_FIRST + i, true);
		hal_delay_us(10);
	}
	hd2_keypad_lines(false);
	hd2_lcdbus_unlock();
	uint32_t keys = hd2_matrix(&idle, rows, &positions) ? positions : 0;
	// The lower side key pulls its column low with every row high.
	return idle.levels & hrc_gpio_bit(HD2_SIDE_LOWER) ? keys : keys | 1u << KEY_SK2;
}

// Every 10 ms. A change counts once two scans agree.
static uint32_t scan(void)
{
	hrc_gpio_watch_scan();
	uint32_t raw = matrix();
	uint32_t s = hrc_irq_save();
	track();
	raw |= inputs.ptt ? 1u << KEY_PTT : 0;
	raw |= inputs.upper ? 1u << KEY_SK1 : 0;
	raw |= inputs.top ? 1u << KEY_TOP : 0;
	hrc_irq_restore(s);
	if (raw == last_raw)
		stable = raw;
	last_raw = raw;
	if (!(raw & 1u << KEY_SK2))
		hd2_display_repair();
	return stable;
}

static int8_t encoder(void)
{
	return quad_take(&inputs.encoder, &taken);
}

static void encoder_stats(hal_encoder_stats_t *st)
{
	st->detents = inputs.encoder.detents;
	st->transitions = inputs.encoder.transitions;
	st->illegal = inputs.encoder.illegal;
	st->reversals = inputs.encoder.reversals;
	st->steps_per_detent = inputs.encoder.steps;
	hrc_gpio_watch_stats(st);
}

const hal_input_t hd2_input = {
	.init = init, .scan = scan, .encoder = encoder, .encoder_stats = encoder_stats
};
