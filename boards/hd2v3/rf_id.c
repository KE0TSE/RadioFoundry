// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// HD2 spec 7.10. One register pointer and two input bytes, no RF initialization.
#include "v3.h"
#include "board.h"
#include "pins.h"
#include "platform.h"
#include "hal_time.h"
#include "bus/i2c_gpio/i2c_gpio.h"

static void scl(bool high)
{
	hrc_pin_out(HD2_RF_SCL, high);
}

static void sda(bool release)
{
	if (release)
		hrc_pin_in(HD2_RF_SDA);
	else
		hrc_pin_out(HD2_RF_SDA, false);
}

static bool data_high(void)
{
	return hrc_pin_read(HD2_RF_SDA);
}

const i2c_gpio_t hd2_rf_bus = {
	.scl = scl, .sda = sda, .sda_in = data_high,
	.delay_us = hal_delay_us, .half_us = 5
};

void hd2_read_rf_id(hd2_startup_t *state)
{
	if (!state || !state->active || state->rf_id_read)
		return;
	board_rf_safe();
	sda(true);
	scl(true);
	hal_delay_us(hd2_rf_bus.half_us);
	const uint8_t reg = 0;
	uint8_t reply[2];
	bool ok = hrc_pin_read(HD2_RF_SCL) && data_high() &&
		  i2c_gpio_write_read(&hd2_rf_bus, 0x71, &reg, 1, reply, 2);
	board_rf_safe();
	state->rf_id = ok ? ((uint16_t)reply[0] << 8) | reply[1] : 0;
	state->rf_id_ok = ok;
	state->rf_id_read = true;
}
