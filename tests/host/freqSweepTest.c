// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The frequency search's sweep (core/radio/freq_sweep.c) on a receiver that hears a carrier through a 25 kHz filter
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "radio/freq_sweep.h"
#include "radio/freq_search.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct { uint32_t hz; double dbm; } sig[3];
static uint32_t at, now, tunes, ends;
static bool away, dead;
static bool tune(uint32_t hz)
{
	tunes++;
	if (dead || !((hz >= 136000000 && hz <= 174000000) || (hz >= 400000000 && hz <= 480000000)))
		return false;
	at = hz;
	away = true;
	return true;
}
static void end(void) { away = false; ends++; }
static int16_t level(void)
{
	double top = -122 + rand() % 5;
	for (unsigned i = 0; i < 3; i++) {
		double off = fabs((double)at - sig[i].hz) - 8000.0;	// flat to 8 kHz, then 3.5 dB a kHz to 80 dB down
		double l = sig[i].dbm - (off > 0 ? off * 3.5 / 1000.0 : 0);
		l = sig[i].dbm && l < sig[i].dbm - 80 ? sig[i].dbm - 80 : l;
		if (sig[i].hz && l > top)
			top = l;
	}
	return (int16_t)(top + rand() % 3 - 1);
}
static const freq_sweep_range_t ranges[] = { { 144000000, 148000000 }, { 420000000, 470000000 }, { 136000000, 143975000 },
	{ 148025000, 174000000 }, { 400000000, 419975000 }, { 470025000, 480000000 } };
static const freq_sweep_board_t b = { tune, level, end, ranges, 6, 5, 30 };

static int8_t count(uint32_t *hz, uint32_t *ms)
{
	uint32_t from = now;
	int8_t r;
	freq_sweep_start(&b, now);
	while ((r = freq_sweep_poll(hz)) == 0) {
		uint32_t was = tunes;
		uint8_t next = freq_sweep_step(now);
		CHECK(tunes - was <= 1);
		now += next;
	}
	CHECK(!away);
	*ms = now - from;
	return r;
}

int main(void)
{
	uint32_t hz = 0, ms;
	// Nothing on air: one pass of every range, none found, and the receiver goes home
	CHECK(count(&hz, &ms) == -1 && ends == 1 && tunes == 161 + 2001 + 320 + 1040 + 800 + 400);
	printf("a pass without a signal: %u points, %u ms\n", tunes, ms);
	CHECK(ms >= tunes * 5 && ms < tunes * 5 + 100);
	static const uint32_t on[] = { 146520000, 144390000, 446000000, 446006250, 462562500, 147995000, 420000000, 470000000,
				       155755000, 136012500, 173987500, 409750000, 479987500, 462550000, 151820000 };
	static const double dbm[] = { -10, -30, -49, -55, -75 };
	for (unsigned i = 0; i < sizeof on / sizeof on[0]; i++)
		for (unsigned k = 0; k < 5; k++) {
			freq_sweep_stop();
			sig[0].hz = on[i];
			sig[0].dbm = dbm[k];
			if (count(&hz, &ms) != 1)
				failures++, printf("%u dBm %.0f: none\n", on[i], dbm[k]);
			if (labs((long)hz - (long)on[i]) > 1250)
				failures++, printf("%u dBm %.0f: %u\n", on[i], dbm[k], hz);
			if (hz != on[i] && on[i] % 12500 == 0)
				CHECK(!"a 12.5 kHz channel is met exactly");
			if (k == 0 && i == 0)
				CHECK(ms < 1200);	// strong: the pass ends just after it
			// The second look is short, and the core takes the two as one
			uint32_t two = 0, t = tunes;
			now += 25;
			CHECK(count(&two, &ms) == 1 && two == hz && tunes == t + 1);
		}
	// Too weak, and gone at the second look
	freq_sweep_stop();
	sig[0].hz = 146520000;
	sig[0].dbm = -90;
	CHECK(count(&hz, &ms) == -1);
	sig[0].dbm = -30;
	CHECK(count(&hz, &ms) == 1);
	sig[0].hz = 446100000;
	CHECK(count(&hz, &ms) == 1 && hz == 446100000);
	// The stronger of two, and one in the first ranges before a stronger one far off
	freq_sweep_stop();
	sig[0].hz = 445000000;
	sig[0].dbm = -70;
	sig[1].hz = 447000000;
	sig[1].dbm = -55;
	CHECK(count(&hz, &ms) == 1 && hz == 447000000);
	freq_sweep_stop();
	sig[0].hz = 146520000;
	sig[0].dbm = -45;
	CHECK(count(&hz, &ms) == 1 && hz == 146520000);
	// Stopped, or without a receiver: home, and no result
	freq_sweep_start(&b, now);
	freq_sweep_step(now);
	CHECK(away && freq_sweep_running());
	freq_sweep_stop();
	CHECK(!away && !freq_sweep_running() && freq_sweep_step(now) == 0 && freq_sweep_poll(&hz) == -1);
	dead = true;
	CHECK(count(&hz, &ms) == -1);
	CHECK(freq_sweep_grid(146520400) == 146520000 && freq_sweep_grid(446006100) == 446006250 && freq_sweep_grid(462563900) == 462562500);
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
