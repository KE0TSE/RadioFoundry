// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Spec 7.10-11. Single owner in the RAM diagnostic.
#include "receive.h"
#include "v3.h"
#include "board.h"
#include "pins.h"
#include "platform.h"
#include "hal_time.h"
#include "bus/i2c_gpio/i2c_gpio.h"

extern const i2c_gpio_t hd2_rf_bus;
static bool fault;

static bool fail_closed(void)
{
	fault = true;
	board_rf_safe();
	return false;
}

// Only register write path. No RX table needs this bit on either page.
// Never trust the page cache across a reset or a failed page select.
static bool locked_write(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	if (fault)
		return false;
	if (reg >= 0x80 || (reg == 0x30 && (value & 0x40)))
		return fail_closed();
	uint8_t packet[] = {reg, value >> 8, value & 255};
	return i2c_gpio_write(&hd2_rf_bus, 0x71, packet, sizeof packet) || fail_closed();
}

static bool read_reg(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t bytes[2];
	if (fault)
		return false;
	if (!i2c_gpio_write_read(&hd2_rf_bus, 0x71, &reg, 1, bytes, 2))
		return fail_closed();
	*value = (bytes[0] << 8) | bytes[1];
	return true;
}

static void delay_ms(uint32_t ms)
{
	while (ms && !fault) {
		uint32_t step = ms > 10 ? 10 : ms;
		hal_delay_us(step * 1000);
		ms -= step;
		if (!hd2_setup_feed())
			fail_closed();
	}
}

static void enable(bool on)
{
	hrc_pin_out(HD2_RX_EN, on && !fault);
}

static void band(bool uhf)
{
	hrc_pin_out(HD2_UHF, uhf);
}

static const at1846s_bus_t bus = {
	.write = locked_write, .read = read_reg, .delay_ms = delay_ms
};
static at1846s_t chip = {.bus = &bus};
static const hd2_receiver_t rx = {.chip = &chip, .enable = enable, .band = band};
static uint32_t tuned_at;
static bool sampled;

static void stop_fault(hd2_startup_t *s)
{
	fail_closed();
	s->listening = false;
	s->rx_failed = true;
}

static void tune(hd2_startup_t *s, unsigned i)
{
	if (!hd2_receive(&rx, 162400000u + i * 25000u, AT1846S_MODE_FM, AT1846S_BW_25K)) {
		stop_fault(s);
		return;
	}
	tuned_at = hal_millis();
	sampled = false;
	s->channel = i;
	s->listening = true;
}

void hd2_weather_start(hd2_startup_t *s)
{
	if (!s->active || s->listening || !s->rf_id_read || !s->rf_id_ok || s->rf_id != 0x1846)
		return;
	board_rf_safe();
	if (fault || !hd2_setup_feed() || !at1846s_init(&chip) || fault || !at1846s_init_finish(&chip)) {
		stop_fault(s);
		return;
	}
	tune(s, 0);
}

void hd2_weather_poll(hd2_startup_t *s)
{
	if (!s->active || !s->listening)
		return;
	unsigned i = s->channel;
	uint32_t elapsed = hal_millis() - tuned_at;
	if (!sampled && elapsed >= 100) {
		if (!at1846s_read_signal(&chip, &s->signal[i], &s->noise[i])) {
			stop_fault(s);
			return;
		}
		s->valid |= 1u << i;
		sampled = true;
	} else if (elapsed >= 1000) {
		tune(s, (i + 1) % 7);
	}
}
