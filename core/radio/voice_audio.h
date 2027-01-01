// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// W2WFP audio settings for the digital voice paths (docs/spec/w2wfp.md 36): the EQ styles on the speaker and the
// microphone, the receive sensitivity gate, and the microphone level in dB (sensitivity plus fine gain). The voice
// paths (DMR and NXDN through core/dmr/ambe, P25 through core/p25) run each 20 ms block through voice_audio_rx and
// voice_audio_tx; FM audio stays in the radio's chip and isn't changed.
//
// Threading: the setters store a byte the audio callback reads at its next block; the run functions are the audio
// callback's only. One voice path runs at a time, so the filter state is shared.
#ifndef RADIO_VOICE_AUDIO_H
#define RADIO_VOICE_AUDIO_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

// EQ styles, one list for the speaker and the microphone (the codeplug's and the menu's values)
#define VOICE_EQ_FLAT		0u
#define VOICE_EQ_CLEAR		1u	// -4 dB lows, +4 dB highs: speech over noise
#define VOICE_EQ_BRIGHT		2u	// +6 dB highs
#define VOICE_EQ_BASS		3u	// +6 dB lows
#define VOICE_EQ_WARM		4u	// +3 dB lows, -3 dB highs
#define VOICE_EQ_LOW_CUT	5u	// -8 dB lows: hum and wind
#define VOICE_EQ_STYLES		6u

// Microphone sensitivity: the coarse level the fine Mic gain adds to (0 is Medium, so an older record reads it)
#define MIC_SENS_MEDIUM		0u
#define MIC_SENS_LOW		1u
#define MIC_SENS_HIGH		2u
#define MIC_SENS_DB		6	// Low -6 dB, High +6 dB

// Receive sensitivity: the weakest signal that opens the speaker (0 Normal, as an older record reads)
#define RX_SENS_NORMAL		0u
#define RX_SENS_MEDIUM		1u
#define RX_SENS_LOW		2u
#define RX_SENS_LOCAL		3u
#define RX_SENS_LEVELS		4u

// The sensitivity's dB offset
static inline int8_t mic_sens_db(uint8_t sens)
{
	return sens == MIC_SENS_LOW ? (int8_t)-MIC_SENS_DB : sens == MIC_SENS_HIGH ? (int8_t)MIC_SENS_DB : 0;
}

// The weakest signal level a receive sensitivity opens on, in dBm; INT16_MIN for Normal (no limit)
int16_t rx_sens_floor_dbm(uint8_t level);

// A gain in dB (-16..+16, 2 dB steps, clamped) as a factor times 256
uint16_t voice_gain_q8(int db);

void voice_audio_eq(bool mic, uint8_t style);
uint8_t voice_audio_eq_style(bool mic);
// The speaker gate: closed, a call's voice blocks play as silence (a signal under the receive sensitivity)
void voice_audio_gate(bool open);
bool voice_audio_gate_open(void);

// One block, in place: the speaker's (the gate, then the EQ) and the microphone's (the EQ)
void voice_audio_rx(int16_t *pcm, int n);
void voice_audio_tx(int16_t *pcm, int n);

// The transmit card's meter (CONFIG_MIC_METER): the peak of the voice as it is encoded, falling about 0.6 dB a block
#if CONFIG_MIC_METER
void voice_audio_mic_note(const int16_t *pcm, int n);
uint16_t voice_audio_mic_level(void);
#else
#define voice_audio_mic_note(pcm, n)	((void)(pcm))
#endif

#endif
