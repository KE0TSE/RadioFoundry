// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "receive.h"

static uint16_t regs[2][128];
static unsigned page, attempts, fault;
static bool enabled, uhf, disconnected;

static bool put(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	assert(!enabled && reg < 128);
	if (reg == 0x30 && page == 0)
		assert(!(value & 0x40)); // tx_on must never be requested
	if (++attempts == fault || disconnected)
		return false;
	if (reg == 0x7F) {
		assert(value <= 1);
		page = value;
	} else {
		regs[page][reg] = value;
	}
	return true;
}

static bool get(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	assert(!enabled && reg < 128);
	if (++attempts == fault || disconnected)
		return false;
	*value = regs[page][reg];
	return true;
}

static void enable(bool on)
{
	if (on)
		assert((regs[0][0x30] & 0x60) == 0x20);
	enabled = on;
}

static void band(bool high)
{
	assert(!enabled && !(regs[0][0x30] & 0x60));
	uhf = high;
}

static at1846s_t chip;
static const at1846s_bus_t bus = {.write = put, .read = get};
static const hd2_receiver_t rx = {&chip, enable, band, NULL};

static void reset(unsigned fail)
{
	memset(regs, 0, sizeof(regs));
	at1846s_attach(&chip, &bus);
	page = attempts = 0;
	enabled = false;
	fault = fail;
}

static bool digital(void)
{
	return hd2_receive(&rx, 409750000, AT1846S_MODE_DMR, AT1846S_BW_12K5);
}

int main(void)
{
	reset(0);
	assert(digital() && enabled && uhf);
	assert(regs[0][0x29] == 0x64 && regs[0][0x2A] == 0x0960 && regs[0][0x30] == 0x6026);
	unsigned steps = attempts;
	assert(hd2_receive(&rx, 146520000, AT1846S_MODE_FM, AT1846S_BW_25K));
	assert(enabled && !uhf && regs[0][0x30] == 0x7026);
	assert(!hd2_receive(&rx, 399999999, AT1846S_MODE_FM, AT1846S_BW_12K5) && !enabled);
	assert(hd2_receive(&rx, 400000000, AT1846S_MODE_FM, AT1846S_BW_12K5) && uhf);
	assert(!hd2_receive(&rx, 440000000, AT1846S_MODE_DMR, AT1846S_BW_25K) && !enabled);
	assert(hd2_receive_stop(&rx) && !enabled && !(regs[0][0x30] & 0x60));
	for (unsigned n = 1; n <= steps; n++) {
		reset(n);
		assert(!digital() && !enabled);
		fault = 0;
		assert(digital() && enabled && uhf);
		assert(regs[0][0x29] == 0x64 && regs[0][0x2A] == 0x0960);
	}
	printf("Recovered from %u simulated receiver bus failures\n", steps);

	// Losing the bus on a retune must still cut the board RX path. A software
	// state change does not prove the chip received the idle command.
	disconnected = true;
	assert(!hd2_receive(&rx, 146520000, AT1846S_MODE_FM, AT1846S_BW_25K));
	assert(!enabled && regs[0][0x30] == 0x6026);
	disconnected = false;
	assert(hd2_receive(&rx, 146520000, AT1846S_MODE_FM, AT1846S_BW_25K));
	assert(enabled && !uhf && regs[0][0x30] == 0x7026);
	assert(hd2_receive_stop(&rx) && !enabled);

	// Arbitrary test points, not calibration for a real pack.
	hd2_scale_t scale = {400, 6000, 800, 8000};
	uint16_t mv = 1;
	assert(!hd2_battery_mv(NULL, 520, &mv) && !mv);
	assert(!hd2_battery_mv(&scale, 0, &mv));
	assert(!hd2_battery_mv(&scale, 399, &mv));
	assert(!hd2_battery_mv(&scale, 801, &mv));
	for (unsigned i = 400; i <= 800; i++)
		assert(hd2_battery_mv(&scale, i, &mv) && mv == 6000 + 5 * (i - 400));
	scale.high_raw = 400;
	assert(!hd2_battery_mv(&scale, 400, &mv) && !mv);
	return 0;
}
