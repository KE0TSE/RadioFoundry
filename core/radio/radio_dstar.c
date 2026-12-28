// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR DV on a channel, the radio core's side (radio_dstar.h)
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "radio/radio_dstar.h"
#include "radio/radio_p25.h"
#include "radio/radio_bands.h"
#include "radio/voice_gain.h"
#include "dstar/dstar_codeplug.h"
#include "codeplug/codeplug_modes.h"

static radio_dstar_mem_t *mem;		// while running
static radio_dstar_stats_t stats;
// The engine's counters already counted (they restart with it)
static struct {
	uint32_t rx_calls, tx_calls, tx_filler, headers, header_fails, voice_frames, ends;
} base;
static air_session_stats_t air_base;

void radio_dstar_init(const hal_audio_t *audio)
{
	mem = NULL;
	dstarVoiceInit(audio);
	dstarVoiceSetSpkGainQ8(radio_voice_gain_q8());
}

uint32_t radio_dstar_fit(void)
{
	return board.air != NULL ? dstar_engine_fit(board.air) : 0;
}

bool radio_dstar_fits(void)
{
	return (radio_dstar_fit() & (AIR_FIT_RX | AIR_FIT_TX)) != 0;
}

bool radio_dstar_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_DSTAR || !radio_dstar_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_DSTAR;
	ch->bw = RADIO_BW_12K5;
	return true;
}

static void params(const channel_t *ch, uint16_t number, dstar_engine_cfg_t *c)
{
	memset(c, 0, sizeof(*c));
	dstar_header_for(number, ch, &c->tx_header);
	dstar_message_load(c->message);
	c->preamble_bits = 0;	// the engine's default
	// A radio sends MY: without a callsign it receives only (the header would name no one)
	c->tx_inhibit = !dstar_call_valid(c->tx_header.my);
}

static radio_dstar_mem_t *mem_get(void)
{
	size_t len = 0;
	void *m = radio_p25_idle_mem(&len);

	if (m == NULL || len < sizeof(radio_dstar_mem_t) || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
}

bool radio_dstar_begin(const channel_t *ch, uint16_t number)
{
	dstar_engine_cfg_t cfg;

	radio_dstar_end();
	stats.begins++;
	params(ch, number, &cfg);
	mem = mem_get();
	if (mem == NULL || board.air == NULL || dstar_engine_fit(board.air) == 0) {
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	dstarVoiceBegin(&mem->voice);	// before the engine: its first call may come at once
	if (!dstar_engine_begin(&mem->eng, board.air, &cfg, dstarVoiceHooks(), NULL)) {
		dstarVoiceEnd();
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	memset(&base, 0, sizeof(base));
	memset(&air_base, 0, sizeof(air_base));
	return true;
}

void radio_dstar_end(void)
{
	if (mem == NULL)
		return;
	dstar_engine_end(&mem->eng);	// the provider closed: no hook runs after this
	dstarVoiceEnd();
	mem = NULL;
}

bool radio_dstar_running(void)
{
	return mem != NULL;
}

void radio_dstar_retuned(void)
{
	if (mem != NULL)
		dstar_engine_retuned(&mem->eng);
}

void radio_dstar_apply(const channel_t *ch, uint16_t number)
{
	dstar_engine_cfg_t cfg;

	if (mem == NULL || dstar_engine_tx_state(&mem->eng) != AIR_TX_IDLE)
		return;
	params(ch, number, &cfg);
	dstar_engine_set(&mem->eng, &cfg);
}

static void count(const dstar_engine_view_t *ev)
{
	const air_session_stats_t *a = &mem->eng.session.stats;

#define MOVED(f)	do { stats.f += ev->f - base.f; base.f = ev->f; } while (0)
	MOVED(rx_calls);
	MOVED(tx_calls);
	MOVED(tx_filler);
	MOVED(headers);
	MOVED(header_fails);
	MOVED(voice_frames);
	MOVED(ends);
#undef MOVED
	stats.rx_chunks += a->rx_chunks - air_base.rx_chunks;
	stats.tx_underruns += a->tx_underruns - air_base.tx_underruns;
	stats.tx_syms += a->tx_syms - air_base.tx_syms;
	stats.tx_failed += a->tx_failed - air_base.tx_failed;
	air_base = *a;
}

static void field(const char *f, size_t len, char *out)
{
	dstar_call_get(f, len, out);
}

bool radio_dstar_poll(radio_dstar_view_t *v)
{
	dstar_engine_view_t ev;
	radio_dstar_view_t n;

	if (mem == NULL) {
		n = *v;		// the last call heard stays
		n.flags &= (uint8_t)~(RADIO_DSTAR_ON | RADIO_DSTAR_RX);
		n.tx = AIR_TX_IDLE;
	} else {
		dstarVoicePoll();
		dstar_engine_view(&mem->eng, &ev);
		count(&ev);
		n = *v;
		n.flags = RADIO_DSTAR_ON;
		n.tx = (uint8_t)ev.tx;
		if (ev.rx_calls != 0) {
			const dstar_call_t *c = &ev.rx;

			if (ev.rx_active)
				n.flags |= RADIO_DSTAR_RX;
			if (c->late)
				n.flags |= RADIO_DSTAR_LATE;
			if (c->header_ok) {
				n.flags |= RADIO_DSTAR_HEADER;
				if (c->header.flag[0] & DSTAR_FLAG1_REPEATER)
					n.flags |= RADIO_DSTAR_RPT;
				field(c->header.my, sizeof c->header.my, n.my);
				field(c->header.suffix, sizeof c->header.suffix, n.suffix);
				field(c->header.ur, sizeof c->header.ur, n.ur);
				field(c->header.rpt1, sizeof c->header.rpt1, n.rpt1);
			} else {
				n.my[0] = n.suffix[0] = n.ur[0] = n.rpt1[0] = '\0';
			}
			memcpy(n.message, c->message, sizeof n.message - 1);
			n.message[sizeof n.message - 1] = '\0';
			n.frames = c->frames > 0xFFFFu ? 0xFFFFu : (uint16_t)c->frames;
		}
	}
	n.fit = (uint16_t)radio_dstar_fit();
	bool changed = memcmp(&n, v, sizeof(n)) != 0;
	*v = n;
	return changed;
}

static bool dstar_no_tx(void)
{
	return mem != NULL && (mem->eng.session.fit & AIR_FIT_TX) == 0;
}

// The encoder runs from the opening on, so the first voice frames are ready when the engine asks
static bool dstar_tx_prepare(void)
{
	if (mem == NULL || !dstar_engine_tx_prepare(&mem->eng))
		return false;
	dstarVoiceTx(true);
	return true;
}

static bool dstar_tx_go(void)
{
	return mem != NULL && dstar_engine_tx_go(&mem->eng);
}

// The frames already encoded go out, then the end pattern (dstar_engine.c)
static void dstar_tx_stop(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		dstar_engine_tx_stop(&mem->eng);
	}
}

static void dstar_tx_abort(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		dstar_engine_tx_abort(&mem->eng);
	}
}

static uint8_t dstar_tx_state(void)
{
	return mem != NULL ? (uint8_t)dstar_engine_tx_state(&mem->eng) : (uint8_t)AIR_TX_IDLE;
}

static void dstar_tx_clear(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		dstar_engine_tx_clear(&mem->eng);
	}
}

static bool dstar_tx_failed(void)
{
	return mem != NULL && dstar_engine_tx_failed(&mem->eng);
}

const radio_air_ops_t radio_dstar_air = {
	radio_dstar_running, dstar_no_tx, dstar_tx_prepare, dstar_tx_go, dstar_tx_stop, dstar_tx_abort, dstar_tx_state,
	dstar_tx_clear, dstar_tx_failed,
};

void radio_dstar_stats(radio_dstar_stats_t *out)
{
	*out = stats;
}

void radio_dstar_reset_stats(void)
{
	memset(&stats, 0, sizeof(stats));
}

#endif	// CONFIG_DSTAR
