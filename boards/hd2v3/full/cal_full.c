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
	POWER = 0,		// TPWR: 24 frequencies of Low, Medium, High, 0.5 W, in percent
	DEVIATION = 100,	// TDEV: six records of microphone gain, deviation (high, low), CTCSS and DCS deviation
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
#if HD2_TX_FM
	// Which band and spacing each is for isn't known, so only if they agree and make sense
	const uint8_t *d = data + DEVIATION + 4;
	hd2_cal.mic_ok = !memcmp(data + DEVIATION, "TDEV", 4) && d[0] >= 1 && d[0] <= 60 && d[1] == 0 && d[2] >= 10 &&
			 d[2] <= 80 && d[3] >= 1 && d[3] <= 40 && d[4] >= 1 && d[4] <= 40;
	for (unsigned i = 1; i < 6; ++i)
		hd2_cal.mic_ok &= !memcmp(d, d + 5 * i, 5);
	hd2_cal.mic = hd2_cal.mic_ok ? (hd2_mic_t){ d[0], d[2], d[3], d[4] } : (hd2_mic_t){ 27, 39, 16, 16 };
#endif
#if HD2_TX_CARRIER
	hd2_cal.half_ok = !memcmp(data + POWER, "TPWR", 4);
	for (unsigned i = 0; i < HD2_POWER_POINTS; ++i) {
		hd2_cal.half[i] = data[POWER + 4 + 4 * i + 3];
		hd2_cal.half_ok &= hd2_cal.half[i] >= 5 && hd2_cal.half[i] <= 20;
	}
#endif
}

#if HD2_TX_CARRIER
uint32_t hd2_cal_half_watt(uint32_t hz)
{
	static const uint32_t points[HD2_POWER_POINTS] = {	// Hz
		136000000, 142000000, 148000000, 154000000, 161000000, 167000000, 173800000,
		220000000, 230000000, 240000000, 250000000, 260000000,
		401000000, 410000000, 420000000, 430000000, 440000000, 450000000, 469000000, 480000000, 490000000, 500000000,
		510000000, 520000000
	};
	for (unsigned i = 0; hd2_cal.half_ok && i + 1 < HD2_POWER_POINTS; ++i) {
		if (i == 6 || i == 11 || hz < points[i] || hz > points[i + 1])
			continue;	// no line across a gap between bands
		int32_t rise = (hd2_cal.half[i + 1] - hd2_cal.half[i]) * 100;
		int32_t part = (int32_t)((int64_t)rise * (hz - points[i]) / (points[i + 1] - points[i]));
		return (uint32_t)(hd2_cal.half[i] * 100 + part);
	}
	return 0;
}
#endif
