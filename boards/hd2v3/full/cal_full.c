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
	DMR_DEVIATION = 1025,	// DTDE
	CENTERS = 6,
	LENGTH = CENTER + 4 + 2 * CENTERS
};

#if HD2_TRANSMIT
static void load_dmr(void);
#endif

hd2_cal_t hd2_cal = { .center = HD2_CENTER_DEFAULT };

void hd2_cal_load(void)
{
	uint8_t data[LENGTH];
	hd2_cal = (hd2_cal_t){ .center = HD2_CENTER_DEFAULT };
#if HD2_TRANSMIT
	load_dmr();
#endif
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
#if HD2_TRANSMIT
	// Which band and spacing each is for isn't known, so only if they agree and make sense
	const uint8_t *d = data + DEVIATION + 4;
	hd2_cal.mic_ok = !memcmp(data + DEVIATION, "TDEV", 4) && d[0] >= 1 && d[0] <= 60 && d[1] == 0 && d[2] >= 10 &&
			 d[2] <= 80 && d[3] >= 1 && d[3] <= 40 && d[4] >= 1 && d[4] <= 40;
	for (unsigned i = 1; i < 6; ++i)
		hd2_cal.mic_ok &= !memcmp(d, d + 5 * i, 5);
	hd2_cal.mic = hd2_cal.mic_ok ? (hd2_mic_t){ d[0], d[2], d[3], d[4] } : (hd2_mic_t){ 27, 39, 16, 16 };
	// A level counts if it is inside stock's range and above the one below it, at every point around the two bands sent on
	static const uint8_t column[HD2_LEVELS] = {3, 0, 1, 2}, least[] = {5, 8, 15, 30}, most[] = {20, 22, 40, HD2_POWER_TOP};
	hd2_cal.levels_ok = memcmp(data + POWER, "TPWR", 4) ? 0 : (1u << HD2_LEVELS) - 1;
	for (unsigned i = 0; i < HD2_POWER_POINTS; ++i)
		for (unsigned n = 0; n < HD2_LEVELS; ++n) {
			uint8_t *at = hd2_cal.power[i], v = at[n] = data[POWER + 4 + 4 * i + column[n]];
			bool used = i == 1 || i == 2 || (i >= 14 && i <= 17);	// 142, 148 and 420 to 450 MHz
			if (used && (v < least[n] || v > most[n] || (n && v <= at[n - 1])))
				hd2_cal.levels_ok &= (uint8_t)~(1u << n);
		}
#endif
}

#if HD2_TRANSMIT
static const uint32_t points[HD2_POWER_POINTS] = {	// Hz
	136000000, 142000000, 148000000, 154000000, 161000000, 167000000, 173800000,
	220000000, 230000000, 240000000, 250000000, 260000000,
	401000000, 410000000, 420000000, 430000000, 440000000, 450000000, 469000000, 480000000, 490000000, 500000000,
	510000000, 520000000
};

// Hundredths, on a straight line between the two points around hz. 0: outside a band's points
static uint32_t between(const uint8_t *table, unsigned stride, uint32_t hz, bool power)
{
	for (unsigned i = 0; i + 1 < HD2_POWER_POINTS; ++i) {
		if (i == 6 || i == 11 || hz < points[i] || hz > points[i + 1])
			continue;	// no line across a gap between bands
		if (power) {
			// V3.2.1 truncates the completed interpolation, including on falling slopes.
			// Use positive weights so a negative step cannot round toward zero.
			uint32_t span = points[i + 1] - points[i], offset = hz - points[i];
			uint64_t sum = (uint64_t)table[i * stride] * (span - offset) +
				       (uint64_t)table[(i + 1) * stride] * offset;
			return (uint32_t)(sum / span) * 100u;
		}
		int32_t from = table[i * stride], rise = (table[(i + 1) * stride] - from) * 100;
		int32_t part = (int32_t)((int64_t)rise * (hz - points[i]) / (points[i + 1] - points[i]));
		return (uint32_t)(from * 100 + part);
	}
	return 0;
}

uint32_t hd2_cal_power(uint32_t hz, uint8_t level)
{
	return level < HD2_LEVELS && hd2_cal.levels_ok >> level & 1 ? between(&hd2_cal.power[0][level], HD2_LEVELS, hz, true) : 0;
}

#ifdef HD2_FM_BENCH
#ifdef HD2_FULL_HOST_H
hd2_fm_profile_t hd2_trials[2];
#else
static const hd2_fm_profile_t hd2_trials[2] = {
#include "../../../build/hd2-fm-private.inc"
};
#endif

// Manual FM tests only. A mismatch rejects the entire row. No factory writes,
// no extrapolation to other frequencies. High remains bounded by the board ceiling.
uint32_t hd2_cal_fm_bench(uint32_t hz, uint8_t level)
{
	uint32_t factory = hd2_cal_power(hz, level);
	if (level >= HD2_LEVELS || !factory || (hz != 146550000u && hz != 446050000u))
		return factory;
	const hd2_fm_profile_t *row = &hd2_trials[hz == 446050000u];
	static const uint16_t max100[HD2_LEVELS] = {2000, 2200, 4000, HD2_POWER_TOP * 100};
	for (unsigned i = 0; i < HD2_LEVELS; ++i) {
		if (!row->base[i] || row->base[i] != hd2_cal_power(hz, i))
			return factory;
		unsigned trial = row->base[i] + row->add[i];
		if (row->add[i] > 100 || trial > max100[i] ||
		    (i < HD2_HIGH && trial >= row->base[i + 1]))
			return factory;
	}
	return factory + row->add[level];
}
#endif

void hd2_cal_dmr(uint32_t hz, uint8_t *gain, uint8_t *first, uint8_t *second)
{
	uint8_t *out[] = {gain, first, second};
	for (unsigned i = 0; i < 3; ++i)
		*out[i] = (uint8_t)((between(&hd2_cal.dmr[0][i], 3, hz, false) + 50) / 100);
}

// DTDE: 24 records of codec microphone gain and the two modulation levels
static void load_dmr(void)
{
	uint8_t data[4 + sizeof hd2_cal.dmr];
	hd2_cal.dmr_ok = hrc_flash_spi0.read(AT + DMR_DEVIATION, data, sizeof data) && !memcmp(data, "DTDE", 4);
	memcpy(hd2_cal.dmr, data + 4, sizeof hd2_cal.dmr);
	for (unsigned i = 0; i < HD2_POWER_POINTS; ++i) {
		const uint8_t *r = hd2_cal.dmr[i];
		hd2_cal.dmr_ok &= r[0] <= 63 && r[1] >= 10 && r[1] <= 110 && r[2] >= 10 && r[2] <= 110 && r[1] <= r[2] + 5 &&
				  r[2] <= r[1] + 5;
	}
	// Stock's default is known at the ends of each band (7.16), so a line between them. 220 MHz is never sent on
	for (unsigned i = 0; !hd2_cal.dmr_ok && i < HD2_POWER_POINTS; ++i) {
		bool uhf = i >= 12;
		uint32_t lo = uhf ? 401000000 : 136000000, hi = uhf ? 520000000 : 173800000, top = uhf ? 29 : 87, bottom = uhf ? 22 : 66;
		uint32_t at = points[i] > hi ? hi : points[i];
		uint8_t level = (uint8_t)(top - ((top - bottom) * ((at - lo) / 1000) + (hi - lo) / 2000) / ((hi - lo) / 1000));
		hd2_cal.dmr[i][0] = 4;
		hd2_cal.dmr[i][1] = hd2_cal.dmr[i][2] = level;
	}
}
#endif
