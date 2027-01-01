// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// W2WFP audio settings for the digital voice paths (voice_audio.h; docs/spec/w2wfp.md 36)
#include "radio/voice_audio.h"

#include <string.h>

uint16_t voice_gain_q8(int db)
{
	// 256 x 10^(dB / 20), -16..+16 dB in 2 dB steps
	static const uint16_t q8[17] = { 41, 51, 64, 81, 102, 128, 161, 203, 256, 322, 406, 511, 643, 810, 1020, 1284,
					 1617 };
	int i = (db + 16) / 2;
	return q8[i < 0 ? 0 : i > 16 ? 16 : i];
}

int16_t rx_sens_floor_dbm(uint8_t level)
{
	// Normal: the receiver's own limit. The others step a signal report's S-units up: about S2, S4 and S7
	static const int16_t floor_dbm[RX_SENS_LEVELS] = { INT16_MIN, -115, -107, -97 };
	return floor_dbm[level < RX_SENS_LEVELS ? level : 0];
}

#if CONFIG_MIC_METER
static volatile uint16_t mic_level;

void voice_audio_mic_note(const int16_t *pcm, int n)
{
	uint16_t peak = 0;
	for (int i = 0; i < n; i++) {
		int32_t a = pcm[i] < 0 ? -(int32_t)pcm[i] : pcm[i];
		if (a > peak) {
			peak = (uint16_t)(a > 32767 ? 32767 : a);
		}
	}
	uint16_t fall = (uint16_t)(mic_level - mic_level / 16u);
	mic_level = peak > fall ? peak : fall;
}

uint16_t voice_audio_mic_level(void)
{
	return mic_level;
}
#endif

#if CONFIG_W2_AUDIO
// Two shelving filters a style, low (400 Hz) then high (2 kHz), at 8 kHz: b0 b1 b2 a1 a2 in Q12 (a0 = 1), the RBJ
// cookbook's shelves with slope 1. A section with no gain is b = a, the identity: it is skipped
#define EQ_Q		12
static const int16_t eq_coef[VOICE_EQ_STYLES][2][5] = {
	{ { 4096, -6394, 2627, -6394, 2627 }, { 4096, 0, 703, 0, 703 } },		// Flat: +0 dB, +0 dB
	{ { 3894, -6258, 2619, -6184, 2491 }, { 5157, -694, 901, 552, 716 } },	// Clear voice: -4 dB, +4 dB
	{ { 4096, -6394, 2627, -6394, 2627 }, { 5786, -1166, 1034, 826, 732 } },	// Bright: +0 dB, +6 dB
	{ { 4420, -6551, 2612, -6671, 2816 }, { 4096, 0, 703, 0, 703 } },		// Bass boost: +6 dB, +0 dB
	{ { 4254, -6480, 2624, -6538, 2724 }, { 3446, 348, 598, -414, 710 } },	// Warm: +3 dB, -3 dB
	{ { 3699, -6100, 2597, -5951, 2348 }, { 4096, 0, 703, 0, 703 } },		// Low cut: -8 dB, +0 dB
};

typedef struct {
	int16_t x1, x2, y1, y2;
} eq_state_t;

typedef struct {
	volatile uint8_t style;
	uint8_t ran;		// the style the state belongs to: another starts from rest
	eq_state_t s[2];
} eq_path_t;

static eq_path_t eq_rx, eq_tx;
static volatile bool gate_open = true;

static inline int16_t sat16(int32_t v)
{
	return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

// Direct form I: each product fits 28 bits (|coefficient| < 2^13), the five of them 31
static void section(const int16_t c[5], eq_state_t *s, int16_t *pcm, int n)
{
	if (c[0] == (1 << EQ_Q) && c[1] == c[3] && c[2] == c[4]) {
		return;
	}
	int32_t x1 = s->x1, x2 = s->x2, y1 = s->y1, y2 = s->y2;
	for (int i = 0; i < n; i++) {
		int32_t x0 = pcm[i];
		int32_t acc = c[0] * x0 + c[1] * x1 + c[2] * x2 - c[3] * y1 - c[4] * y2;
		int32_t y0 = sat16((acc + (1 << (EQ_Q - 1))) >> EQ_Q);
		x2 = x1;
		x1 = x0;
		y2 = y1;
		y1 = y0;
		pcm[i] = (int16_t)y0;
	}
	s->x1 = (int16_t)x1;
	s->x2 = (int16_t)x2;
	s->y1 = (int16_t)y1;
	s->y2 = (int16_t)y2;
}

static void run(eq_path_t *p, int16_t *pcm, int n)
{
	uint8_t style = p->style;
	if (style != p->ran) {
		p->ran = style;
		memset(p->s, 0, sizeof p->s);
	}
	if (style == VOICE_EQ_FLAT || style >= VOICE_EQ_STYLES) {
		return;
	}
	section(eq_coef[style][0], &p->s[0], pcm, n);
	section(eq_coef[style][1], &p->s[1], pcm, n);
}

void voice_audio_eq(bool mic, uint8_t style)
{
	(mic ? &eq_tx : &eq_rx)->style = style < VOICE_EQ_STYLES ? style : VOICE_EQ_FLAT;
}

uint8_t voice_audio_eq_style(bool mic)
{
	return (mic ? &eq_tx : &eq_rx)->style;
}

void voice_audio_gate(bool open)
{
	gate_open = open;
}

bool voice_audio_gate_open(void)
{
	return gate_open;
}

void voice_audio_rx(int16_t *pcm, int n)
{
	if (!gate_open) {
		memset(pcm, 0, (size_t)n * sizeof pcm[0]);
		return;
	}
	run(&eq_rx, pcm, n);
}

void voice_audio_tx(int16_t *pcm, int n)
{
	run(&eq_tx, pcm, n);
}
#else
void voice_audio_eq(bool mic, uint8_t style) { (void)mic; (void)style; }
uint8_t voice_audio_eq_style(bool mic) { (void)mic; return VOICE_EQ_FLAT; }
void voice_audio_gate(bool open) { (void)open; }
bool voice_audio_gate_open(void) { return true; }
void voice_audio_rx(int16_t *pcm, int n) { (void)pcm; (void)n; }
void voice_audio_tx(int16_t *pcm, int n) { (void)pcm; (void)n; }
#endif
