// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Spec 7.10-12. Single owner in the RAM diagnostic.
#include "receive.h"
#include "v3.h"
#include "board.h"
#include "pins.h"
#include "platform.h"
#include "hal_time.h"
#include "bus/i2c_gpio/i2c_gpio.h"

extern const i2c_gpio_t hd2_rf_bus;
static bool fault;

static bool fail_closed(void)
{
	fault = true;
	board_rf_safe();
	return false;
}

// Only register write path. No RX table needs this bit on either page.
// Never trust the page cache across a reset or a failed page select.
static bool locked_write(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	if (fault)
		return false;
	if (reg >= 0x80 || (reg == 0x30 && (value & 0x40)))
		return fail_closed();
	uint8_t packet[] = {reg, value >> 8, value & 255};
	return i2c_gpio_write(&hd2_rf_bus, 0x71, packet, sizeof packet) || fail_closed();
}

static bool read_reg(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t bytes[2];
	if (fault)
		return false;
	if (!i2c_gpio_write_read(&hd2_rf_bus, 0x71, &reg, 1, bytes, 2))
		return fail_closed();
	*value = (bytes[0] << 8) | bytes[1];
	return true;
}

static void delay_ms(uint32_t ms)
{
	while (ms && !fault) {
		uint32_t step = ms > 10 ? 10 : ms;
		hal_delay_us(step * 1000);
		ms -= step;
		if (!hd2_setup_feed())
			fail_closed();
	}
}

static void enable(bool on)
{
	hrc_pin_out(HD2_RX_EN, on && !fault);
}

static void band(bool uhf)
{
	hrc_pin_out(HD2_UHF, uhf);
}

static const at1846s_bus_t bus = {
	.write = locked_write, .read = read_reg, .delay_ms = delay_ms
};
static at1846s_t chip = {.bus = &bus};
static const hd2_receiver_t rx = {.chip = &chip, .enable = enable, .band = band};

#define LINEOUT_CTRL REG32(SYS_BASE + 0x088u) // Codec line out, spec 7.12
enum {
	CTRL = 0x30,
	MUTED = 0x80,
	CHANNELS = 7,
	FIRST_CHANNEL = 3, // 162.475 MHz, the station received in spec 7.11
	SAMPLE_MS = 100,
	NOISE_OPEN = 50, // Open below, shut above NOISE_SHUT. Between them nothing changes.
	NOISE_SHUT = 55,
	KEY_MENU = 0x1000
};

static uint32_t sampled_at;	// or tuned at, before the first sample
static int32_t clicks_taken;
static uint8_t agree;		// samples in a row asking for a squelch change
static bool menu_down;
static bool built_in;		// the output last opened

static void amplifiers_off(void)
{
	hrc_pin_out(HD2_SPEAKER_AMP, true);
	hrc_pin_out(HD2_ACCESSORY_AMP, true);
}

// Both amplifiers are off here, so the select can't click.
static void open_output(void)
{
	hrc_pin_out(HD2_OUTPUT_SELECT, built_in);
	hrc_pin_out(built_in ? HD2_SPEAKER_AMP : HD2_ACCESSORY_AMP, false);
}

// Only while receiving: the value also carries the receive state.
static bool mute(bool on)
{
	uint16_t receive = at1846s_state_value(AT1846S_BW_25K, AT1846S_STATE_RX);
	return at1846s_write(&chip, 0, CTRL, receive | (on ? MUTED : 0));
}

// Stock's values, spec 7.12. The shared FM table's are much louder. Forced, so every tune
// writes them whatever the driver's cache holds.
static bool audio_values(void)
{
	static const uint16_t values[][2] = {
		{0x58, 0x8005}, {0x44, 0x0AAF}, {0x41, 0x431E},
		{0x33, 0x44A5}, {0x0A, 0x4380}, {0x39, 0x0B24}
	};
	for (unsigned i = 0; i < sizeof values / sizeof values[0]; ++i)
		if (!at1846s_write_force(&chip, 0, values[i][0], values[i][1]))
			return false;
	return true;
}

static void stop_fault(hd2_startup_t *s)
{
	fail_closed();
	s->listening = s->squelch_open = s->speaker_open = false;
	s->rx_failed = true;
}

// Amplifiers first, so neither the mute nor the source switch can click.
static bool silence(hd2_startup_t *s)
{
	amplifiers_off();
	s->speaker_open = false;
	bool ok = mute(true);
	hrc_pin_out(HD2_FM_AUDIO, false);
	return ok;
}

static void set_audio(hd2_startup_t *s, bool on)
{
	bool none = hrc_pin_read(HD2_ACCESSORY_DETECT);
	if (s->speaker_open && (!on || none != built_in) && !silence(s)) {
		stop_fault(s);
		return;
	}
	if (!on || s->speaker_open)
		return;
	built_in = none;
	hrc_pin_out(HD2_FM_AUDIO, true);
	if (!mute(false)) {
		stop_fault(s);
		return;
	}
	open_output();
	s->speaker_open = true;
}

static void tune(hd2_startup_t *s, unsigned i)
{
	// The shared driver's state writes clear the mute bit. The amplifiers stay off
	// throughout, and the chip is muted again until the squelch opens.
	if ((s->listening && !silence(s)) ||
	    !hd2_receive(&rx, 162400000u + i * 25000u, AT1846S_MODE_FM, AT1846S_BW_25K) ||
	    !mute(true) || !audio_values()) {
		stop_fault(s);
		return;
	}
	sampled_at = hal_millis();
	agree = 0;
	s->squelch_open = false;
	s->channel = i;
	s->listening = true;
}

void hd2_weather_start(hd2_startup_t *s)
{
	if (!s->active || s->listening || !s->rf_id_read || !s->rf_id_ok || s->rf_id != 0x1846)
		return;
	board_rf_safe();
	hrc_pin_in(HD2_ACCESSORY_DETECT);
	hrc_pin_out(HD2_FM_RADIO, false);
	hrc_pin_out(HD2_AUDIO_IDLE, false);
	LINEOUT_CTRL = 0;
	s->sound_on = true;
	clicks_taken = s->inputs.encoder.detents;
	menu_down = true; // A key held since power-on is not a press.
	if (fault || !hd2_setup_feed() || !at1846s_init(&chip) || fault || !at1846s_init_finish(&chip)) {
		stop_fault(s);
		return;
	}
	tune(s, FIRST_CHANNEL);
}

static void squelch(hd2_startup_t *s, uint8_t noise)
{
	bool change = s->squelch_open ? noise > NOISE_SHUT : noise < NOISE_OPEN;
	agree = change ? agree + 1 : 0;
	if (agree < 2)
		return;
	agree = 0;
	s->squelch_open = !s->squelch_open;
}

void hd2_weather_poll(hd2_startup_t *s)
{
	if (!s->active || !s->listening)
		return;
	// Follow the MENU position itself, so letting go of a second key is not a new press.
	bool menu = s->keys & KEY_MENU;
	if (menu && !menu_down && s->keys == KEY_MENU)
		s->sound_on = !s->sound_on;
	menu_down = menu;

	int32_t detents = s->inputs.encoder.detents;
	int32_t clicks = (int32_t)((uint32_t)detents - (uint32_t)clicks_taken);
	clicks_taken = detents;
	unsigned next = hd2_wrap_channel(s->channel, CHANNELS, clicks);
	if (next != s->channel) {
		tune(s, next);
		return;
	}
	uint32_t now = hal_millis();
	if (now - sampled_at >= SAMPLE_MS) {
		unsigned i = s->channel;
		if (!at1846s_read_signal(&chip, &s->signal[i], &s->noise[i])) {
			stop_fault(s);
			return;
		}
		sampled_at = now;
		s->valid |= 1u << i;
		squelch(s, s->noise[i]);
	}
	set_audio(s, s->sound_on && s->squelch_open);
}

void hd2_weather_stop(hd2_startup_t *s, bool bus_ok)
{
	if (!s->listening)
		return;
	s->listening = s->squelch_open = s->speaker_open = false;
	// board_rf_safe already did the pins. A latched bus fault refuses the write.
	if (bus_ok)
		silence(s);
}
