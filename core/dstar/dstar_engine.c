// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR DV on a channel (dstar_engine.h, docs/spec/dstar.md 5)
#include "dstar_engine.h"

#include <string.h>

#include "../air/air_syms.h"
#include "../../hal/hal_radio.h"

// 2-level dibits (hal_air.h): a 1 goes on air as +, a 0 as -
#define SYM_ONE		1u
#define SYM_ZERO	3u

enum { SYNC_DATA, SYNC_OPEN };
enum { TX_OPENING, TX_FRAMES, TX_END, TX_DONE };

// The patterns as dibits, first on air in bits 7-6 of byte 0
#define D(b3, b2, b1, b0)	((uint8_t)((b3) << 6 | (b2) << 4 | (b1) << 2 | (b0)))
#define S(bit)			((bit) ? SYM_ONE : SYM_ZERO)

// Bit i of an LSB-first byte string as a symbol
#define BS(b, i)		S(((b)[(i) / 8] >> ((i) % 8)) & 1u)
#define Q(b, i)			D(BS(b, i), BS(b, i + 1), BS(b, i + 2), BS(b, i + 3))

static const uint8_t data_sync_bytes[3] = { 0x55, 0x2D, 0x16 };
// The bit sync's last nine (0 1 0 1 0 1 0 1 0) and the frame sync's fifteen (LSB first of 0x0537)
static const uint8_t open_bytes[3] = { 0xAA, 0x6E, 0x0A };

const air_mode_t dstar_air_mode;	// defined below with its hooks

// --- Receive (provider's task) ---

static void view_begin(dstar_engine_t *e) { e->seq++; }
static void view_end(dstar_engine_t *e) { e->seq++; }

void dstar_syms_to_bits(const uint8_t *syms, uint16_t first, uint16_t n, uint8_t *out)
{
	memset(out, 0, (n + 7u) / 8u);
	for (uint16_t i = 0; i < n; i++)
		if ((air_sym_get(syms, (uint16_t)(first + i)) & 2u) == 0)
			out[i >> 3] |= (uint8_t)(1u << (i & 7));
}

static void publish(dstar_engine_t *e, bool start)
{
	view_begin(e);
	e->view.rx = e->call;
	e->view.rx_active = e->in_call;
	if (start)
		e->view.rx_calls++;
	view_end(e);
}

static void call_start(dstar_engine_t *e, const dstar_header_t *h, bool ok, uint16_t errs, bool late)
{
	if (e->in_call && e->hooks.rx_end)
		e->hooks.rx_end(e->ctx);	// a new opening inside a call: the old one is over
	memset(&e->call, 0, sizeof e->call);
	if (h != NULL)
		e->call.header = *h;
	e->call.header_ok = ok;
	e->call.header_errs = errs;
	e->call.late = late;
	dstar_sd_rx_init(&e->sd);
	memcpy(e->call.message, e->sd.message, sizeof e->call.message);
	e->in_call = true;
	publish(e, true);
	if (e->hooks.rx_start)
		e->hooks.rx_start(&e->call, e->ctx);
}

static void call_end(dstar_engine_t *e)
{
	if (!e->in_call)
		return;
	e->in_call = false;
	publish(e, false);
	if (e->hooks.rx_end)
		e->hooks.rx_end(e->ctx);
}

// What the slow data brought into the call's fields
static void slow_data(dstar_engine_t *e, const uint8_t data[DSTAR_DATA_BYTES], bool sync)
{
	if (!dstar_sd_rx_frame(&e->sd, data, sync))
		return;
	dstar_call_t *c = &e->call;
	memcpy(c->message, e->sd.message, sizeof c->message);
	c->message_blocks = e->sd.message_blocks;
	if (e->sd.gps_lines != c->gps_lines) {
		c->gps_lines = e->sd.gps_lines;
	}
	if (e->sd.header_ok && !c->header_ok) {
		c->header = e->sd.header;	// a late entry learns who is talking
		c->header_ok = true;
	}
	publish(e, false);
	if (e->hooks.rx_update)
		e->hooks.rx_update(c, e->ctx);
}

static uint8_t bits_differ(const uint8_t *a, const uint8_t *b, unsigned n)
{
	uint8_t d = 0;

	for (unsigned i = 0; i < n; i++) {
		uint8_t x = (uint8_t)(a[i / 8] ^ b[i / 8]);
		d = (uint8_t)(d + ((x >> (i % 8)) & 1u));
	}
	return d;
}

static uint16_t on_head(const air_frame_t *f, void *ctx)
{
	(void)ctx;
	// At a lock the pattern that locked says what the unit is; a unit placed by counting is a voice frame
	if (!(f->flags & AIR_FRAME_NO_SYNC) && f->sync_id == SYNC_OPEN)
		return DSTAR_OPEN_UNIT;
	return DSTAR_FRAME_BITS;
}

static void on_frame(const air_frame_t *f, void *ctx)
{
	dstar_engine_t *e = ctx;

	if (f->nsyms == DSTAR_OPEN_UNIT && f->offset == 0 && !(f->flags & AIR_FRAME_NO_SYNC) && f->sync_id == SYNC_OPEN) {
		// The opening: the header behind the 24-symbol pattern
		int8_t soft[DSTAR_HEADER_BITS];
		for (uint16_t i = 0; i < DSTAR_HEADER_BITS; i++) {
			if (f->soft != NULL)
				soft[i] = f->soft[24 + i];
			else
				soft[i] = (air_sym_get(f->hard, (uint16_t)(24 + i)) & 2u) ? -64 : 64;
		}
		dstar_header_t h;
		uint16_t errs = 0;
		bool ok = dstar_header_decode(soft, &h, &errs);
		view_begin(e);
		if (ok)
			e->view.headers++;
		else
			e->view.header_fails++;
		view_end(e);
		call_start(e, ok ? &h : NULL, ok, errs, false);
		e->pos = DSTAR_SUPERFRAME - 1;	// the first voice frame is a sync frame
		return;
	}
	if (f->nsyms != DSTAR_FRAME_BITS || f->offset != 0)
		return;

	uint8_t bits[DSTAR_FRAME_BYTES];
	dstar_syms_to_bits(f->hard, 0, DSTAR_FRAME_BITS, bits);

	// The end pattern in place of a frame
	if (bits_differ(bits, dstar_end_pattern, DSTAR_END_BYTES * 8u) <= 3) {
		view_begin(e);
		e->view.ends++;
		view_end(e);
		call_end(e);
		return;
	}
	bool sync = !(f->flags & AIR_FRAME_NO_SYNC) && f->sync_id == SYNC_DATA;
	if (sync) {
		e->pos = 0;
		if (!e->in_call)
			call_start(e, NULL, false, 0, true);	// late entry
	} else {
		e->pos = (uint8_t)((e->pos + 1u) % DSTAR_SUPERFRAME);
	}
	if (!e->in_call)
		return;			// frames counted on after the end pattern: nothing on air
	e->call.frames++;
	view_begin(e);
	e->view.voice_frames++;
	view_end(e);
	if (e->hooks.rx_voice)
		e->hooks.rx_voice(bits, e->ctx);
	// The counted sync frame (the pattern missed) is still a sync for the slow data's count
	slow_data(e, bits + DSTAR_VOICE_BYTES, e->pos == 0);
}

static void on_lost(void *ctx)
{
	dstar_engine_t *e = ctx;

	dstar_sd_rx_lost(&e->sd);
	call_end(e);
}

// --- Transmit ---

static void put_bits(dstar_engine_t *e, const uint8_t *b, uint16_t from, uint16_t n)
{
	for (uint16_t i = 0; i < n; i++, e->tx_n++) {
		uint16_t k = (uint16_t)(from + i);
		air_sym_put(e->tx_syms, e->tx_n, S((b[k >> 3] >> (k & 7)) & 1u));
	}
}

// The next piece of the transmission into tx_syms; false when nothing more goes
static bool tx_piece(dstar_engine_t *e, bool *wait)
{
	e->tx_n = e->tx_at = 0;
	*wait = false;
	switch (e->tx_phase) {
	case TX_OPENING: {
		static uint8_t open[(DSTAR_TX_BUF_SYMS + 7) / 8];
		uint16_t n = dstar_opening(&e->cfg.tx_header, e->cfg.preamble_bits, open, sizeof open);
		put_bits(e, open, 0, n);
		e->tx_phase = TX_FRAMES;
		return n != 0;
	}
	case TX_FRAMES: {
		uint8_t voice[DSTAR_VOICE_BYTES];
		uint8_t data[DSTAR_DATA_BYTES];
		const hal_air_t *air = e->session.air;
		// The operator let go: the frames the encoder already made go out (DSTAR_STOP_FRAMES at most: a source that
		// never runs dry still ends), then the end pattern
		if (e->tx_stop && e->tx_after_stop >= DSTAR_STOP_FRAMES) {
			e->tx_phase = TX_END;
			return tx_piece(e, wait);
		}
		bool have = e->hooks.tx_voice && e->hooks.tx_voice(voice, e->ctx);
		if (e->tx_stop)
			e->tx_after_stop++;
		if (e->tx_stop && !have) {
			e->tx_phase = TX_END;
			return tx_piece(e, wait);
		}
		if (!have) {
			uint16_t lead = (uint16_t)(((uint32_t)air->tx_lead_ms * 4800u) / 1000u + air->tx_chunk_syms);
			if (e->hooks.tx_voice && (air_session_tx_state(&e->session) == AIR_TX_PRIMING ||
						  air_session_tx_queued(&e->session) >= lead)) {
				*wait = true;	// the encoder's frame may still come in time
				return false;
			}
			if (e->hooks.tx_voice)
				e->view.tx_filler++;
			memcpy(voice, dstar_voice_silence, DSTAR_VOICE_BYTES);
		}
		dstar_sd_tx_next(&e->sd_tx, data);
		put_bits(e, voice, 0, DSTAR_VOICE_BYTES * 8u);
		put_bits(e, data, 0, DSTAR_DATA_BYTES * 8u);
		return true;
	}
	case TX_END:
		put_bits(e, dstar_end_pattern, 0, DSTAR_END_BYTES * 8u);
		e->tx_phase = TX_DONE;
		return true;
	default:
		return false;
	}
}

static void tx_fill(void *ctx)
{
	dstar_engine_t *e = ctx;

	for (;;) {
		if (e->tx_at >= e->tx_n) {
			bool wait;
			if (!tx_piece(e, &wait)) {
				if (!wait)
					air_session_tx_finish(&e->session);
				return;
			}
		}
		uint16_t space = air_session_tx_space(&e->session), n = (uint16_t)(e->tx_n - e->tx_at);
		if (!space)
			return;
		if (n > space)
			n = space;
		if (!air_session_tx(&e->session, e->tx_syms, e->tx_at, n))
			return;
		e->tx_at = (uint16_t)(e->tx_at + n);
	}
}

static const air_session_ops_t ops = { tx_fill, NULL };

// --- The mode ---

const air_mode_t dstar_air_mode = {
	.name = "D-STAR",
	.profile = {
		.sym_rate = 4800,
		.levels = 2,
		.shape = AIR_SHAPE_GAUSS,
		.shape_param = 50,		// BT 0.5
		.dev_outer_hz = 1200,		// GMSK at h = 0.5: a quarter of the bit rate
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_12K5,		// the narrowest the radios have; D-STAR is 6.25 kHz
		.sync_every_syms = DSTAR_SUPERFRAME * DSTAR_FRAME_BITS,
		.idle = D(SYM_ONE, SYM_ZERO, SYM_ONE, SYM_ZERO),	// bit sync
		.nsyncs = 2,
		.sync = {
			// The data field's sync, every 21st frame: 72 symbols into its frame
			{ .id = SYNC_DATA, .nsyms = 24, .max_errs = 2, .frame_at = -72,
			  .syms = { Q(data_sync_bytes, 0), Q(data_sync_bytes, 4), Q(data_sync_bytes, 8),
				    Q(data_sync_bytes, 12), Q(data_sync_bytes, 16), Q(data_sync_bytes, 20) } },
			// The opening: the bit sync's tail and the frame sync, then the header
			{ .id = SYNC_OPEN, .nsyms = 24, .max_errs = 1, .flags = AIR_SYNC_START_ONLY, .frame_at = 0,
			  .syms = { Q(open_bytes, 0), Q(open_bytes, 4), Q(open_bytes, 8), Q(open_bytes, 12),
				    Q(open_bytes, 16), Q(open_bytes, 20) } },
		},
	},
	.frame_syms = DSTAR_FRAME_BITS,
	.head_syms = 1,
	.lost_frames = 2 * DSTAR_SUPERFRAME + 1,	// syncs come every 21 frames: two missed in a row
	.head = on_head,
	.rx_frame = on_frame,
	.rx_lost = on_lost,
};

uint32_t dstar_engine_fit(const hal_air_t *air)
{
	return air_session_fit(air, &dstar_air_mode);
}

bool dstar_engine_begin(dstar_engine_t *e, const hal_air_t *air, const dstar_engine_cfg_t *cfg,
			const dstar_engine_hooks_t *hooks, void *ctx)
{
	memset(e, 0, sizeof *e);
	e->cfg = *cfg;
	e->hooks = *hooks;
	e->ctx = ctx;
	dstar_sd_rx_init(&e->sd);
	return air_session_open(&e->session, air, &dstar_air_mode, e, e->frame, e->soft, DSTAR_OPEN_UNIT, &ops, e);
}

void dstar_engine_end(dstar_engine_t *e)
{
	air_session_close(&e->session);
}

void dstar_engine_retuned(dstar_engine_t *e)
{
	air_session_retuned(&e->session);
}

void dstar_engine_set(dstar_engine_t *e, const dstar_engine_cfg_t *cfg)
{
	if (air_session_tx_state(&e->session) == AIR_TX_IDLE)
		e->cfg = *cfg;
}

bool dstar_engine_tx_prepare(dstar_engine_t *e)
{
	if (e->cfg.tx_inhibit || !air_session_is_open(&e->session) || !(e->session.fit & AIR_FIT_TX))
		return false;
	if (air_session_tx_state(&e->session) == AIR_TX_IDLE) {
		dstar_sd_tx_cfg_t sd;
		memset(&sd, 0, sizeof sd);
		memcpy(sd.message, e->cfg.message, sizeof sd.message);
		sd.message[DSTAR_MESSAGE_LEN] = '\0';
		if (e->cfg.gps[0] != '\0') {
			sd.gps = e->cfg.gps;
			sd.gps_len = (uint16_t)strlen(e->cfg.gps);
		}
		if (e->cfg.preamble_bits < 64 || (e->cfg.preamble_bits & 1u))
			e->cfg.preamble_bits = 128;
		if (e->cfg.preamble_bits > 512)
			e->cfg.preamble_bits = 512;
		dstar_sd_tx_init(&e->sd_tx, &e->cfg.tx_header, &sd);
		e->tx_stop = false;
		e->tx_after_stop = 0;
		e->tx_phase = TX_OPENING;
		e->tx_n = e->tx_at = 0;
	}
	return air_session_tx_prime(&e->session);
}

bool dstar_engine_tx_go(dstar_engine_t *e)
{
	if (!air_session_tx_go(&e->session))
		return false;
	e->view.tx_calls++;
	return true;
}

void dstar_engine_tx_stop(dstar_engine_t *e)
{
	e->tx_stop = true;
}

void dstar_engine_tx_abort(dstar_engine_t *e)
{
	air_session_tx_abort(&e->session);
}

air_tx_state_t dstar_engine_tx_state(const dstar_engine_t *e)
{
	return air_session_tx_state(&e->session);
}

bool dstar_engine_tx_failed(const dstar_engine_t *e)
{
	return air_session_tx_failed(&e->session);
}

void dstar_engine_tx_clear(dstar_engine_t *e)
{
	air_session_tx_clear(&e->session);
}

void dstar_engine_view(const dstar_engine_t *e, dstar_engine_view_t *out)
{
	uint8_t seq;

	do {
		seq = e->seq;
		*out = e->view;
	} while ((seq & 1) || seq != e->seq);
	out->tx = (uint8_t)air_session_tx_state(&e->session);
}
