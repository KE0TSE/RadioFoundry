// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// A quarter of a sine, 64 steps plus the 90 degree point, Q15: the page's tones (radio/pager.c pager_gen_samples).
// Generated: sin(2 pi i / 256) * 32767 for i = 0..64
#ifndef RADIO_PAGER_SINE_H
#define RADIO_PAGER_SINE_H

#include <stdint.h>

// The first quadrant only: the generator mirrors it for the other three
static const int16_t pager_sin_q15[65] = {
	0, 804, 1608, 2410, 3212, 4011, 4808, 5602,
	6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793,
	12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
	18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
	23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
	27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
	30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
	32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
	32767,
};

#endif
