// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// FM receive for the radio task (docs/spec/hardware-hd2v3.md 7.11, 7.12). There is no transmitter here: tx() refuses
// every request without touching a pin, and weather.c refuses the RF chip's transmit bit.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "platform.h"
#include "rf_link.h"

enum { RETRY_MS = 5000, WATCH_MS = 20 };

static struct {
	uint32_t hz;
	at1846s_bw_t bw;
	at1846s_tone_t tone;
	uint16_t value;
	bool set;
} want;
static bool receiving;
static uint32_t failed_at;

static bool tune(void)
{
	receiving = want.set && hd2_rf_tune(want.hz, want.bw, want.tone, want.value);
	// Sound stays off until the core's next audio(), or the next watch if it is still wanted.
	if (!receiving)
		failed_at = hal_millis();
	return receiving;
}

static void init(void)
{
	hd2_sound_init();
	hd2_tone_init();
	hd2_rf_start();
}

static void set_mode(radio_mode_t mode)
{
	(void)mode;	// FM only
}

static bool rx(uint32_t hz, radio_bw_t bw, const subtone_t *tone)
{
	static const at1846s_tone_t types[] = {
		[TONE_NONE] = AT1846S_TONE_NONE, [TONE_CTCSS] = AT1846S_TONE_CTCSS,
		[TONE_DCS] = AT1846S_TONE_DCS, [TONE_DCS_INV] = AT1846S_TONE_DCS_INV
	};
	if (!board_in_band(hz, false))
		return false;
	want.hz = hz;
	want.bw = bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5;
	want.tone = tone != NULL && tone->type <= TONE_DCS_INV ? types[tone->type] : AT1846S_TONE_NONE;
	want.value = tone != NULL ? tone->value : 0;
	want.set = true;
	return tune();
}

static bool tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tone)
{
	(void)hz;
	(void)bw;
	(void)power;
	(void)tone;
	return false;
}

// Nothing was keyed, so the receiver still runs.
static void tx_off(void)
{
}

static void status(radio_status_t *st)
{
	// One failed bus transfer stops the chip for good (weather.c): set it up again, but not on every poll.
	if (want.set && !receiving && hal_millis() - failed_at >= RETRY_MS) {
		if (!hd2_rf_ok() && !hd2_rf_start())
			failed_at = hal_millis();
		else
			tune();
	}
	uint8_t signal, noise;
	uint16_t flags;
	*st = (radio_status_t){ .rssi_dbm = -140, .noise = UINT8_MAX, .tone_ok = want.tone == AT1846S_TONE_NONE };
	if (!receiving)
		return;
	if (!hd2_rf_read(&signal, &noise, &flags)) {
		receiving = false;
		failed_at = hal_millis();
		return;
	}
	// The other AT1846S radios' scale. Not calibrated on this one.
	st->rssi_dbm = want.hz >= 400000000u ? (int16_t)(signal - 151) : (int16_t)(-164 + signal * 32 / 27);
	st->noise = noise;
	st->carrier = (flags & AT1846S_FLAG_SQ) != 0;
	st->tone_ok = at1846s_tone_match(flags, want.tone);
}

static uint8_t watch(void)
{
	hd2_audio_poll();
	return WATCH_MS;
}

const hal_radio_t hd2_radio = {
	.init = init, .set_mode = set_mode, .rx = rx, .tx = tx, .tx_off = tx_off,
	.status = status, .rx_watch = watch, .audio = hd2_audio,
	.beep_tone = hd2_tone, .beep_lead_ms = 20
};
