// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <stdio.h>
#include "../weather.c"

const i2c_gpio_t hd2_rf_bus = {0};
static unsigned safe, transfers, nack;
static bool enabled;
static uint16_t regs[128];

void board_rf_safe(void)
{
	safe++;
	enabled = false;
}

void hrc_pin_out(uint8_t pin, bool high)
{
	assert(pin == 0x24 || (pin == 0x33 && !high && !enabled));
	if (pin == 0x24)
		enabled = high;
}

bool i2c_gpio_write(const i2c_gpio_t *bus, uint8_t addr, const uint8_t *p, size_t n)
{
	assert(bus == &hd2_rf_bus && addr == 0x71 && n == 3 && p[0] < 128);
	assert(p[0] != 0x30 || !(p[2] & 64));
	if (++transfers == nack)
		return false;
	regs[p[0]] = p[1] * 256 + p[2];
	return true;
}

static void lock_test(void)
{
	for (int page = -1; page <= 1; ++page) {
		for (unsigned v = 0; v <= 65535; ++v) {
			fault = false;
			if (page >= 0)
				assert(locked_write(NULL, 127, page));
			unsigned before = transfers;
			safe = 0;
			enabled = true;
			assert(locked_write(NULL, 0x30, v) == !(v & 64));
			if (v & 64) {
				assert(safe && !enabled && fault);
				assert(!locked_write(NULL, 127, 1) && transfers == before);
			} else {
				assert(transfers == before + 1 && regs[48] == v);
			}
		}
	}
	fault = false;
	assert(!locked_write(NULL, 0xb0, 64));
	for (int mode = AT1846S_STATE_FM_TX; mode <= AT1846S_STATE_DMR_TX; ++mode) {
		const at1846s_bus_t test_bus = {.write = locked_write};
		at1846s_t dev = {.bus = &test_bus};
		at1846s_cache_clear(&dev);
		fault = false;
		safe = 0;
		assert(!at1846s_set_state(&dev, mode) && fault && safe);
	}
}

static uint32_t now;
static unsigned feeds, bad_feed, measurements;

uint32_t hal_millis(void)
{
	return now;
}

void hal_delay_us(uint32_t us)
{
	assert(us == 10000 && !enabled);
	now += 10;
}

bool hd2_setup_feed(void)
{
	return ++feeds != bad_feed;
}

bool i2c_gpio_write_read(const i2c_gpio_t *b, uint8_t addr, const uint8_t *p,
			 size_t wn, uint8_t *r, size_t rn)
{
	assert(b == &hd2_rf_bus && addr == 0x71 && wn == 1 && rn == 2 && *p < 128);
	if (++transfers == nack)
		return false;
	if (*p == 0x1b) {
		assert(enabled && now - tuned_at == 100 && regs[127] == 0);
		r[0] = 200 + measurements;
		r[1] = 50 - measurements++;
	} else {
		r[0] = regs[*p] >> 8;
		r[1] = regs[*p] & 255;
	}
	return true;
}

static void sweep(unsigned fail_transfer, unsigned fail_feed)
{
	hd2_startup_t s = {.active = true, .rf_id_read = true, .rf_id_ok = true};
	fault = enabled = false;
	feeds = measurements = transfers = safe = 0;
	nack = fail_transfer;
	bad_feed = fail_feed;
	now = UINT32_MAX - 420;
	hd2_weather_start(&s);
	assert(!transfers && !enabled);
	s.rf_id = 0x1846;
	hd2_weather_start(&s);
	if (!fault)
		assert(feeds == 37 && now == UINT32_MAX - 60);
	for (unsigned i = 0; i < 8 && !fault; i++) {
		unsigned k = i % 7;
		assert(s.listening && enabled && s.channel == k && !s.rx_failed);
		assert(chip.mode == AT1846S_MODE_FM && chip.bw == AT1846S_BW_25K);
		assert((regs[48] & 0x60) == 0x20);
		assert(((uint32_t)regs[41] << 16 | regs[42]) == 2598400 + k * 400);
		now += 99;
		hd2_weather_poll(&s);
		assert(measurements == i);
		now++;
		hd2_weather_poll(&s);
		if (fault)
			break;
		assert(s.signal[k] == 200 + i && s.noise[k] == 50 - i);
		if (i == 6) {
			assert(s.valid == 127);
			for (unsigned j = 0; j < 7; j++)
				assert(s.signal[j] == 200 + j && s.noise[j] == 50 - j);
		}
		now += 900;
		hd2_weather_poll(&s);
	}
	if (nack || bad_feed) {
		assert(fault && !enabled && !s.listening && s.rx_failed && safe >= 2);
		unsigned count = transfers;
		hd2_weather_poll(&s);
		hd2_weather_start(&s);
		assert(transfers == count && (!nack || transfers == nack));
		if (bad_feed)
			assert(feeds == bad_feed);
	} else {
		assert(measurements == 8 && !fault && enabled);
		assert(hd2_receive_stop(&rx) && !enabled && !(regs[48] & 0x60));
	}
}

int main(void)
{
	lock_test();
	sweep(0, 0);
	unsigned count = transfers - 1; // Exclude the explicit fixture stop.
	for (unsigned i = 1; i <= count; i++)
		sweep(i, 0);
	for (unsigned i = 1; i <= 37; i++)
		sweep(0, i);
	printf("HD2 TX lock, NOAA wrap, %u transfer and 37 guard faults passed\n", count);
}
