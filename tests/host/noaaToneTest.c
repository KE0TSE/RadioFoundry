// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// The NOAA weather alert's 1050 Hz detector and the weather channels (core/noaa, docs/spec/noaa-alert.md 2): an
// alert from about 3 s of the tone, one per tone however long, a new one after a gap; nothing from near frequencies,
// a weak tone, a short one or silence; and the seven channels
#include <math.h>
#include <stdio.h>
#include "noaa/noaa_tone.h"
#include "noaa/noaa_channels.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// n samples of a tone at hz (0: silence), with noise of amplitude noise, at 8 kHz; the alerts it gave
static unsigned feed(noaa_tone_t *s, double hz, double amp, unsigned n, double noise)
{
	static unsigned long t;	// one clock: a tone that goes on stays in phase
	static uint32_t seed = 12345u;
	unsigned events = 0;
	for (unsigned i = 0; i < n; ++i, ++t) {
		seed = seed * 1103515245u + 12345u;
		double r = ((double)((seed >> 16) & 0x7FFF) / 16384.0 - 1.0) * noise;
		double v = amp * sin(6.283185307179586 * hz * (double)t / 8000.0) + r;
		events += noaa_tone_sample(s, (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v));
	}
	return events;
}

static void test_channels(void)
{
	static const uint32_t wx[NOAA_CHANNEL_COUNT] = { 162550000u, 162400000u, 162475000u, 162425000u, 162450000u,
							 162500000u, 162525000u };
	for (unsigned i = 1; i <= NOAA_CHANNEL_COUNT; ++i) {
		CHECK(noaa_channel_hz(i) == wx[i - 1]);
		CHECK(noaa_is_channel_hz(wx[i - 1]));
	}
	CHECK(noaa_channel_hz(0) == 0 && noaa_channel_hz(8) == 0);
	CHECK(!noaa_is_channel_hz(146520000u) && !noaa_is_channel_hz(162562500u) && !noaa_is_channel_hz(0));
}

static void test_tone(void)
{
	noaa_tone_t s;
	noaa_tone_reset(&s);
	CHECK(feed(&s, 1050, 12000, 24000, 0) == 0);	// 3 s: not yet
	CHECK(feed(&s, 1050, 12000, 8000, 0) == 1);	// on: one alert
	CHECK(feed(&s, 1050, 12000, 80000, 0) == 0);	// the same tone, 10 s more: no more
	CHECK(feed(&s, 0, 0, 640, 0) == 0);		// a gap
	CHECK(feed(&s, 1050, 12000, 32000, 0) == 1);	// a new tone: a new alert
	// a real station's tone under noise (about 20 dB below it) still counts
	noaa_tone_reset(&s);
	CHECK(feed(&s, 1050, 8000, 40000, 800) == 1);
	// near frequencies, the 853 / 960 Hz EAS two-tone's own, silence and noise alone give nothing
	static const double rejected[] = { 0, 853, 900, 960, 1000, 1100, 1200, 1562.5, 2083.333 };
	for (unsigned i = 0; i < sizeof rejected / sizeof rejected[0]; ++i) {
		noaa_tone_reset(&s);
		CHECK(feed(&s, rejected[i], 12000, 80000, 0) == 0);
	}
	noaa_tone_reset(&s);
	CHECK(feed(&s, 0, 0, 80000, 3000) == 0);
	// too weak, and too short (2 s)
	noaa_tone_reset(&s);
	CHECK(feed(&s, 1050, 32, 80000, 0) == 0);
	noaa_tone_reset(&s);
	CHECK(feed(&s, 1050, 12000, 16000, 0) == 0);
	// broken up every 1.5 s by 0.1 s of silence (fading): never 3 s in a row, no alert
	noaa_tone_reset(&s);
	unsigned ev = 0;
	for (int k = 0; k < 8; k++) {
		ev += feed(&s, 1050, 12000, 12000, 0);
		ev += feed(&s, 0, 0, 800, 0);
	}
	CHECK(ev == 0);
	// a full-scale tone doesn't overflow into a false miss
	noaa_tone_reset(&s);
	CHECK(feed(&s, 1050, 32000, 40000, 0) == 1);
}

int main(void)
{
	test_channels();
	test_tone();
	if (failures) {
		printf("noaaToneTest: %d failure(s)\n", failures);
		return 1;
	}
	printf("noaaToneTest: all passed\n");
	return 0;
}
