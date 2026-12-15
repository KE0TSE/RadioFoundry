// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The mic gain setting (core/radio/mic_gain.c, docs/spec/radio-features.md 3.6): a step 0..10 goes to the board's
// hal_radio_t.mic_gain as a dB offset with the PCM gain before the encoders left at unity, or, without the hook, to the
// PCM gain alone; a board's hal_radio_t.mic_pcm_db adds to the PCM gain at every step. DMR and P25 get the same
// PCM gain
#include <stdio.h>
#include "radio/mic_gain.h"
#include "dmr/ambe/ambeVoice.h"
#include "imbe/imbeVoice.h"
#include "dsp/miclimit.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static hal_radio_t radio;
const board_t board = { .radio = &radio };

static int hook_calls, ambe_calls, p25_calls;
static int8_t hook_db;
static uint16_t ambe_q8, p25_q8;

static void hook(int8_t db)
{
	hook_calls++;
	hook_db = db;
}

void ambeVoiceSetMicGainQ8(uint16_t q8)
{
	ambe_calls++;
	ambe_q8 = q8;
}

void imbeVoiceSetMicGainQ8(uint16_t q8)
{
	p25_calls++;
	p25_q8 = q8;
}

int main(void)
{
	CHECK(radio_mic_gain() == MIC_GAIN_UNITY);
	CHECK(mic_gain_offset_db(0) == -10 && mic_gain_offset_db(5) == 0 && mic_gain_offset_db(10) == 10);
	CHECK(mic_gain_offset_db(7) == 4 && mic_gain_offset_db(200) == 10);

	// No board hook: the step scales the PCM before the encoders (DMR's, pushed)
	CHECK(!mic_gain_on_board() && mic_gain_available());
	CHECK(radio_mic_pcm_db() == 0 && radio_mic_pcm_q8() == MICLIMIT_UNITY);
	radio_set_mic_gain(8);
	CHECK(ambe_q8 == miclimit_db_q8(6) && hook_calls == 0 && radio_mic_gain() == 8);
	CHECK(radio_mic_pcm_db() == 6 && radio_mic_pcm_q8() == ambe_q8);
	radio_set_mic_gain(0);
	CHECK(ambe_q8 == miclimit_db_q8(-10) && radio_mic_pcm_db() == -10);

	// A quiet board (12 dB, as one radio has): its gain at the middle step, the step around it
	radio.mic_pcm_db = 12;
	radio_set_mic_gain(MIC_GAIN_UNITY);
	CHECK(radio_mic_pcm_db() == 12 && ambe_q8 == miclimit_db_q8(12) && ambe_q8 > 1000);
	radio_set_mic_gain(MIC_GAIN_STEPS);
	CHECK(radio_mic_pcm_db() == 22 && ambe_q8 == miclimit_db_q8(22));
	radio_set_mic_gain(0);
	CHECK(radio_mic_pcm_db() == 2 && ambe_q8 == miclimit_db_q8(2));
	radio.mic_pcm_db = 0;

	// The board's gain: the offset to the board, the samples at unity (not the step twice)
	radio.mic_gain = hook;
	CHECK(mic_gain_on_board());
	radio_set_mic_gain(8);
	CHECK(hook_calls == 1 && hook_db == 6 && ambe_q8 == MICLIMIT_UNITY && radio_mic_pcm_db() == 0);
	radio_set_mic_gain(0);
	CHECK(hook_calls == 2 && hook_db == -10 && ambe_q8 == MICLIMIT_UNITY && radio_mic_gain() == 0);
	radio_set_mic_gain(42);		// clamped
	CHECK(hook_calls == 3 && hook_db == 10 && radio_mic_gain() == MIC_GAIN_STEPS);
	// The board's hook and a PCM gain together: the step in the board's path, only the board's dB on the PCM
	radio.mic_pcm_db = 4;
	radio_set_mic_gain(8);
	CHECK(hook_db == 6 && radio_mic_pcm_db() == 4 && ambe_q8 == miclimit_db_q8(4));
	CHECK(ambe_calls == 9);
	// P25 was given what DMR was at every call: a quiet board's mic_pcm_db reaches its encoder too
	CHECK(p25_calls == ambe_calls && p25_q8 == ambe_q8);
	radio.mic_gain = NULL;
	radio.mic_pcm_db = 12;
	radio_set_mic_gain(MIC_GAIN_UNITY);
	CHECK(p25_q8 == miclimit_db_q8(12) && p25_q8 == ambe_q8);
	radio.mic_pcm_db = 0;

	// A mode's own step: unset follows the radio's; the keyed mode's is put in force, once per change of mode
	radio_set_mic_gain(MIC_GAIN_UNITY);
	CHECK(radio_mic_gain_mode() == MIC_GAIN_MODE_DMR);
	CHECK(radio_mic_gain_for(MIC_GAIN_MODE_P25) == MIC_GAIN_UNITY);
	radio_set_mic_gain_for(MIC_GAIN_MODE_P25, 10);		// not the live mode: nothing pushed yet
	int calls = ambe_calls;
	CHECK(ambe_calls == calls && radio_mic_gain_for(MIC_GAIN_MODE_P25) == 10 && radio_mic_pcm_db() == 0);
	radio_mic_gain_use(RADIO_MODE_P25);
	CHECK(radio_mic_gain_mode() == MIC_GAIN_MODE_P25 && p25_q8 == miclimit_db_q8(10) && radio_mic_pcm_db() == 10);
	calls = p25_calls;
	radio_mic_gain_use(RADIO_MODE_P25);			// the same mode again: no work
	CHECK(p25_calls == calls);
	radio_mic_gain_use(RADIO_MODE_FM);			// FM unset: the radio's step
	CHECK(radio_mic_gain_mode() == MIC_GAIN_MODE_FM && radio_mic_pcm_db() == 0);
	radio_set_mic_gain(7);					// the radio's step moves the unset modes
	CHECK(radio_mic_pcm_db() == 4 && radio_mic_gain_for(MIC_GAIN_MODE_NXDN) == 7);
	CHECK(radio_mic_gain_for(MIC_GAIN_MODE_P25) == 10);	// ... not one set
	radio_set_mic_gain_for(MIC_GAIN_MODE_FM, 2);		// the live mode: at once
	CHECK(radio_mic_pcm_db() == -6);
	radio_mic_gain_use(RADIO_MODE_NXDN);
	CHECK(radio_mic_gain_mode() == MIC_GAIN_MODE_NXDN && radio_mic_pcm_db() == 4);
	radio_set_mic_gain_for(MIC_GAIN_MODE_P25, MIC_GAIN_MODE_UNSET);	// unset again: the radio's
	CHECK(radio_mic_gain_for(MIC_GAIN_MODE_P25) == 7);
	radio_set_mic_gain_for(9, 3);				// no such mode
	CHECK(radio_mic_gain_for(9) == 7);
	// With the board's hook, the keyed mode's step goes to the board
	radio.mic_gain = hook;
	radio_set_mic_gain_for(MIC_GAIN_MODE_DMR, 9);
	radio_mic_gain_use(RADIO_MODE_DMR);
	CHECK(hook_db == 8 && radio_mic_pcm_db() == 0);
	radio_mic_gain_use(RADIO_MODE_FM);
	CHECK(hook_db == -6);
	radio.mic_gain = NULL;

	if (failures) {
		printf("micGainTest: %d failures\n", failures);
		return 1;
	}
	printf("micGainTest: all passed\n");
	return 0;
}
