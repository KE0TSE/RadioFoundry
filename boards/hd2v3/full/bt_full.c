// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The Bluetooth audio module (docs/spec/hardware-hd2v3.md 7.22): five pins, no commands. It pairs and connects by itself.
// Off until the stored setting is read. The radio task owns the pins and never waits for the module: each step is a
// deadline that hd2_bt_poll looks at. weather.c sends the sound to the headset while hd2_bt_headset() says so
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"
#include "audio_pcm.h"

#if CONFIG_BT_AUDIO	// the whole file

enum {
	PULSE_MS = 500,		// the module's key, after its supply comes on and for a search
	SETTLE_MS = 400,	// then its status isn't looked at: stock's 20 passes, up to 20 ms each
	SAMPLE_MS = 15,		// the status, at a poll every 20 ms or less
	SAMPLES = 5,		// readings in a row that make a change
	LINE_MS = 50,		// the accessory line after we drove it: not believed before
	LOOK_MS = 700		// the microphone's line on Diagnostics counts as shown this long after it was drawn
};

static volatile bool wanted, search;	// the user's, from the UI task
static volatile bool allowed = true;	// false from the power-off on
static volatile bool connected;
static bool on;
static enum { IDLE, PULSE, SETTLE } step;	// radio task, with the rest and on
static bool stopped;		// a power-off began, and this task has seen it
static uint32_t since, sampled;
static uint8_t differ;
static uint16_t pulses, links;

// The headset's microphone. 0x3A up only in a voice transmission that the radio's PTT began, or for the level on Diagnostics
static volatile uint8_t mic_set;	// HAL_BT_MIC_*, from the UI task
static uint8_t mic_as;			// as it was at the key-up
static bool talking;			// this transmission has it, or had it until something ended that
static enum { FREE, DRIVEN, BACK } line;	// the accessory pin
static bool line_was;
static uint32_t line_at;
static volatile bool looked;
static volatile uint32_t looked_at;

void hd2_bt_init(void)
{
	hrc_pin_out(HD2_BT_POWER, false);
	hrc_pin_out(HD2_BT_SPEAKER, false);
	hrc_pin_out(HD2_BT_MIC, false);
	hrc_pin_out(HD2_BT_KEY, false);
	hrc_pin_in(HD2_BT_STATUS);
}

// Not after a power-off that another task began in between
static void raise(uint8_t pin)
{
	uint32_t s = hrc_irq_save();
	if (allowed)
		hrc_pin_write(pin, true);
	hrc_irq_restore(s);
}

bool hd2_bt_headset(void) { return connected; }
void hd2_bt_open(void) { raise(HD2_BT_SPEAKER); }

static bool line_driven(void)
{
	return REG32(GPIOB_BASE + GPIO_DDR) >> (HD2_ACCESSORY_DETECT & 31) & 1;
}

// board_rf_safe does the same to the pins at every end of a transmission, from anywhere
void hd2_bt_mic_off(void)
{
	uint32_t s = hrc_irq_save();
	hrc_pin_write(HD2_BT_MIC, false);
	if (line_driven())
		hrc_pin_in(HD2_ACCESSORY_DETECT);
	hrc_irq_restore(s);
}

// Radio task. After an end from an interrupt the pin alone says that it isn't driven any more
bool hd2_bt_accessory(void)
{
	if (line == DRIVEN && !line_driven()) {
		line = BACK;
		line_at = hal_millis();
	}
	if (line == BACK && hal_millis() - line_at >= LINE_MS)
		line = FREE;
	return line == FREE ? hrc_pin_read(HD2_ACCESSORY_DETECT) : line_was;
}

void hd2_bt_talk(void)
{
	uint8_t as = mic_set;
	talking = false;
	if (as == HAL_BT_MIC_RADIO || !connected || !wanted)
		return;
	hd2_audio_poll();	// the sound off first
	line_was = hd2_bt_accessory();
	mic_as = as;
	uint32_t s = hrc_irq_save();
	if (allowed && hd2_tx_live()) {		// not after a cut: nothing would end it
		hrc_pin_write(HD2_BT_MIC, true);
		if (as == HAL_BT_MIC_LINE) {
			line = DRIVEN;
			hrc_pin_out(HD2_ACCESSORY_DETECT, false);
		}
		talking = true;
	}
	hrc_irq_restore(s);
}

// Once ended, the transmission goes on with the radio's own: a headset that comes back waits for the next one
static void mic_watch(void)
{
	bool may = connected && wanted && allowed;
	if (hd2_tx_live()) {
		if (talking && (!may || mic_set != mic_as)) {
			hd2_bt_mic_off();
			talking = false;
		}
		return;
	}
	talking = false;
	if (hal_millis() - looked_at >= LOOK_MS)
		looked = false;
	bool show = may && mic_set != HAL_BT_MIC_RADIO && looked && hd2_audio_idle();
	if (show != hrc_pin_read(HD2_BT_MIC)) {
		if (show)
			raise(HD2_BT_MIC);
		else
			hd2_bt_mic_off();
	}
}

static void pins_off(void)
{
	hd2_bt_mic_off();
	hrc_pin_write(HD2_BT_KEY, false);
	hrc_pin_write(HD2_BT_SPEAKER, false);
	hrc_pin_write(HD2_BT_POWER, false);
}

// The sound goes back to the radio's own output before the module's key or supply changes
static void let_go(void)
{
	hd2_bt_mic_off();
	talking = false;
	connected = false;
	differ = 0;
	hd2_audio_poll();
}

static void press(uint32_t now)
{
	raise(HD2_BT_KEY);
	pulses++;
	step = PULSE;
	since = now;
}

static uint8_t module(void)
{
	enum { LATER = 20 };
	uint32_t now = hal_millis();
	if (!allowed) {		// the sound isn't moved to an amplifier on the way out
		stopped = true;
		return LATER;
	}
	if (stopped) {		// the radio stayed on
		stopped = on = false;
		let_go();
	}
	bool want = wanted;
	if (want != on) {
		let_go();
		on = want;
		search = false;
		step = IDLE;
		if (!on) {
			pins_off();
			return LATER;
		}
		raise(HD2_BT_POWER);
		press(now);
	}
	if (!on)
		return LATER;
	if (step == PULSE) {
		uint32_t gone = now - since;
		if (gone < PULSE_MS)
			return PULSE_MS - gone < LATER ? (uint8_t)(PULSE_MS - gone) : LATER;
		hrc_pin_write(HD2_BT_KEY, false);
		search = false;		// asked again during the pulse: this one was it
		step = SETTLE;
		since = now;
	}
	if (search) {
		search = false;
		let_go();
		press(now);
		return LATER;
	}
	if (step == SETTLE) {
		if (now - since < SETTLE_MS)
			return LATER;
		step = IDLE;
		sampled = now - SAMPLE_MS;
	}
	if (now - sampled >= SAMPLE_MS) {
		sampled = now;
		bool up = hrc_pin_read(HD2_BT_STATUS);
		differ = up != connected ? differ + 1 : 0;
		if (differ >= SAMPLES) {
			differ = 0;
			connected = up;		// the sound follows at the audio poll after this one
			links += up;
		}
	}
	return LATER;
}

uint8_t hd2_bt_poll(void)
{
	uint8_t next = module();
	mic_watch();
	return next;
}

// Before the power hold goes, and with true if the radio stayed on after all: then it starts as at power-on
void hd2_bt_allow(bool yes)
{
	uint32_t s = hrc_irq_save();
	allowed = yes;
	if (!yes)
		pins_off();
	hrc_irq_restore(s);
}

static void enable(bool yes)
{
	wanted = yes;
}

static bool pair(void)
{
	if (!wanted)
		return false;
	search = true;
	return true;
}

static void mic(hal_bt_mic_t which)
{
	mic_set = (uint8_t)which;
}

static hal_bt_state_t state(void)
{
	return !wanted ? HAL_BT_OFF : connected ? HAL_BT_CONNECTED : HAL_BT_WAITING;
}

const hal_bt_audio_t hd2_bt = { .enable = enable, .pair = pair, .state = state, .mic = mic };

// pin: the status as it reads now, also while it isn't looked at. out: the sound goes to the module
void hd2_bt_line(sbuf_t *b)
{
	static const char *const names[] = { "bt off", "bt wait", "bt conn" };
	sb_str(b, names[state()]);
	hd2_number(b, " pin", hrc_pin_read(HD2_BT_STATUS));
	hd2_number(b, " out", hrc_pin_read(HD2_BT_SPEAKER));
	hd2_number(b, " key", pulses);
	hd2_number(b, " up", links);
}

// The codec's input as the voice codec gets it, 0 to 100, and the last 10 ms' peak. 3A, 30: the pins now
void hd2_bt_mic_line(sbuf_t *b)
{
	looked_at = hal_millis();
	looked = true;
	if (hd2_tx_live()) {
		sb_str(b, "mic -");	// the meter stays out of a transmission
	} else {
		uint8_t level;
		uint16_t peak;
		uint32_t halves;
		bool running;
		hd2_number(b, "mic ", hrc_audio_pcm_mic_level());
		hrc_audio_pcm_mic_stats(&level, &peak, &halves, &running);
		hd2_number(b, " pk ", peak);
	}
	hd2_number(b, " 3A=", hrc_pin_read(HD2_BT_MIC));
	hd2_number(b, " 30=", hrc_pin_read(HD2_ACCESSORY_DETECT));
}
#endif
