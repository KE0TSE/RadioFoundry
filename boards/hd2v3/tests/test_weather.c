// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../weather.c"

const i2c_gpio_t hd2_rf_bus = {0};
static unsigned safe, transfers, nack, idles;
static bool enabled;
static uint16_t regs[128];

// Speaker pins as the board sees them, and the log of every change.
enum { SELECT = 1u << 2, SPEAKER = 1u << 10, ACCESSORY = 1u << 14, AMP_PINS = SPEAKER | ACCESSORY };
#define DETECT REG32(GPIOB_BASE + GPIO_EXT)
enum { NOTHING = 1u << 16 }; // accessory detect
static uint32_t pins_b, driven_b;
static char trace[256];
static unsigned traced;

static void note(char c)
{
	if (traced < sizeof trace - 1)
		trace[traced++] = c;
	trace[traced] = 0;
}

static void clear_trace(void)
{
	traced = 0;
	trace[0] = 0;
}

static bool amp_off(void)
{
	return (driven_b & AMP_PINS) == AMP_PINS && (pins_b & AMP_PINS) == AMP_PINS;
}

// Only the output the detect pin asks for.
static bool amp_on(void)
{
	return (driven_b & (AMP_PINS | SELECT)) == (AMP_PINS | SELECT) &&
	       (pins_b & (AMP_PINS | SELECT)) == (DETECT & NOTHING ? SELECT | ACCESSORY : SPEAKER);
}

static bool fm_path(void)
{
	return pins_b & (1u << 17);
}

static void set_b(uint8_t pin, bool high)
{
	uint32_t bit = 1u << (pin - 32);
	driven_b |= bit;
	pins_b = high ? pins_b | bit : pins_b & ~bit;
}

void board_rf_safe(void)
{
	safe++;
	note('!');
	enabled = false;
	set_b(0x2a, true);
	set_b(0x2e, true);
	set_b(0x31, false);
}

void hrc_pin_in(uint8_t pin)
{
	assert(pin == 0x30 && amp_off());
	driven_b &= ~(1u << 16);
}

// Letters: B A = built-in and accessory amplifier on, lowercase off, 1 0 = select, S s = source.
void hrc_pin_out(uint8_t pin, bool high)
{
	switch (pin) {
	case 0x24:
		assert(amp_off());
		enabled = high;
		return;
	case 0x33:
		assert(!high && !enabled && amp_off());
		return;
	case 0x31:
		assert(amp_off()); // Never switch the source while it can be heard.
		note(high ? 'S' : 's');
		break;
	case 0x34:
	case 0x35:
		assert(!high && amp_off());
		break;
	case 0x22:
		assert(amp_off());
		note(high ? '1' : '0');
		break;
	case 0x2a:
	case 0x2e:
		if (!high) {
			// Something to hear, nothing left to click, and only the selected output.
			assert(fm_path() && enabled && regs[48] == 0x7026 && amp_off());
			assert((driven_b & SELECT) && !(pins_b & SELECT) == (pin == 0x2e));
		}
		note((pin == 0x2a ? "Bb" : "Aa")[high]);
		break;
	default:
		assert(!"unexpected pin");
	}
	set_b(pin, high);
}

bool i2c_gpio_write(const i2c_gpio_t *bus, uint8_t addr, const uint8_t *p, size_t n)
{
	assert(bus == &hd2_rf_bus && addr == 0x71 && n == 3 && p[0] < 128);
	assert(p[0] != 0x30 || !(p[2] & 64));
	assert(amp_off()); // Every chip write, mute changes included.
	if (++transfers == nack)
		return false;
	uint16_t value = p[1] * 256 + p[2];
	if (p[0] == 0x30) {
		// The receiver never stops unmuted.
		if ((regs[48] & 0x20) && !(value & 0x20)) {
			assert(regs[48] & 0x80);
			idles++;
		}
		note(value == 0x70a6 ? 'M' : value == 0x7026 ? 'U' : 'r');
	} else if (regs[48] == 0x70a6) {
		assert(regs[127] == 0);
		note('v'); // audio value, receiver on and muted
	}
	regs[p[0]] = value;
	return true;
}

static void lock_test(void)
{
	for (int page = -1; page <= 1; ++page) {
		for (unsigned v = 0; v <= 65535; ++v) {
			fault = false;
			regs[48] = 0;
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
static uint8_t noise_now;

uint32_t hal_millis(void)
{
	return now;
}

void hal_delay_us(uint32_t us)
{
	assert(us == 10000 && !enabled && amp_off());
	now += 10;
}

bool hd2_setup_feed(void)
{
	assert(amp_off());
	return ++feeds != bad_feed;
}

// Linked from input_hd2v3.c on the target, tested in test_board.c.
uint16_t hd2_wrap_channel(uint16_t index, uint16_t count, int32_t clicks)
{
	return (index + (clicks % count) + count) % count;
}

bool i2c_gpio_write_read(const i2c_gpio_t *b, uint8_t addr, const uint8_t *p,
			 size_t wn, uint8_t *r, size_t rn)
{
	assert(b == &hd2_rf_bus && addr == 0x71 && wn == 1 && rn == 2 && *p < 128);
	if (++transfers == nack)
		return false;
	if (*p == 0x1b) {
		assert(enabled && now - sampled_at >= 100 && regs[127] == 0);
		r[0] = 200 + measurements++ % 50;
		r[1] = noise_now;
	} else {
		r[0] = regs[*p] >> 8;
		r[1] = regs[*p] & 255;
	}
	return true;
}

static hd2_startup_t s;

static void begin(unsigned fail_transfer, unsigned fail_feed)
{
	s = (hd2_startup_t){.active = true, .rf_id_read = true, .rf_id_ok = true};
	memset(regs, 0, sizeof regs);
	fault = enabled = false;
	feeds = measurements = transfers = safe = idles = 0;
	nack = fail_transfer;
	bad_feed = fail_feed;
	noise_now = 65;
	now = UINT32_MAX - 420;
	LINEOUT_CTRL = 1;
	pins_b = 0x320000; // Both amplifiers left on by whatever ran before.
	driven_b = 0;
	DETECT = NOTHING;
	hd2_weather_start(&s);
	assert(!transfers && !enabled && !safe && !driven_b);
	s.rf_id = 0x1846;
	clear_trace();
	hd2_weather_start(&s);
	assert(trace[0] == '!' && amp_off() && !fm_path() && !LINEOUT_CTRL);
	assert(!(driven_b & NOTHING) && (driven_b & (3u << 20)) == 3u << 20 && !(pins_b & (3u << 20)));
	assert(s.sound_on && !s.speaker_open && !s.squelch_open);
}

static void poll(uint32_t ms, uint8_t noise)
{
	now += ms;
	noise_now = noise;
	hd2_weather_poll(&s);
	if (!fault && s.listening) {
		assert(s.speaker_open ? amp_on() : amp_off());
		assert(s.speaker_open == fm_path() && s.speaker_open == !(regs[48] & 0x80));
		assert(s.speaker_open == (s.sound_on && s.squelch_open));
	} else {
		assert(amp_off() && !fm_path() && !s.speaker_open && !s.squelch_open);
	}
}

static void on_channel(unsigned k)
{
	assert(s.listening && enabled && s.channel == k && !s.rx_failed && !s.squelch_open);
	assert(chip.mode == AT1846S_MODE_FM && chip.bw == AT1846S_BW_25K);
	assert(regs[48] == 0x70a6); // receiving, muted
	assert(((uint32_t)regs[41] << 16 | regs[42]) == 2598400 + k * 400);
	// Spec 7.12, all six again on every tune.
	assert(regs[0x58] == 0x8005 && regs[0x44] == 0x0aaf && regs[0x41] == 0x431e);
	assert(regs[0x33] == 0x44a5 && regs[0x0a] == 0x4380 && regs[0x39] == 0x0b24);
	assert(!strcmp(trace + traced - 8, "UMvvvvvv"));
}

static void open_sound(void)
{
	poll(100, 35);
	poll(100, 35);
	assert(s.speaker_open);
}

// Everything the diagnostic does in one run. Stops early on an injected fault.
static bool scenario(unsigned fail_transfer, unsigned fail_feed)
{
	begin(fail_transfer, fail_feed);
	if (!fault) {
		assert(feeds == 37 && now == UINT32_MAX - 60);
		on_channel(3);
	}
	for (unsigned step = 0; step < 22 && !fault; ++step) {
		switch (step) {
		case 6: s.keys = 0x1000; break;			// sound off
		case 8: s.keys = 0; break;
		case 9: s.keys = 0x1000; break;			// and on
		case 11: s.inputs.encoder.detents += 1; break;	// while playing
		case 14: DETECT = 0; break;			// accessory plugged in
		case 15: s.inputs.encoder.detents -= 3; break;
		case 19: DETECT = NOTHING; break;		// and out
		}
		poll(100, step == 4 || step == 5 ? 60 : 35); // crosses the time wrap at once
	}
	return !fault;
}

static void fault_test(void)
{
	assert(scenario(0, 0) && s.speaker_open && s.channel == 1);
	unsigned count = transfers;
	assert(feeds == 37); // The poll path never feeds the watchdog.
	for (unsigned i = 1; i <= count + 37; i++) {
		bool bus = i <= count;
		assert(!scenario(bus ? i : 0, bus ? 0 : i - count));
		// No partial state: silent, latched, and quiet on the bus from then on.
		assert(fault && !enabled && !s.listening && s.rx_failed && safe >= 2);
		assert(amp_off() && !fm_path() && !s.speaker_open && !s.squelch_open);
		unsigned before = transfers;
		s.keys = 0;
		poll(100, 35);
		s.keys = 0x1000;
		s.inputs.encoder.detents++;
		poll(100, 35);
		hd2_weather_start(&s);
		hd2_weather_stop(&s, true);
		assert(transfers == before && (!bus || transfers == i));
		assert(amp_off() && !enabled);
	}
	printf("HD2 weather: %u transfer and 37 guard faults silence the speaker\n", count);
}

static void order_test(void)
{
	begin(0, 0);
	assert(strstr(trace, "!r") == trace && !strpbrk(trace, "BA10S"));
	on_channel(3);
	clear_trace();
	open_sound();
	assert(!strcmp(trace, "SU1B")); // source, unmute, select, amplifier
	clear_trace();
	poll(100, 60);
	assert(!traced);
	poll(100, 60);
	assert(!strcmp(trace, "baMs")); // amplifiers, mute, source
	open_sound();
	clear_trace();
	idles = 0;
	s.inputs.encoder.detents++;
	poll(1, 35);
	// Amplifier and mute before the driver's idle, then receive and mute again.
	assert(!strncmp(trace, "baMsr", 5) && !strpbrk(trace, "BA10S") && idles == 1);
	on_channel(4);
	// Retuning a muted channel needs no second mute.
	clear_trace();
	s.inputs.encoder.detents--;
	poll(1, 35);
	assert(!strncmp(trace, "basr", 4) && !strpbrk(trace, "BA10S"));
	on_channel(3);
}

static void detect_test(void)
{
	begin(0, 0);
	open_sound();
	for (unsigned i = 0; i < 4; ++i) {
		clear_trace();
		unsigned before = transfers;
		DETECT ^= NOTHING;
		poll(1, 35); // closed first, then the other output
		assert(!strcmp(trace, DETECT ? "baMsSU1B" : "baMsSU0A") && transfers == before + 2);
		clear_trace();
		poll(1, 35);
		assert(!traced && s.speaker_open);
	}
	// A change and a shut squelch in one poll only close.
	poll(100, 60);
	clear_trace();
	DETECT = 0;
	poll(100, 60);
	assert(!strcmp(trace, "baMs"));
	// A change while shut moves nothing. The next opening follows the pin.
	DETECT = NOTHING;
	poll(1, 60);
	DETECT = 0;
	poll(1, 60);
	assert(!strcmp(trace, "baMs"));
	clear_trace();
	open_sound();
	assert(!strcmp(trace, "SU0A"));
	// Along with a click: the tune closes it, the new channel opens the other.
	clear_trace();
	DETECT = NOTHING;
	s.inputs.encoder.detents++;
	poll(1, 35);
	assert(!strncmp(trace, "baMsr", 5) && !strpbrk(trace, "BA10S"));
	on_channel(4);
	clear_trace();
	open_sound();
	assert(!strcmp(trace, "SU1B"));
}

static void squelch_test(void)
{
	begin(0, 0);
	noise_now = 35;
	poll(99, 35);
	assert(!measurements && !s.valid); // nothing before 100 ms
	poll(1, 50);
	assert(measurements == 1 && s.valid == 8 && s.signal[3] == 200 && s.noise[3] == 50);
	poll(99, 35);
	assert(measurements == 1);
	poll(1, 50);
	assert(measurements == 2);
	for (unsigned i = 0; i < 5; ++i)
		poll(100, 50); // 50 never opens
	assert(!s.squelch_open);
	poll(100, 49);
	assert(!s.squelch_open && s.noise[3] == 49);
	poll(100, 50); // breaks the run
	poll(100, 49);
	assert(!s.squelch_open);
	poll(50, 49); // a poll without a sample doesn't count as one
	assert(!s.squelch_open);
	poll(50, 49);
	assert(s.squelch_open && s.speaker_open);
	for (unsigned i = 0; i < 5; ++i)
		poll(100, 55); // 55 never shuts
	assert(s.squelch_open);
	poll(100, 56);
	poll(100, 55);
	poll(100, 56);
	assert(s.squelch_open);
	poll(100, 56);
	assert(!s.squelch_open && !s.speaker_open);
	for (unsigned i = 0; i < 20; ++i) {
		poll(100, i & 1 ? 0 : 255); // alternating extremes never open it
		assert(!s.squelch_open);
	}
	// A long gap between polls gives one sample, not a burst.
	unsigned before = measurements;
	poll(5000, 65);
	poll(1, 65);
	assert(measurements == before + 1);
}

static void wrap_test(void)
{
	begin(0, 0);
	now = UINT32_MAX - 250; // Move the tune to just before the tick wrap.
	sampled_at = now;
	open_sound();
	assert(now == UINT32_MAX - 50);
	poll(99, 60);
	assert(measurements == 2 && now == 48);
	poll(1, 60);
	assert(measurements == 3 && s.speaker_open);
	poll(100, 60);
	assert(!s.speaker_open);
}

static void knob_test(void)
{
	begin(0, 0);
	const int turns[] = {1, 3, 1, -1, -7, 7, 6, -9, 700, -701, 2147483647, -2147483647};
	unsigned k = 3;
	for (unsigned i = 0; i < sizeof turns / sizeof turns[0]; ++i) {
		open_sound();
		s.inputs.encoder.detents = (int32_t)((uint32_t)s.inputs.encoder.detents + (uint32_t)turns[i]);
		int next = ((int)k + turns[i] % 7 + 7) % 7;
		unsigned before = transfers;
		poll(1, 35);
		if (next == (int)k) {
			assert(s.speaker_open && transfers == before); // a full circle keeps playing
			poll(100, 60);
			poll(100, 60);
		} else {
			k = next;
			on_channel(k);
			// The new channel needs two samples of its own.
			poll(99, 35);
			assert(!s.squelch_open);
			poll(1, 35);
			assert(!s.squelch_open);
		}
		poll(100, 60);
		poll(100, 60);
		assert(!s.speaker_open);
	}
	// The count itself may wrap.
	s.inputs.encoder.detents = INT32_MAX;
	poll(1, 60);
	k = s.channel;
	s.inputs.encoder.detents = INT32_MIN + 1;
	poll(1, 60);
	on_channel((k + 2) % 7);
	// Clicks before the start don't move the first channel.
	s = (hd2_startup_t){.active = true, .rf_id_read = true, .rf_id_ok = true, .rf_id = 0x1846};
	s.inputs.encoder.detents = 5;
	hd2_weather_start(&s);
	poll(1, 60);
	on_channel(3);
}

static void menu_test(void)
{
	begin(0, 0);
	s.keys = 0x1000; // held since power-on
	open_sound();
	assert(s.sound_on);
	s.keys = 0;
	poll(1, 35);
	clear_trace();
	s.keys = 0x1000;
	poll(1, 35);
	assert(!s.sound_on && s.squelch_open && !strcmp(trace, "baMs"));
	for (unsigned i = 0; i < 20; ++i)
		poll(100, 35);
	assert(!s.sound_on && amp_off() && s.noise[3] == 35); // still measuring
	s.keys = 0;
	poll(1, 35);
	assert(!s.sound_on);
	clear_trace();
	s.keys = 0x1000;
	poll(1, 35);
	assert(s.sound_on && amp_on() && !strcmp(trace, "SU1B"));
	// A second key joining and leaving is not another press.
	s.keys = 0x3000;
	poll(1, 35);
	s.keys = 0x1000;
	poll(1, 35);
	assert(s.sound_on);
	// Nor is MENU joining another key, or outlasting it.
	const uint16_t others[] = {0, 0x2000, 0x3000, 0x1000, 0, 0x8000, 1, 0};
	for (unsigned i = 0; i < sizeof others / sizeof others[0]; ++i) {
		s.keys = others[i];
		poll(1, 35);
		assert(s.sound_on);
	}
	// Knob turned with MENU held: one toggle, every click counts.
	s.keys = 0x1000;
	poll(1, 35);
	for (unsigned i = 0; i < 3; ++i) {
		s.inputs.encoder.detents++;
		poll(1, 35);
		assert(!s.sound_on && s.channel == (4 + i) % 7);
	}
	poll(100, 35);
	poll(100, 35);
	assert(s.squelch_open && !s.speaker_open); // sound stays off across channels
	// Press and click seen by the same poll.
	s.keys = 0;
	poll(1, 35);
	s.keys = 0x1000;
	s.inputs.encoder.detents += 2;
	poll(1, 35);
	assert(s.sound_on);
	on_channel(1);
	open_sound();
}

static void stop_test(void)
{
	// v3.c calls this after board_rf_safe, with the amplifiers already off.
	for (unsigned mode = 0; mode < 4; ++mode) {
		begin(0, 0);
		open_sound();
		board_rf_safe();
		clear_trace();
		unsigned before = transfers;
		if (mode == 1)
			nack = transfers + 1;
		if (mode == 3) // Amplifier state found on must still go off first.
			set_b(0x2a, false);
		hd2_weather_stop(&s, mode != 2);
		assert(!s.listening && !s.squelch_open && amp_off() && !fm_path());
		assert(transfers == before + (mode != 2));
		assert(regs[48] == (mode == 1 || mode == 2 ? 0x7026 : 0x70a6));
		hd2_weather_stop(&s, true);
		poll(100, 35);
		assert(transfers == before + (mode != 2));
	}
}

int main(void)
{
	assert(mmap((void *)(uintptr_t)SYS_BASE, 4096, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) ==
	       (void *)(uintptr_t)SYS_BASE);
	assert(mmap((void *)(uintptr_t)GPIOB_BASE, 4096, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) ==
	       (void *)(uintptr_t)GPIOB_BASE);
	board_rf_safe();
	lock_test();
	order_test();
	detect_test();
	squelch_test();
	wrap_test();
	knob_test();
	menu_test();
	stop_test();
	fault_test();
	puts("HD2 TX lock, output order, accessory detect, squelch, knob and MENU checks passed");
}
