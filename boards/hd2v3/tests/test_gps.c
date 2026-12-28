// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stddef.h>
#include "gps/gps_rx/gps_rx.h"
#include "gps/gps_rx/gps_power.h"

// Exercise the platform's probe policy across timer wrap, timeout and a disabled setting.
int main(void)
{
	gps_rx_t rx;
	gps_power_t power = {0};
	uint32_t start = UINT32_MAX - 99u;
	gps_rx_init(&rx, start, 5000);
	gps_power_init(&power);
	gps_power_set(&power, false);
	assert(!gps_power_step(&power) && power.on);
	assert(gps_rx_poll(&rx, start + 4999, NULL) == GPS_RX_LISTENING);
	assert(gps_rx_poll(&rx, start + 5000, NULL) == GPS_RX_ABSENT);
	gps_power_absent(&power);
	gps_power_set(&power, true);
	assert(!gps_power_step(&power) && !power.on);

	gps_rx_init(&rx, 0, 5000);
	gps_power_set(&power, false);
	gps_power_init(&power);
	const char *s = "$PMTK010,001*2E\r\n";
	while (*s)
		gps_rx_byte(&rx, (uint8_t)*s++);
	assert(gps_rx_poll(&rx, 20, NULL) == GPS_RX_FOUND);
	gps_power_found(&power);
	assert(gps_power_step(&power) && !power.on);
	gps_power_set(&power, true);
	assert(gps_power_step(&power) && power.on);
	assert(!gps_power_step(&power));
	return 0;
}
