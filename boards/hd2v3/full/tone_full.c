// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Beeps as 8 kHz samples through the modem's prompt FIFO and the codec (docs/spec/modem-hrc7000.md 8.4), and the choice
// between them and FM sound. The knob sets the loudness of both.
#include "hal_time.h"
#include "hd2_full.h"
#include "platform.h"
#include "prompt_fifo.h"
#include "rf_link.h"

enum {
	TICK_US = 2000,		// half a FIFO chunk
	HANG_MS = 60,		// the codec stays on this long after a tone: a pattern's gaps don't click
	AMP_PER_LEVEL = 160,	// as the shared beep engine's samples
	RAMP = 512		// amplitude change a sample: about 4 ms to full, no clicks
};

static hrc7000_t modem;
static volatile uint32_t step;	// phase a sample, 2^32 a cycle
static volatile int32_t target;
static uint32_t phase;		// interrupt only, with the three below
static int32_t amplitude;
static int16_t chunk[C7_PROMPT_CHUNK];
static bool pending;
static bool fm_wanted, codec_on;	// radio task
static uint32_t quiet_at;

// A parabola for the sine: near enough for a beep. x is a signed 16-bit phase.
static int32_t wave(int32_t x)
{
	return (x * (32768 - (x < 0 ? -x : x))) >> 13;	// peak 32768 at a quarter cycle
}

static void next_chunk(void)
{
	for (unsigned i = 0; i < C7_PROMPT_CHUNK; ++i) {
		int32_t d = target - amplitude;
		amplitude += d > RAMP ? RAMP : d < -RAMP ? -RAMP : d;
		chunk[i] = (int16_t)(((int64_t)wave((int16_t)(phase >> 16)) * amplitude) >> 15);
		phase += step;
	}
}

static void tick(void)
{
	hrc_timer_ack(TIMER_BOARD);
	for (unsigned n = 0; n < 2; ++n) {	// the FIFO holds two
		if (!pending)
			next_chunk();
		pending = !hrc_prompt_push(&modem, chunk);
		if (pending)
			return;
	}
}

void hd2_tone_init(void)
{
	hrc7000_attach(&modem, (volatile uint32_t *)HRC7000_REG_BASE, (volatile uint8_t *)HRC7000_BUF_BASE);
	hrc7000_power_on_init(&modem, 0x80, 0);	// registers only: DAC channel B stays as board_rf_safe left it
	hrc7000_fm_idle(&modem);
	hd2_sound_init();			// the line above left the codec's line out on
	hrc_irq_register(IRQ_TIMER5, tick);
}

static void codec(bool on)
{
	if (on == codec_on)
		return;
	codec_on = on;
	if (on) {
		amplitude = 0;
		pending = false;
		hrc7000_audio_bits(&modem, C7_AUDIO_RING_PLAY, 0);
		hrc_irq_enable(IRQ_TIMER5, true);
		hrc_timer_periodic(TIMER_BOARD, TICK_US);
		hd2_sound(HD2_SOUND_CODEC);
		return;
	}
	hd2_sound(fm_wanted ? HD2_SOUND_FM : HD2_SOUND_OFF);
	hrc_timer_stop(TIMER_BOARD);
	hrc_irq_enable(IRQ_TIMER5, false);
	hrc7000_audio_bits(&modem, 0, C7_AUDIO_RING_PLAY);
}

void hd2_tone(uint16_t hz, uint8_t level)
{
	if (hz != 0) {
		step = (uint32_t)(((uint64_t)hz << 32) / 8000u);
		target = (level > 100 ? 100 : level) * AMP_PER_LEVEL;
		codec(true);
	} else {
		target = 0;
	}
	quiet_at = hal_millis();
}

void hd2_audio(bool on)
{
	fm_wanted = on;
	hd2_audio_poll();
}

void hd2_audio_poll(void)
{
	if (codec_on && target == 0 && hal_millis() - quiet_at >= HANG_MS)
		codec(false);
	hd2_sound(codec_on ? HD2_SOUND_CODEC : fm_wanted ? HD2_SOUND_FM : HD2_SOUND_OFF);
}
