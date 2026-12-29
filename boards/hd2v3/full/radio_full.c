// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// FM and DMR receive for the radio task (docs/spec/hardware-hd2v3.md 7.11, 7.12, 7.14). There is no transmitter here: tx()
// refuses every request in both modes without touching a pin, the DMR glue is built receive only (HRC_DMR_RX_ONLY), and
// weather.c refuses the RF chip's transmit bit.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "platform.h"
#include "radio/radio.h"
#include "rf_link.h"

enum { RETRY_MS = 5000 };

static struct {
	uint32_t hz;
	at1846s_bw_t bw;
	at1846s_tone_t tone;
	uint16_t value;
	bool set;
} want;
static bool receiving;
static uint32_t failed_at;
static bool dmr;		// the core's mode is DMR
static uint8_t last_signal, last_noise;
static uint16_t faults;		// times the receiver was lost or couldn't be tuned

static void lost(void)
{
	receiving = false;
	failed_at = hal_millis();
	hd2_audio_cut();	// the RF fault switched the amplifiers off. A call's queued voice doesn't play on
	if (faults < UINT16_MAX)
		++faults;
}

static bool tune(void)
{
	receiving = want.set && (dmr ? hd2_rf_tune_dmr(want.hz) : hd2_rf_tune(want.hz, want.bw, want.tone, want.value));
	// Sound stays off until the core's next audio(), or the next watch if it is still wanted.
	if (!receiving)
		lost();
	return receiving;
}

static void init(void)
{
	hd2_sound_init();
	hd2_cal_load();
	hd2_modem_init();
	hd2_sound_init();	// again: the modem's set-up left the codec's line out on
	hd2_audio_init();
	hd2_rf_start();
#if HD2_TX_CARRIER
	hd2_tx_init();
#endif
}

static void set_mode(radio_mode_t mode)
{
	// P25, NXDN and YSF aren't built: the core asks for FM or DMR
	bool want_dmr = CONFIG_DMR && mode == RADIO_MODE_DMR;
	if (want_dmr == dmr)
		return;
#if HD2_TX_CARRIER
	hd2_tx_stop();
#endif
	dmr = want_dmr;
	hd2_audio_mode(dmr);	// FM sound off. The core has stopped a call's voice; a beep plays on
#if CONFIG_DMR
	if (dmr)
		hd2_dmr_enter();
	else
		hd2_dmr_leave();
#endif
	// The core tunes next. If it didn't, status() would, in the new mode
	receiving = false;
	failed_at = hal_millis() - RETRY_MS;
}

static at1846s_tone_t tone_type(const subtone_t *tone)
{
	static const at1846s_tone_t types[] = {
		[TONE_NONE] = AT1846S_TONE_NONE, [TONE_CTCSS] = AT1846S_TONE_CTCSS,
		[TONE_DCS] = AT1846S_TONE_DCS, [TONE_DCS_INV] = AT1846S_TONE_DCS_INV
	};
	return tone != NULL && tone->type <= TONE_DCS_INV ? types[tone->type] : AT1846S_TONE_NONE;
}

static bool rx(uint32_t hz, radio_bw_t bw, const subtone_t *tone)
{
	if (!board_in_band(hz, false))
		return false;
	want.hz = hz;
	want.bw = bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5;
	want.tone = tone_type(tone);
	want.value = tone != NULL ? tone->value : 0;
	want.set = true;
#if HD2_TX_CARRIER
	hd2_tx_stop();
#endif
	return tune();
}

#if HD2_TX_CARRIER
// While PTT itself is held (tx_full.c). There is one power level. The bandwidth and the tone are used with HD2_TX=fm only
static void end_tx(void)
{
	hd2_tx_stop();
	if (want.set && !hd2_rf_receiving())
		tune();
}

static bool tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tone)
{
	(void)power;
#if HD2_TX_DMR
	if (dmr) {
		if (hd2_tx_start_dmr(hz, hd2_dmr_own_id()))
			return true;
		end_tx();
		return false;
	}
#endif
	hd2_voice_t voice = { .bw = bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5, .tone = tone_type(tone),
			      .value = tone != NULL ? tone->value : 0 };
#if HD2_TX_FM
	voice.mic = hd2_cal.mic;
#endif
	if (hd2_tx_start(hz, !dmr, &voice))
		return true;
	end_tx();
	return false;
}

static void tx_off(void)
{
	end_tx();
}
#else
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
#endif

static void status(radio_status_t *st)
{
	// One failed bus transfer stops the chip for good (weather.c): set it up again, but not on every poll.
	if (hd2_tx_live()) {	// the receiver is off
		*st = (radio_status_t){ .rssi_dbm = -140, .noise = UINT8_MAX };
		return;
	}
	if (want.set && !receiving && hal_millis() - failed_at >= RETRY_MS) {
		if (!hd2_rf_ok() && !hd2_rf_start())
			failed_at = hal_millis();
		else
			tune();
	}
	uint8_t signal, noise;
	uint16_t flags;
	*st = (radio_status_t){ .rssi_dbm = -140, .noise = UINT8_MAX, .tone_ok = dmr || want.tone == AT1846S_TONE_NONE };
	if (!receiving)
		return;
	if (!hd2_rf_read(&signal, &noise, &flags)) {
		lost();
		return;
	}
	last_signal = signal;
	last_noise = noise;
	// The other AT1846S radios' scale. Not calibrated on this one.
	st->rssi_dbm = want.hz >= 400000000u ? (int16_t)(signal - 151) : (int16_t)(-164 + signal * 32 / 27);
	st->noise = noise;
	st->carrier = (flags & AT1846S_FLAG_SQ) != 0;
	st->tone_ok = dmr || at1846s_tone_match(flags, want.tone);
}

static uint8_t watch(void)
{
	uint8_t next = hd2_audio_poll();
#if CONFIG_DMR
	if (dmr)
		hd2_dmr_watch();
#endif
#if HD2_TX_CARRIER
	if (hd2_tx_poll()) {
		end_tx();
		radio_req_ptt(false);	// over for the core and the screen too, if PTT is still down after a cut
	}
	next = hd2_tx_live() && next > 10 ? 10 : next;
#endif
	return next;
}

void hd2_radio_diag(uint8_t *signal, uint8_t *noise, uint16_t *lost_count)
{
	*signal = last_signal;
	*noise = last_noise;
	*lost_count = faults;
}

const hal_radio_t hd2_radio = {
	.init = init, .set_mode = set_mode, .rx = rx, .tx = tx, .tx_off = tx_off,
	.status = status, .rx_watch = watch, .audio = hd2_audio,
#if RFOUNDRY_NO_PCM
	.beep_tone = hd2_tone, .beep_lead_ms = 20
#endif
};
