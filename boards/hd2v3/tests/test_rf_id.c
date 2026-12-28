// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stdio.h>
#include "platform.h"

static bool line_read(uint8_t pin);
#define hrc_pin_read line_read
#include "../rf_id.c"
#undef hrc_pin_read

// Exercise the actual GPIO I2C driver. Record master levels on every rising
// clock edge, including the high phases used for repeated START and STOP.
static bool clock_high, released, bits[48];
static unsigned safe, rises, starts, stops, nack_at, stuck, reads;
static uint16_t reply;

void board_rf_safe(void)
{
	assert(safe < 2);
	safe++;
}

void hal_delay_us(uint32_t us)
{
	assert(us == 5 && safe == 1);
}

void hrc_pin_out(uint8_t pin, bool high)
{
	assert(safe == 1);
	if (pin == 8) {
		assert(!high);
		if (clock_high && released) {
			assert(rises == (starts ? 19u : 0u));
			starts++;
		}
		released = false;
		return;
	}
	assert(pin == 7); // No other outputs, including RX enable or band select.
	if (high && !clock_high) {
		assert(rises < 47);
		bits[++rises] = released;
	}
	clock_high = high;
}

void hrc_pin_in(uint8_t pin)
{
	assert(safe == 1 && pin == 8);
	if (clock_high && !released)
		stops++;
	released = true;
}

static bool line_read(uint8_t pin)
{
	assert(safe == 1 && clock_high && released);
	if (!starts) {
		assert(pin == 7 || pin == 8);
		return pin != stuck;
	}
	assert(pin == 8);
	if (rises == 9 || rises == 18 || rises == 28)
		return rises == nack_at;
	assert((rises >= 29 && rises <= 36) || (rises >= 38 && rises <= 45));
	return (reply >> (15u - reads++)) & 1u;
}

static unsigned byte_at(unsigned first)
{
	unsigned byte = 0;
	for (unsigned i = 0; i < 8; ++i)
		byte = byte * 2 + bits[first + i];
	return byte;
}

static void run(unsigned nack, unsigned busy_pin, uint16_t value)
{
	safe = rises = starts = stops = reads = 0;
	released = clock_high = true;
	stuck = busy_pin;
	nack_at = nack;
	reply = value;
	hd2_startup_t state = {0};
	hd2_read_rf_id(&state);
	assert(!safe);
	state.active = true;
	hd2_read_rf_id(&state);
	hd2_read_rf_id(&state); // No retries even on error.
	assert(safe == 2 && state.rf_id_read && released && clock_high);
	assert(state.rf_id_ok == (!nack && !busy_pin));
	if (busy_pin) {
		assert(!starts && !rises && !stops);
		return;
	}
	assert(stops == 1 && starts == (nack == 9 || nack == 18 ? 1u : 2u));
	assert(byte_at(1) == 0xe2);
	if (nack != 9)
		assert(byte_at(10) == 0);
	if (starts == 2)
		assert(byte_at(20) == 0xe3);
	if (nack) {
		assert(rises == nack + 1 && !reads && !state.rf_id);
		return;
	}
	assert(rises == 47 && reads == 16 && !bits[37] && bits[46]);
	assert(state.rf_id == value);
}

int main(void)
{
	run(0, 0, 0x1846);
	run(0, 0, 0xabcd);
	run(9, 0, 0);
	run(18, 0, 0);
	run(28, 0, 0);
	run(0, 7, 0);
	run(0, 8, 0);
	puts("HD2 RF ID transaction, idle, NACK and shutdown checks passed");
}
