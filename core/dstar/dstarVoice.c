// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR voice: engine frames <-> 2400 bit/s MBE codec <-> PCM blocks (dstarVoice.h)
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include "dstarVoice.h"
#include "dsp/miclimit.h"
#include "radio/voice_audio.h"
#include "radio/pager.h"

#include <stddef.h>
#include <string.h>

_Static_assert(DSTAR_VOICE_BYTES == MBE2400_BYTES, "one voice frame size");

#if (DSTAR_VOICE_QUEUE & (DSTAR_VOICE_QUEUE - 1)) != 0 || DSTAR_VOICE_QUEUE > 128 || DSTAR_VOICE_QUEUE < 2 * DSTAR_VOICE_PRIME
#error "DSTAR_VOICE_QUEUE must be a power of two up to 128 holding twice the prime"
#endif
#if (DSTAR_VOICE_TX_QUEUE & (DSTAR_VOICE_TX_QUEUE - 1)) != 0 || DSTAR_VOICE_TX_QUEUE > 128
#error "DSTAR_VOICE_TX_QUEUE must be a power of two up to 128"
#endif

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static const hal_audio_t *aud;
static bool streaming;			// radio task only
static dstar_voice_mem_t *mem;		// set before the stream starts, cleared after it stops
static mbe2400_mem_t dec;			// the decoder's pointers into mem
static mbe2400_enc_mem_t enc;		// the encoder's: the decoder's prediction state and scratch, its own history

// Queue: producer the provider's task (head), consumer the audio callback (tail)
static uint8_t rx_head, rx_tail;
// Call boundaries, written by the provider's task only: a start bumps the sequence, an end copies it
static uint8_t rx_seq, rx_end_seq;

// Transmit. The radio task counts transmissions (odd while one is on); the queue's producer is the audio callback
// (head), its consumer the provider's task (tail). Frames of an earlier transmission are dropped by their count
static uint8_t tx_gen;
static uint8_t tx_head, tx_tail;
static uint16_t mic_gain_q8 = MICLIMIT_UNITY;	// dstarVoiceSetMicGainQ8: the mic samples times this / 256 before encoding

// Audio callback state
static uint8_t cb_tx_gen;		// the transmission the encoder runs for (even: none)
static uint8_t cb_seq;
static bool cb_live, cb_primed, cb_playing, cb_speaker, cb_mixing;
// The stream just (re)started: the speaker route is what its last user left, which may be a beep's own stream that
// had it on. The first block sends cb_speaker whatever it was, or the route (and the board's amplifier) stays on
static bool cb_speaker_unsent;
static uint8_t cb_lead;			// silent blocks left before the first frame plays
static uint32_t cb_call_frames;
static miclimit_t cb_limit;		// the mic gain's limiter, for the transmission cb_tx_gen
static miclimit_t cb_spk_limit;		// decoded voice's gain on the speaker (spk_gain_q8; audio callback)
static volatile uint16_t spk_gain_q8 = MICLIMIT_UNITY;	// dstarVoiceSetSpkGainQ8

static dstar_voice_stats_t stats;
static dstar_voice_mixer_t mixer;
static dstar_voice_mic_gate_t mic_gate;

// --- hooks (provider's task) ---

static void rx_start(const dstar_call_t *c, void *ctx)
{
	(void)c;
	(void)ctx;
	STORE(rx_seq, (uint8_t)(rx_seq + 1));
}

static void rx_update(const dstar_call_t *c, void *ctx)
{
	(void)c;
	(void)ctx;
}

static void rx_voice(const uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	if (rx_end_seq == rx_seq) {
		rx_start(NULL, NULL);	// frames with no call open: a new call
	}
	stats.rx_in++;
	uint8_t h = rx_head, used = (uint8_t)(h - LOAD(rx_tail));
	if (used >= DSTAR_VOICE_QUEUE) {
		stats.rx_overflows++;
		return;
	}
	if (used + 1u > stats.rx_queue_max) {
		stats.rx_queue_max = used + 1u;
	}
	dstar_voice_entry_t *e = &mem->q[h & (DSTAR_VOICE_QUEUE - 1)];
	e->seq = rx_seq;
	memcpy(e->frame, frame, DSTAR_VOICE_BYTES);
	STORE(rx_head, (uint8_t)(h + 1));
}

static void rx_end(void *ctx)
{
	(void)ctx;
	STORE(rx_end_seq, rx_seq);
}

// The encoder's next frame (false: none ready; the engine waits while the air can spare it, then sends silence and
// counts it as filler)
static bool tx_voice(uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	uint8_t g = LOAD(tx_gen), t = tx_tail, h = LOAD(tx_head);

	while (t != h && mem->tq[t & (DSTAR_VOICE_TX_QUEUE - 1)].gen != g) {
		t++;	// left over from an earlier transmission
	}
	if (t == h) {
		STORE(tx_tail, t);
		return false;
	}
	memcpy(frame, mem->tq[t & (DSTAR_VOICE_TX_QUEUE - 1)].frame, DSTAR_VOICE_BYTES);
	STORE(tx_tail, (uint8_t)(t + 1));
	stats.tx_frames++;
	return true;
}

static const dstar_engine_hooks_t hooks = { .rx_start = rx_start, .rx_update = rx_update, .rx_voice = rx_voice,
					   .rx_end = rx_end, .tx_voice = tx_voice };

// --- audio callback (audio task) ---

static void speaker(bool on)
{
	if (cb_speaker != on || LOAD(cb_speaker_unsent)) {
		cb_speaker = on;
		STORE(cb_speaker_unsent, false);
		if (aud != NULL && aud->speaker_pcm != NULL) {
			aud->speaker_pcm(on);
		}
	}
}

static void silence(int16_t *spk)
{
	memset(spk, 0, AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
}

static void rx_block(int16_t *spk)
{
	uint8_t seq = LOAD(rx_seq);
	if (seq != cb_seq) {
		// A new call: the decoder starts over. The speaker route may be off (an end, a stop): sent again in any case
		cb_seq = seq;
		cb_live = true;
		cb_primed = cb_playing = cb_speaker = false;
		cb_lead = 0;
		cb_call_frames = 0;
		stats.rx_peak = 0;
		mbe2400_dec_init(&dec);
	}
	// Drop entries of earlier calls
	uint8_t t = rx_tail, h = LOAD(rx_head);
	while (t != h && mem->q[t & (DSTAR_VOICE_QUEUE - 1)].seq != cb_seq) {
		t++;
	}
	STORE(rx_tail, t);

	bool ended = LOAD(rx_end_seq) == cb_seq;
	uint8_t queued = (uint8_t)(h - t);
	if (!cb_live) {
		silence(spk);
		return;
	}
	if (!cb_primed) {
		if (queued < DSTAR_VOICE_PRIME && !(ended && queued > 0)) {
			if (ended) {
				cb_live = false;	// a call that ended before playing anything
			}
			silence(spk);
			return;
		}
		cb_primed = cb_playing = true;
		cb_lead = DSTAR_VOICE_LEAD;
		stats.rx_calls++;
		speaker(true);
	}
	if (cb_lead != 0) {
		cb_lead--;
		silence(spk);
		return;
	}
	if (queued == 0) {
		if (ended) {
			cb_live = cb_playing = false;
			speaker(false);
			silence(spk);
			return;
		}
		// Nothing in time: the decoder's bad-frame path (repeat the last good frame, then mute)
		stats.rx_underruns++;
		stats.rx_underrun_at = cb_call_frames;
		stats.rx_concealed++;
		mbe2400_dec_frame(&dec, NULL, NULL, spk);
		return;
	}
	const dstar_voice_entry_t *e = &mem->q[t & (DSTAR_VOICE_QUEUE - 1)];
	uint8_t errs = 0;
	int run = mbe2400_dec_frame(&dec, e->frame, &errs, spk);
	STORE(rx_tail, (uint8_t)(t + 1));
	if (run != 0) {
		stats.rx_bad++;
		stats.rx_concealed++;
		return;
	}
	stats.rx_bit_errors += MBE2400_ERRS_C0(errs) + MBE2400_ERRS_C1(errs);
	stats.rx_frames++;
	cb_call_frames++;
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		uint32_t a = (uint32_t)(spk[i] < 0 ? -spk[i] : spk[i]);
		if (a > stats.rx_peak) {
			stats.rx_peak = a;
		}
	}
}

// One mic block into the transmission g: encoded and queued for the engine. mic NULL: a silent block (the mic gate).
// scaled: the block's speaker half, free while transmitting (it may be mic itself, a stream with one block), so no
// copy on the stack of the task the encoder runs on
static void tx_block(uint8_t g, const int16_t *mic, int16_t *scaled)
{
	uint16_t gain = LOAD(mic_gain_q8);
	uint32_t peak = 0;

	// The gain with its limiter (as DMR's, ambeVoice.c): a gain that lifts a quiet mic must not clip a loud one, and
	// the codec codes a clipped edge as a buzz just as AMBE+2 does. Skipped at unity: a board at its own level encodes the
	// samples as delivered
	if (mic == NULL) {
		silence(scaled);	// the mic gate: silence, and the limiter holds its state
	} else if (gain != MICLIMIT_UNITY) {
		miclimit_block(&cb_limit, gain, mic, scaled, AUDIO_BLOCK_SAMPLES);
		stats.tx_mic_low_q8 = cb_limit.low_q8;
	} else if (scaled != mic) {
		memcpy(scaled, mic, AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
	}
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		int32_t v = scaled[i];
		if ((uint32_t)(v < 0 ? -v : v) > peak) {
			peak = (uint32_t)(v < 0 ? -v : v);
		}
	}
	if (peak > stats.tx_mic_peak) {
		stats.tx_mic_peak = peak;
	}
	voice_audio_tx(scaled, AUDIO_BLOCK_SAMPLES);	// RadioWorks (W2WFP): the microphone's EQ style
	voice_audio_mic_note(scaled, AUDIO_BLOCK_SAMPLES);
	uint8_t h = tx_head;
	if ((uint8_t)(h - LOAD(tx_tail)) >= DSTAR_VOICE_TX_QUEUE) {
		// The engine is not taking frames (not started yet, or ending): the encoder still runs, to keep its history
		uint8_t drop[MBE2400_BYTES];

		mbe2400_enc_frame(&enc, scaled, drop);
		stats.tx_encoded++;
		stats.tx_dropped++;
		return;
	}
	dstar_voice_tx_entry_t *e = &mem->tq[h & (DSTAR_VOICE_TX_QUEUE - 1)];
	e->gen = g;
	mbe2400_enc_frame(&enc, scaled, e->frame);
	stats.tx_encoded++;
	if (memcmp(e->frame, mbe2400_silence, MBE2400_BYTES) == 0) {
		stats.tx_silent++;
	}
	STORE(tx_head, (uint8_t)(h + 1));
}

void dstarVoiceAudioBlock(const int16_t *mic, int16_t *spk, void *ctx)
{
	(void)ctx;
	if (LOAD(mem) == NULL) {
		silence(spk);
		return;
	}
	uint8_t g = LOAD(tx_gen);
	if ((g & 1u) != 0) {
		if (g != cb_tx_gen) {
			cb_tx_gen = g;
			stats.tx_mic_peak = 0;
			stats.tx_mic_muted = 0;
			miclimit_reset(&cb_limit, LOAD(mic_gain_q8));
			stats.tx_mic_low_q8 = cb_limit.low_q8;
			mbe2400_enc_init(&enc);
		}
		dstar_voice_mic_gate_t gate = LOAD(mic_gate);
		if (gate != NULL && gate()) {
			mic = NULL;	// a beep on the speaker is in the mic too: silence (tx_block)
			stats.tx_mic_muted++;
		}
		tx_block(g, mic, spk);
		silence(spk);
	} else {
		if ((cb_tx_gen & 1u) != 0) {
			// The encoder used the decoder's prediction state: a call still coming in starts from none
			cb_tx_gen = g;
			mbe2400_dec_init(&dec);
		}
		rx_block(spk);
		voice_audio_rx(spk, AUDIO_BLOCK_SAMPLES);	// RadioWorks: the receive sensitivity gate and the speaker's EQ
#if CONFIG_PAGER
		if (pager_on()) {
			pager_audio(spk, AUDIO_BLOCK_SAMPLES);	// RadioWorks: a page heard on this channel (docs/spec/paging.md 2)
		}
#endif
		// the voice's gain before the beeps are mixed in
		miclimit_play_block(&cb_spk_limit, LOAD(spk_gain_q8), cb_playing, spk, AUDIO_BLOCK_SAMPLES);
	}
	dstar_voice_mixer_t mix = LOAD(mixer);
	if (mix != NULL && mix(spk)) {
		cb_mixing = true;
		speaker(true);
	} else if (cb_mixing) {
		cb_mixing = false;
		if (!cb_playing) {
			speaker(false);
		}
	}
	if (LOAD(cb_speaker_unsent)) {
		speaker(cb_speaker);
	}
}

// --- radio task ---

static void stream_start(void)
{
	STORE(cb_speaker_unsent, true);	// before the callback can run
	streaming = aud->start(dstarVoiceAudioBlock, NULL);
}

void dstarVoiceInit(const hal_audio_t *audio)
{
	aud = audio;
}

void dstarVoiceBegin(dstar_voice_mem_t *m)
{
	// The stream is stopped (dstarVoiceEnd) and the engine not started: nothing else touches this state now
	rx_head = rx_tail = 0;
	rx_seq = rx_end_seq = 0;
	tx_head = tx_tail = 0;
	tx_gen = cb_tx_gen = 0;
	cb_seq = 0;
	cb_live = cb_primed = cb_playing = cb_speaker = cb_mixing = false;
	dec.s = &m->st;
	dec.p = &m->pr;
	dec.mbe.s = &m->ms;
	dec.mbe.prev = &m->prev;
	dec.mbe.cur = &m->cur;
	dec.mbe.buf = m->buf;
	mbe2400_dec_init(&dec);
	enc.s = &m->st;
	enc.est = &m->est;
	enc.p = &m->pr;
	enc.buf = m->buf;
	STORE(mem, m);
}

void dstarVoicePoll(void)
{
	// Started for the first call, or at once where the stream is slow to start (retried here until the provider
	// takes it: right after D-STAR starts the modem may still be busy)
	if (!streaming && aud != NULL && LOAD(mem) != NULL && (LOAD(rx_seq) != 0 || aud->slow_start)) {
		stream_start();
	}
}

void dstarVoiceTx(bool on)
{
	if (LOAD(mem) == NULL || on == ((tx_gen & 1u) != 0)) {
		return;
	}
	STORE(tx_gen, (uint8_t)(tx_gen + 1));
	if (on && !streaming && aud != NULL) {
		stream_start();
	}
}

void dstarVoiceSetMicGainQ8(uint16_t q8)
{
	STORE(mic_gain_q8, q8);
}

void dstarVoiceEnd(void)
{
	if (streaming && aud != NULL) {
		aud->stop();
		if (aud->speaker_pcm != NULL) {
			aud->speaker_pcm(false);
		}
	}
	streaming = false;
	STORE(mem, (dstar_voice_mem_t *)NULL);
}

bool dstarVoiceStreaming(void)
{
	return streaming;
}

void dstarVoiceSetMixer(dstar_voice_mixer_t m)
{
	STORE(mixer, m);
}

void dstarVoiceSetMicGate(dstar_voice_mic_gate_t g)
{
	STORE(mic_gate, g);
}

void dstarVoiceSetSpkGainQ8(uint16_t q8)
{
	STORE(spk_gain_q8, q8);
}

const dstar_engine_hooks_t *dstarVoiceHooks(void)
{
	return &hooks;
}

void dstarVoiceGetStats(dstar_voice_stats_t *out)
{
	*out = stats;
}

void dstarVoiceResetStats(void)
{
	memset(&stats, 0, sizeof(stats));
}

#endif	// CONFIG_DSTAR
