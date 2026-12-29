// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The radio's own tuning data, read once at start and never written: 0x40 on the data flash, each part behind its tag
// (docs/spec/hardware-hd2v3.md 7.16). Nothing else of stock's areas is read.
#include <string.h>
#include "hd2_full.h"
#include "platform.h"

enum {
	AT = 0x40,
	CENTER = 134,		// FERR: six 16-bit values, high byte first
	CENTERS = 6,
	LENGTH = CENTER + 4 + 2 * CENTERS
};

hd2_cal_t hd2_cal = { .center = HD2_CENTER_DEFAULT };

void hd2_cal_load(void)
{
	uint8_t data[LENGTH];
	hd2_cal = (hd2_cal_t){ .center = HD2_CENTER_DEFAULT };
	if (!hrc_flash_spi0.read(AT, data, sizeof data))
		return;
	const uint8_t *p = data + CENTER + 4;
	unsigned t = p[0] << 8 | p[1];
	// Which band each belongs to isn't known, so only if they agree
	hd2_cal.center_ok = !memcmp(data + CENTER, "FERR", 4) && t >= 64 && t <= 192;
	for (unsigned i = 1; i < CENTERS; ++i)
		hd2_cal.center_ok &= (unsigned)(p[2 * i] << 8 | p[2 * i + 1]) == t;
	if (hd2_cal.center_ok)
		hd2_cal.center = (uint8_t)t;
}
