// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR DV on a channel, the radio core's side (docs/spec/dstar.md 5): the engine (core/dstar/dstar_engine.h) and the
// voice path (core/dstar/dstarVoice.h) on memory lent by P25 while it is idle, what a transmission's header says (the
// channel's route, docs/spec/dstar.md 7), and a compact view for the radio view. radio_sm.c decides when D-STAR runs
// and keys the transmitter (radio_air.h); nothing here keys it.
#ifndef RADIO_DSTAR_H
#define RADIO_DSTAR_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "codeplug/codeplug.h"

// view flags
#define RADIO_DSTAR_ON		0x01u	// the engine runs on this channel
#define RADIO_DSTAR_RX		0x02u	// a call is being received (its voice plays: D-STAR has no squelch of its own)
#define RADIO_DSTAR_LATE	0x04u	// ... joined without its header (MY comes from the slow data)
#define RADIO_DSTAR_HEADER	0x08u	// the call heard (now or last) has a header: my, ur, rpt1 hold it
#define RADIO_DSTAR_RPT		0x10u	// ... sent through a repeater

// The radio view's part (radio_view_t.dstar): the call heard now, or the last one
typedef struct {
	uint8_t flags;		// RADIO_DSTAR_*
	uint8_t tx;		// air_tx_state_t of the engine
	uint16_t fit;		// what the board's provider gives D-STAR (AIR_FIT_*), 0: nothing
	char my[9];		// the caller, "" not known yet
	char suffix[5];
	char ur[9];
	char rpt1[9];
	char message[21];	// the text message heard, "" none (blocks not yet come are spaces)
	uint16_t frames;	// voice frames of the call (saturates)
} radio_dstar_view_t;

// Counters for the debug link
typedef struct {
	uint32_t begins, begin_fails;
	uint32_t rx_calls, tx_calls, tx_filler, headers, header_fails, voice_frames, ends;	// the engine's
	uint32_t rx_chunks, tx_underruns, tx_syms, tx_failed;				// the session's
} radio_dstar_stats_t;

#if CONFIG_DSTAR
#include "radio/radio_air.h"
#include "hal_audio.h"
#include "dstar/dstar_engine.h"
#include "dstar/dstarVoice.h"

// What runs while D-STAR is on, in P25's idle memory (radio_p25_idle_mem)
typedef struct {
	dstar_engine_t eng;
	dstar_voice_mem_t voice;
} radio_dstar_mem_t;

extern const radio_air_ops_t radio_dstar_air;

void radio_dstar_init(const hal_audio_t *audio);
// The board's provider receives or transmits D-STAR (any task): what the UI and the mode request offer D-STAR on
bool radio_dstar_fits(void);
uint32_t radio_dstar_fit(void);
// A channel read from the codeplug, as the radio runs it: a live D-STAR channel (kind 9) becomes RADIO_MODE_DSTAR
// where the board carries D-STAR and its frequency allows a digital mode. False: left as read (parked)
bool radio_dstar_take(channel_t *ch);

// Radio task. begin: the board tuned in its digital mode, its DMR stack stopped. number: the stored channel ch is
// (0: the VFO). False: no memory, no provider or no fit
bool radio_dstar_begin(const channel_t *ch, uint16_t number);
void radio_dstar_end(void);
bool radio_dstar_running(void);
void radio_dstar_retuned(void);
// The channel's route, the callsign or the message changed: the next transmission takes them (not while transmitting)
void radio_dstar_apply(const channel_t *ch, uint16_t number);
// Every tick: the view and the counters, and the voice stream started for a call. True when the view changed
bool radio_dstar_poll(radio_dstar_view_t *v);
void radio_dstar_stats(radio_dstar_stats_t *out);
void radio_dstar_reset_stats(void);
#endif

#endif
