// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "startup.h"
#include <stddef.h>
#include "front_panel.h"

static bool selected, reset_high;
static unsigned sessions, count, changes, level, reset_count;
static uint8_t command;
static uint16_t window[4], pixels[HD2_WIDTH * HD2_HEIGHT];

static void begin(void)
{
	assert(!selected && reset_high);
	selected = true;
	sessions++;
}

static void end(void)
{
	assert(selected);
	selected = false;
}

static void cmd(uint8_t c)
{
	assert(selected);
	if (c == 0x2C)
		count = 0;
	command = c;
}

static void data(const uint8_t *d, uint32_t n)
{
	assert(selected);
	if (command == 0x2A || command == 0x2B) {
		unsigned i = command == 0x2A ? 0 : 2;
		assert(n == 4);
		window[i] = (d[0] << 8) | d[1];
		window[i + 1] = (d[2] << 8) | d[3];
	}
}

static void send(const uint16_t *src, uint32_t n, bool swap)
{
	assert(selected && command == 0x2C && !swap);
	assert(n <= HD2_WIDTH * HD2_HEIGHT - count);
	for (uint32_t i = 0; i < n; i++)
		pixels[count++] = src[i];
}

static void reset(bool high)
{
	assert(!selected);
	reset_high = high;
	reset_count++;
}

static void delay(uint32_t ms)
{
	assert(!selected && ms);
}

static void light(uint8_t percent)
{
	changes++;
	level = percent;
}

static void display_test(void)
{
	st7735_bus_t bus = {begin, end, cmd, data, send, reset, delay};
	st7735_t candidate = {.bus = &bus, .width = 160, .height = 128, .type = 0};
	const hal_display_t *d = &hd2_display;
	static uint8_t fb[10240];
	uint16_t pal[16] = {0, 0xF800, 0x07E0, 0x001F};
	assert(d->width == 160 && d->height == 128 && d->bpp == 4);
	d->init();
	d->flush_indexed(fb, pal, 0, 128);
	d->set_backlight(100);
	assert(!sessions && !changes && !reset_count);
	candidate.width = 128;
	assert(!hd2_bind_panel(&candidate, light));
	candidate.width = 160;
	assert(hd2_bind_panel(&candidate, light));
	d->init();
	d->init();
	assert(reset_count == 3 && count == 20480 && !selected && command == 0x20);
	unsigned initial = sessions;
	d->flush_indexed(NULL, pal, 0, 1);
	d->flush_indexed(fb, NULL, 0, 1);
	d->flush_indexed(fb, pal, 128, 129);
	d->flush_indexed(fb, pal, 20, 20);
	assert(sessions == initial);
	count = 0;
	fb[0] = 0x12;
	fb[10239] = 0x31;
	d->flush_indexed(fb, pal, 0, 128);
	assert(count == 20480 && pixels[0] == pal[1] && pixels[1] == pal[2]);
	assert(pixels[20478] == pal[3] && pixels[20479] == pal[1]);
	assert(window[0] == 0 && window[1] == 159 && window[2] == 0 && window[3] == 127);
	count = 0;
	d->flush_indexed(fb, pal, 127, 65535);
	assert(!selected && count == 160 && window[2] == 127 && window[3] == 127);
	assert(pixels[158] == pal[3] && pixels[159] == pal[1]);
	d->set_backlight(255);
	assert(level == 100 && changes == 1);
	bus.end = NULL;
	assert(!hd2_bind_panel(&candidate, light));
	d->init();
	d->set_backlight(0);
	d->flush_indexed(fb, pal, 0, 1);
	assert(changes == 1 && sessions == initial + 2 && reset_count == 3);
}

static void matrix_test(void)
{
	hd2_scan_t idle = {.mux = 0x1FE00, .levels = 0x7F80};
	hd2_scan_t rows[4];
	uint16_t keys;
	for (unsigned i = 0; i < 4; i++) {
		rows[i] = idle;
		rows[i].direction = 1u << (14 - i);
		rows[i].levels &= ~rows[i].direction;
	}
	for (unsigned k = 0; k < 16; k++) {
		unsigned i = 3 - k / 4;
		uint32_t bit = 1u << (7 + k % 4);
		rows[i].levels &= ~bit;
		assert(hd2_matrix(&idle, rows, &keys) && keys == (1u << k));
		idle.levels &= ~bit;
		assert(hd2_matrix(&idle, rows, &keys) && keys == 0);
		idle.levels |= bit;
		rows[i].levels |= bit;
	}
	rows[0].mux = 0;
	assert(!hd2_matrix(&idle, rows, &keys) && !keys);
	rows[0].mux = idle.mux;
	rows[0].direction |= 1u << 7;
	assert(!hd2_matrix(&idle, rows, &keys));
	rows[0] = rows[1];
	assert(!hd2_matrix(&idle, rows, &keys));
	rows[0].levels &= ~(1u << 14);
	assert(!hd2_matrix(&idle, rows, &keys));
}

static unsigned safe_calls;
void board_rf_safe(void)
{
	safe_calls++;
}

static void startup_light(uint8_t percent)
{
	assert(safe_calls && !selected);
	if (percent)
		assert(count == HD2_WIDTH * HD2_HEIGHT);
	level = percent;
}

static void preview(const char *file)
{
	FILE *f = fopen(file, "wb");
	assert(f);
	fprintf(f, "P6\n160 128\n255\n");
	for (unsigned i = 0; i < count; i++) {
		unsigned p = pixels[i];
		fputc((p >> 11) * 255 / 31, f);
		fputc(((p >> 5) & 63) * 255 / 63, f);
		fputc((p & 31) * 255 / 31, f);
	}
	assert(!fclose(f));
}

int main(int argc, char **argv)
{
	display_test();
	matrix_test();
	static hd2_startup_t state;
	st7735_bus_t bus = {begin, end, cmd, data, send, reset, delay};
	st7735_t panel = {.bus = &bus, .width = 160, .height = 128};
	assert(!hd2_start(&state, NULL, startup_light) && !state.active);
	count = 0;
	assert(hd2_start(&state, &panel, startup_light));
	assert(level == 35 && state.active && safe_calls == 2);
	assert(pixels[0] == 0x0863 && pixels[42*160+79] == 0xFC06);
	if (argc >= 2)
		preview(argv[1]);
	hd2_sample_t sample = {0};
	hd2_scan_t idle = {.mux = 0x1FE00, .levels = 0x7F80}, rows[4];
	for (unsigned i = 0; i < 4; i++) {
		rows[i] = idle;
		rows[i].direction = 1u << (11+i);
		rows[i].levels &= ~rows[i].direction;
	}
	count = 0;
	assert(hd2_observe(&state, &sample, &idle, rows));
	assert(!state.keys && count == 20480);
	// Same input, four distinct headers: pending, failure and two actual IDs.
	uint16_t header[16 * HD2_WIDTH];
	for (unsigned i = 0; i < 3; ++i) {
		memcpy(header, pixels, sizeof header);
		state.rf_id_read = true;
		state.rf_id_ok = i != 0;
		state.rf_id = i == 1 ? 0x1846 : 0xabcd;
		count = 0;
		assert(hd2_observe(&state, &sample, &idle, rows));
		assert(memcmp(header, pixels, sizeof header) != 0);
	}
	// Changes to channel, signal, noise and fault must each be visible.
	state.listening = true;
	for (unsigned i = 0; i < 5; ++i) {
		if (i == 1) state.channel = 6;
		if (i == 2) state.valid = 64;
		if (i == 3) state.signal[6] = 255;
		if (i == 4) state.noise[6] = 123;
		unsigned pos = HD2_WIDTH * (i < 2 ? 34 : 61);
		memcpy(header, pixels + pos, sizeof header);
		count = 0;
		assert(hd2_observe(&state, &sample, &idle, rows));
		assert(memcmp(header, pixels + pos, sizeof header));
	}
	// Sound and squelch each change their own half of one line and nothing else.
	state.channel = 3;
	state.valid = 8;
	state.signal[3] = 79;
	state.noise[3] = 34;
	state.battery_mv = 8330;
	static uint16_t base[HD2_WIDTH * HD2_HEIGHT];
	for (unsigned i = 0; i < 4; ++i) {
		state.sound_on = i & 1;
		state.squelch_open = i & 2;
		count = 0;
		assert(hd2_observe(&state, &sample, &idle, rows));
		if (!i)
			memcpy(base, pixels, sizeof base);
		unsigned left = 0, right = 0, outside = 0;
		for (unsigned p = 0; p < count; ++p) {
			if (pixels[p] == base[p])
				continue;
			unsigned x = p % HD2_WIDTH, y = p / HD2_WIDTH;
			if (y < 70 || y >= 82)
				outside++;
			else if (x < 80)
				left++;
			else
				right++;
		}
		assert(!outside && !left == !(i & 1) && !right == !(i & 2));
		if (argc == 3) {
			char name[256];
			assert(snprintf(name, sizeof name, "%s%u.ppm", argv[2], i) < (int)sizeof name);
			preview(name);
		}
	}
	state.listening = false;
	state.rx_failed = true;
	count = 0;
	assert(hd2_observe(&state, &sample, &idle, rows));
	assert(memcmp(header, pixels + 61 * HD2_WIDTH, sizeof header));
	state.rx_failed = false;
	const char *names[] = {"1", "2", "3", "*", "4", "5", "6", "0",
			       "7", "8", "9", "#", "MENU", "UP", "DOWN", "EXIT"};
	for (unsigned i = 0; i < 16; i++)
		assert(!strcmp(hd2_key_name(1u << i), names[i]));
	assert(!strcmp(hd2_key_name(0), "KEYS") && !strcmp(hd2_key_name(3), "MULT"));
	rows[0].levels &= ~(1u << 7);
	sample.levels_b = 1u << 6;
	count = 0;
	assert(hd2_observe(&state, &sample, &idle, rows));
	assert(state.keys == 1 && state.inputs.encoder.last_step == -1);
	rows[0].mux = 0;
	assert(!hd2_observe(&state, &sample, &idle, rows));
	assert(!level && !state.active && safe_calls == 3);
	static hd2_startup_t second;
	assert(hd2_start(&state, &panel, startup_light));
	assert(hd2_start(&second, &panel, startup_light));
	assert(!state.active && second.active);
	assert(!hd2_observe(&state, &sample, &idle, rows));
	assert(!second.active && !level);
	rows[0].mux = idle.mux;
	assert(hd2_start(&state, &panel, startup_light));
	sample.direction_b = 1u << 6;
	assert(!hd2_observe(&state, &sample, &idle, rows));
	assert(!level && !state.active);
	printf("HD2 startup workspace %zu bytes\n", sizeof state);
	return 0;
}
