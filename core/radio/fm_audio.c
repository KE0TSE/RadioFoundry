// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The FM receiver's audio for the pager (radio/fm_audio.h). From RadioWorks (W2WFP), with the shared stream's FM
// receive audio beside the board's own path, so a radio whose APRS receive rides the stream (the UV380 family) pages
// too. APRS and this never run together: the radio core keeps this off while APRS has the receiver.
#include "config.h"

#if (CONFIG_PAGER || CONFIG_NOAA_ALERT || CONFIG_MDC) && CONFIG_FM
#include "radio/fm_audio.h"
#if CONFIG_PAGER
#include "radio/pager.h"
#endif
#if CONFIG_NOAA_ALERT
#include "noaa/noaa_tone.h"
#include "noaa/noaa_same.h"
#endif
#include "board.h"
#if CONFIG_APRS_RX && RFOUNDRY_APRS_TAP
#include "usbaudio/audio_mux.h"
#define FM_AUDIO_STREAM	1
#else
#define FM_AUDIO_STREAM	0
#endif

#define FM_AUDIO_RETRY_MS	1000u	// a refused start (no memory, the audio path busy) is tried this much later
#define FM_AUDIO_BLOCK		160u	// samples drained per read: 20 ms

static bool want, running, by_stream;
#if CONFIG_NOAA_ALERT
static bool noaa_on, noaa_heard;
static noaa_tone_t noaa;
static noaa_same_t same;		// the SAME header decoder on the same audio (noaa-alert.md 7)
static noaa_same_header_t same_hdr, same_new;	// the last taken; the decoder's scratch
static uint8_t same_got;		// noaa_same_result_t not yet taken: a header wins over an EOM
#endif
#if CONFIG_MDC
static bool mdc_on, mdc_got;
static uint32_t mdc_rate;		// the decoder is set for it, 0: not yet
static mdc_rx_t mdc;
static mdc_frame_t mdc_frame;
#endif
static uint8_t refusals;
static uint32_t retry_ms;
static uint32_t blocks;

void fm_audio_want(bool on)
{
	want = on;
}

#if CONFIG_NOAA_ALERT
// KE0TSE: the 1050 Hz detector on this audio (docs/spec/noaa-alert.md 3), on a weather channel. Off, or the path
// restarting, starts it over: a tone is counted only from contiguous audio
void fm_audio_noaa(bool on)
{
	if (on != noaa_on) {
		noaa_tone_reset(&noaa);
		noaa_same_reset(&same);
		noaa_heard = false;
		same_got = NOAA_SAME_NONE;
	}
	noaa_on = on;
}

uint8_t fm_audio_take_same(noaa_same_header_t *out)
{
	uint8_t r = same_got;
	if (r == NOAA_SAME_HEADER) {
		*out = same_hdr;
	}
	same_got = NOAA_SAME_NONE;
	return r;
}

bool fm_audio_take_noaa(void)
{
	bool h = noaa_heard;
	noaa_heard = false;
	return h;
}
#else
void fm_audio_noaa(bool on) { (void)on; }
bool fm_audio_take_noaa(void) { return false; }
uint8_t fm_audio_take_same(noaa_same_header_t *out) { (void)out; return 0; }
#endif

#if CONFIG_MDC
void fm_audio_mdc(bool on)
{
	if (on != mdc_on) {
		mdc_rate = 0;
		mdc_got = false;
	}
	mdc_on = on;
}

bool fm_audio_take_mdc(mdc_frame_t *out)
{
	if (!mdc_got) {
		return false;
	}
	mdc_got = false;
	*out = mdc_frame;
	return true;
}
#endif

bool fm_audio_active(void)
{
	return running;
}

static bool by_board(void)
{
	const hal_afsk_t *h = board.afsk;
	return h != NULL && h->rx_start != NULL && h->rx_read != NULL;
}

static bool stream_ok(void)
{
#if FM_AUDIO_STREAM
	return board.audio != NULL && board.audio_tap != NULL && (board.audio_tap->caps & AUDIO_TAP_FM_RX) != 0;
#else
	return false;
#endif
}

// 20 ms or less of receive audio at rate_hz, to the decoders that want it
static void feed(const int16_t *pcm, uint16_t n, uint32_t rate_hz)
{
#if CONFIG_PAGER
	if (pager_on()) {
		pager_audio(pcm, (int)n);	// a page heard on this channel (paging.md 2.2)
	}
#endif
#if CONFIG_NOAA_ALERT
	if (noaa_on && rate_hz == 8000u) {	// the detector's windows are 8 kHz ones
		for (uint16_t i = 0; i < n; i++) {
			noaa_heard |= noaa_tone_sample(&noaa, pcm[i]);
			noaa_same_result_t r = noaa_same_sample(&same, pcm[i], &same_new);
			if (r == NOAA_SAME_HEADER) {
				same_hdr = same_new;
				same_got = NOAA_SAME_HEADER;
			} else if (r == NOAA_SAME_EOM && same_got != NOAA_SAME_HEADER) {
				same_got = NOAA_SAME_EOM;
			}
		}
	}
#endif
#if CONFIG_MDC
	if (mdc_on) {
		if (mdc_rate != rate_hz) {
			mdc_rate = rate_hz;
			mdc_rx_init(&mdc, rate_hz);
		}
		if (mdc_rx_feed(&mdc, pcm, (int)n, 0, &mdc_frame)) {
			mdc_got = true;
			mdc_rx_reset(&mdc);	// its other bit clocks would read the same burst again
		}
	}
#endif
	(void)pcm;
	(void)n;
	(void)rate_hz;
}

void fm_audio_service(uint32_t now_ms)
{
	if (want && !running) {
		if (refusals != 0 && (int32_t)(now_ms - retry_ms) < 0) {
			return;		// the last try was refused: wait before routing the receiver again
		}
		if (by_board()) {
			by_stream = false;
			running = board.afsk->rx_start();
		} else if (stream_ok()) {
#if FM_AUDIO_STREAM
			by_stream = true;
			audio_mux_aprs_rx(true);
			running = true;
#endif
		} else {
			return;		// this board has no copy of its FM audio for the CPU: nothing to decode from
		}
		if (!running) {
			if (refusals < 255u) {
				refusals++;
			}
			retry_ms = now_ms + FM_AUDIO_RETRY_MS;
			return;
		}
		refusals = 0;
#if CONFIG_NOAA_ALERT
		noaa_tone_reset(&noaa);	// a new stretch of audio
		noaa_same_reset(&same);
#endif
#if CONFIG_MDC
		mdc_rate = 0;
#endif
	} else if (!want && running) {
		if (by_stream) {
#if FM_AUDIO_STREAM
			audio_mux_aprs_rx(false);
#endif
		} else if (board.afsk->rx_stop != NULL) {
			board.afsk->rx_stop();
		}
		running = false;
		refusals = 0;
		return;
	}
	if (!running) {
		return;
	}
	if (by_stream) {
#if FM_AUDIO_STREAM
		const int16_t *pcm;
		uint32_t k;
		while ((k = audio_mux_aprs_peek(&pcm)) != 0) {
			k = k < FM_AUDIO_BLOCK ? k : FM_AUDIO_BLOCK;
			blocks++;
			feed(pcm, (uint16_t)k, 8000u);
			audio_mux_aprs_consume(k);
		}
#endif
		return;
	}
	int16_t buf[FM_AUDIO_BLOCK];
	uint16_t k;
	while ((k = board.afsk->rx_read(buf, FM_AUDIO_BLOCK)) != 0) {
		blocks++;
		feed(buf, k, board.afsk->rx_rate_hz != 0 ? board.afsk->rx_rate_hz : 8000u);
	}
}

void fm_audio_stats(uint32_t *n, uint32_t *refused)
{
	*n = blocks;
	*refused = refusals;
}
#else
#include "radio/fm_audio.h"

void fm_audio_noaa(bool on) { (void)on; }
bool fm_audio_take_noaa(void) { return false; }
uint8_t fm_audio_take_same(noaa_same_header_t *out) { (void)out; return 0; }
void fm_audio_mdc(bool on) { (void)on; }
bool fm_audio_take_mdc(mdc_frame_t *out) { (void)out; return false; }
void fm_audio_want(bool on) { (void)on; }
bool fm_audio_active(void) { return false; }
void fm_audio_service(uint32_t now_ms) { (void)now_ms; }
void fm_audio_stats(uint32_t *b, uint32_t *r) { *b = 0; *r = 0; }
#endif
