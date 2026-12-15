// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR DV on a channel (docs/spec/dstar.md 5): the air format (dstar.h) on an air interface session
// (core/air/air_session.h). The radio core begins it on a D-STAR channel and ends it on leaving; in between it receives
// calls, hands their voice frames to the voice path and transmits when the radio core says so. No RTOS call: the radio
// core's task and the provider's task use it as air_session.h describes.
#ifndef RFOUNDRY_DSTAR_ENGINE_H
#define RFOUNDRY_DSTAR_ENGINE_H

#include "dstar.h"
#include "../air/air_session.h"

// A call heard: its header (from the air, or late from the slow data) and what the slow data brought
typedef struct {
	dstar_header_t header;
	bool header_ok;		// header holds a header with a good check
	bool late;		// joined without the opening header (from a data sync)
	uint16_t header_errs;	// channel bits the header's decoder corrected (the opening one)
	char message[DSTAR_MESSAGE_LEN + 1];
	uint8_t message_blocks;	// bit k: message block k came
	uint8_t gps_lines;	// GPS lines (D-PRS or NMEA) that came whole; the last is the engine's sd.gps
	uint32_t frames;	// voice frames received in the call
} dstar_call_t;

typedef struct {
	// Receive, from the provider's task. start: a call began (header or late); update: its header or slow data
	// moved; voice: a 72-bit voice frame as on air (core/mbe/mbe2400.h's frame); end: it ended
	void (*rx_start)(const dstar_call_t *c, void *ctx);
	void (*rx_update)(const dstar_call_t *c, void *ctx);
	void (*rx_voice)(const uint8_t voice[DSTAR_VOICE_BYTES], void *ctx);
	void (*rx_end)(void *ctx);
	// Transmit, from the provider's task: the next voice frame, false when none is ready. NULL: silence
	bool (*tx_voice)(uint8_t voice[DSTAR_VOICE_BYTES], void *ctx);
} dstar_engine_hooks_t;

#define DSTAR_GPS_TX_MAX	80	// a D-PRS line sent
#define DSTAR_STOP_FRAMES	8	// voice frames sent after PTT is let go, at most (the encoder's queue: 160 ms)

typedef struct {
	dstar_header_t tx_header;	// what a transmission's header says (flags, RPT2, RPT1, UR, MY, suffix)
	char message[DSTAR_MESSAGE_LEN + 1];	// the text message sent ("" none)
	char gps[DSTAR_GPS_TX_MAX + 1];		// a D-PRS line sent ("" none), with its \r
	uint16_t preamble_bits;		// bit sync ahead of the frame sync (even, 64 or more)
	bool tx_inhibit;
} dstar_engine_cfg_t;

typedef struct {
	bool rx_active;			// a call is being received
	dstar_call_t rx;		// its fields; kept after it ends (the last call heard)
	uint8_t tx;			// air_tx_state_t
	uint32_t rx_calls, tx_calls;
	uint32_t tx_filler;		// silence frames sent because the encoder had none ready
	uint32_t headers, header_fails;	// opening headers decoded / failed their check
	uint32_t voice_frames, ends;	// frames handed on; end patterns seen
} dstar_engine_view_t;

// The opening sync's unit: the bit sync's last nine symbols, the frame sync, the header
#define DSTAR_OPEN_UNIT		(24 + DSTAR_HEADER_BITS)
#define DSTAR_TX_BUF_SYMS	(512 + DSTAR_FRAME_SYNC_BITS + DSTAR_HEADER_BITS)	// the longest piece sent at once

typedef struct {
	air_session_t session;
	dstar_engine_cfg_t cfg;
	dstar_engine_hooks_t hooks;
	void *ctx;
	// Receive (provider's task)
	dstar_call_t call;
	dstar_sd_rx_t sd;
	bool in_call;
	uint8_t pos;			// frames since the last data sync (0: the sync frame)
	// Transmit
	volatile bool tx_stop;		// the radio core let go: the end pattern after the frame on air
	uint8_t tx_after_stop;		// voice frames sent since (DSTAR_STOP_FRAMES at most)
	uint8_t tx_phase;		// opening, voice frames, end, done
	dstar_sd_tx_t sd_tx;
	uint16_t tx_n, tx_at;		// symbols in tx_syms, and sent of them
	uint8_t tx_syms[DSTAR_TX_BUF_SYMS / 4];
	// View
	volatile uint8_t seq;		// odd while the provider's task writes view
	dstar_engine_view_t view;
	// The framer's frame buffer
	uint8_t frame[(DSTAR_OPEN_UNIT + 3) / 4];
	int8_t soft[DSTAR_OPEN_UNIT];
} dstar_engine_t;

extern const air_mode_t dstar_air_mode;

// What the board's provider gives D-STAR: AIR_FIT_xxx, 0 = this board can't
uint32_t dstar_engine_fit(const hal_air_t *air);
bool dstar_engine_begin(dstar_engine_t *e, const hal_air_t *air, const dstar_engine_cfg_t *cfg,
			const dstar_engine_hooks_t *hooks, void *ctx);
void dstar_engine_end(dstar_engine_t *e);
void dstar_engine_retuned(dstar_engine_t *e);
// What a transmission sends (not while one runs)
void dstar_engine_set(dstar_engine_t *e, const dstar_engine_cfg_t *cfg);

// Transmit, as nxdn_engine.h: prepare queues the opening; hal_radio_t.tx(); go. stop: the end pattern follows the frame
// on air. AIR_TX_DONE: hal_radio_t.tx_off(), then clear
bool dstar_engine_tx_prepare(dstar_engine_t *e);
bool dstar_engine_tx_go(dstar_engine_t *e);
void dstar_engine_tx_stop(dstar_engine_t *e);
void dstar_engine_tx_abort(dstar_engine_t *e);
air_tx_state_t dstar_engine_tx_state(const dstar_engine_t *e);
void dstar_engine_tx_clear(dstar_engine_t *e);
bool dstar_engine_tx_failed(const dstar_engine_t *e);

void dstar_engine_view(const dstar_engine_t *e, dstar_engine_view_t *out);

// The voice bits of a received frame as bytes (bit i of the frame at bit i % 8 of byte i / 8); also the data field.
// Symbols are dibits (hal_air.h): + is a 1
void dstar_syms_to_bits(const uint8_t *syms, uint16_t first, uint16_t n, uint8_t *out);

#endif
