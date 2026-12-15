// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Microphone gain (mic_gain.h; docs/spec/radio-features.md 3.6)
#include "radio/mic_gain.h"
#include "dsp/miclimit.h"
#include "radio/voice_audio.h"
#if CONFIG_DMR
#include "dmr/ambe/ambeVoice.h"
#endif
#if CONFIG_P25 && CONFIG_IMBE
#include "p25/p25Voice.h"
#endif
#if CONFIG_DSTAR
#include "dstar/dstarVoice.h"
#endif

static volatile uint8_t mic_step = MIC_GAIN_UNITY;
static volatile uint8_t mic_sens = MIC_SENS_MEDIUM;	// RadioWorks: Mic sensitivity, added to the step's dB
// Each mode's own step (MIC_GAIN_MODE_UNSET: the radio's), and the mode whose step is in force
static volatile uint8_t mode_step[MIC_GAIN_MODES] = { MIC_GAIN_MODE_UNSET, MIC_GAIN_MODE_UNSET, MIC_GAIN_MODE_UNSET,
						     MIC_GAIN_MODE_UNSET };
static volatile uint8_t live_mode = MIC_GAIN_MODE_DMR;

static uint8_t step_of(uint8_t mode)
{
	uint8_t own = mode < MIC_GAIN_MODES ? mode_step[mode] : MIC_GAIN_MODE_UNSET;

	return own <= MIC_GAIN_STEPS ? own : mic_step;
}

// A radio_mode_t as a MIC_GAIN_MODE_*
static uint8_t index_of(uint8_t radio_mode)
{
	switch ((radio_mode_t)radio_mode) {
	case RADIO_MODE_FM:
		return MIC_GAIN_MODE_FM;
	case RADIO_MODE_NXDN:
		return MIC_GAIN_MODE_NXDN;
	case RADIO_MODE_P25:
	case RADIO_MODE_DSTAR:	// the other MBE voice encoded on the MCU: P25's step
		return MIC_GAIN_MODE_P25;
	default:
		return MIC_GAIN_MODE_DMR;
	}
}

// The step in force (the live mode's) to the board's gain and the encoders' PCM scaling
static void apply(void)
{
	uint8_t step = step_of(live_mode);
	bool hw = mic_gain_on_board();
	if (hw) {
		board.radio->mic_gain((int8_t)(mic_gain_offset_db(step) + mic_sens_db(mic_sens)));
	}
#if CONFIG_DMR
	ambeVoiceSetMicGainQ8(radio_mic_pcm_q8());
#endif
#if CONFIG_P25 && CONFIG_IMBE
	p25VoiceSetMicGainQ8(radio_mic_pcm_q8());
#endif
#if CONFIG_DSTAR
	dstarVoiceSetMicGainQ8(radio_mic_pcm_q8());
#endif
}

void radio_set_mic_gain(uint8_t step)
{
	if (step > MIC_GAIN_STEPS) {
		step = MIC_GAIN_STEPS;
	}
	mic_step = step;
	apply();
}

uint8_t radio_mic_gain(void)
{
	return mic_step;
}

void radio_set_mic_sens(uint8_t sens)
{
	mic_sens = sens <= MIC_SENS_HIGH ? sens : MIC_SENS_MEDIUM;
	apply();
}

uint8_t radio_mic_sens(void)
{
	return mic_sens;
}

void radio_set_mic_gain_for(uint8_t mode, uint8_t step)
{
	if (mode >= MIC_GAIN_MODES) {
		return;
	}
	mode_step[mode] = step <= MIC_GAIN_STEPS ? step : MIC_GAIN_MODE_UNSET;
	if (mode == live_mode) {
		apply();
	}
}

uint8_t radio_mic_gain_for(uint8_t mode)
{
	return step_of(mode);
}

void radio_mic_gain_use(uint8_t radio_mode)
{
	uint8_t mode = index_of(radio_mode);

	if (mode == live_mode) {
		return;
	}
	live_mode = mode;
	apply();
}

uint8_t radio_mic_gain_mode(void)
{
	return live_mode;
}

int radio_mic_pcm_db(void)
{
	// With the board's gain the step isn't in the samples: scaling them too would count it twice
	return mic_gain_board_pcm_db() +
	       (mic_gain_on_board() ? 0 : mic_gain_offset_db(step_of(live_mode)) + mic_sens_db(mic_sens));
}

uint16_t radio_mic_pcm_q8(void)
{
	return miclimit_db_q8(radio_mic_pcm_db());
}
