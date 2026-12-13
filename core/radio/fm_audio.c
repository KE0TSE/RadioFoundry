// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The FM receiver's audio for the pager (radio/fm_audio.h). From RadioWorks (W2WFP), with the shared stream's FM
// receive audio beside the board's own path, so a radio whose APRS receive rides the stream (the UV380 family) pages
// too. APRS and this never run together: the radio core keeps this off while APRS has the receiver.
#include "config.h"

#if CONFIG_PAGER && CONFIG_FM
#include "radio/fm_audio.h"
#include "radio/pager.h"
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
static uint8_t refusals;
static uint32_t retry_ms;
static uint32_t blocks;

void fm_audio_want(bool on)
{
	want = on;
}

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
			if (pager_on()) {
				pager_audio(pcm, (int)k);	// a page heard on this channel (paging.md 2.2)
			}
			audio_mux_aprs_consume(k);
		}
#endif
		return;
	}
	int16_t buf[FM_AUDIO_BLOCK];
	uint16_t k;
	while ((k = board.afsk->rx_read(buf, FM_AUDIO_BLOCK)) != 0) {
		blocks++;
		if (pager_on()) {
			pager_audio(buf, k);
		}
	}
}

void fm_audio_stats(uint32_t *n, uint32_t *refused)
{
	*n = blocks;
	*refused = refusals;
}
#else
#include "radio/fm_audio.h"

void fm_audio_want(bool on) { (void)on; }
bool fm_audio_active(void) { return false; }
void fm_audio_service(uint32_t now_ms) { (void)now_ms; }
void fm_audio_stats(uint32_t *b, uint32_t *r) { *b = 0; *r = 0; }
#endif
