// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// FM and DMR for the radio task (docs/spec/hardware-hd2v3.md 7.11, 7.12, 7.14). The transmitter is in tx_full.c. Without it
// (HD2_TX=off) tx() refuses every request in both modes without touching a pin, the DMR glue is built receive only
// (HRC_DMR_RX_ONLY), and weather.c refuses the RF chip's transmit bit.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "platform.h"
#if HD2_TRANSMIT
#include "dmr_glue.h"
#endif
#if HD2_FM_TONES
#include "hal_dtmf.h"
#endif
#include "radio/radio.h"
#if CONFIG_FREQ_SEARCH
#include "radio/freq_sweep.h"
#endif
#if HD2_ROLES
#include "radio/radio_hotspot.h"
#include "radio/radio_sfr.h"
#endif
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

#if CONFIG_APRS_RX
bool hd2_listen_wide(void) { return want.bw == AT1846S_BW_25K; }
#endif

static bool asleep;		// the receiver's power is off (hal_radio_t.rx_sleep)
bool hd2_radio_awake(void)
{
#if CONFIG_BATTERY_SAVE
	if (asleep) {
		asleep = false;
		if (!hd2_rf_wake()) {
			lost();		// recover() starts the chip again, as after any fault
			return false;
		}
	}
#endif
	return true;
}

static bool tune(void)
{
	receiving = want.set && (dmr ? hd2_rf_tune_dmr(want.hz) : hd2_rf_tune(want.hz, want.bw, want.tone, want.value));
	// Sound stays off until the core's next audio(), or the next watch if it is still wanted.
	if (!receiving)
		lost();
#if HD2_TRANSMIT && CONFIG_APRS_RX
	else if (!dmr)
		hd2_listen_resume();
#endif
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
#if HD2_TRANSMIT
	hd2_tx_init();
#endif
}

static void disarm(void)
{
#if HD2_ROLES
	hd2_tx_disarm();
#endif
}

static void set_mode(radio_mode_t mode)
{
	// P25, NXDN and YSF aren't built: the core asks for FM or DMR
	bool want_dmr = CONFIG_DMR && mode == RADIO_MODE_DMR;
	if (want_dmr == dmr)
		return;
	hd2_radio_awake();
	disarm();
#if CONFIG_FREQ_SEARCH
	freq_sweep_stop();
#endif
#if HD2_TRANSMIT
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
	hd2_radio_awake();
#if CONFIG_FREQ_SEARCH
	freq_sweep_stop();
#endif
	disarm();
#if HD2_TRANSMIT
	hd2_tx_stop();
#endif
	return tune();
}

#if HD2_TRANSMIT
static void end_tx(void)
{
	hd2_tx_stop();
	if (want.set && !hd2_rf_receiving())
		tune();
}

// A step of the setting is 2 dB, and one of stock's steps moves the RF chip's gain by one count
volatile int8_t hd2_mic_db;
static void mic_gain(int8_t db)
{
	hd2_mic_db = db;
}

uint8_t hd2_mic_gain(int gain, int offset, int top)
{
	int g = gain + offset;
	return (uint8_t)(g < 0 ? 0 : g > top ? top : g);
}

// Before a transmission: the scope's receiver goes home, so what follows starts and ends on the channel
static void scope_home(void)
{
	hd2_radio_awake();
#if CONFIG_FREQ_SEARCH
	freq_sweep_stop();
#endif
#if CONFIG_SPECTRUM_SCOPE
	hd2_rf_scope_end();	// a failure shows as "RF chip" in the refusal
#endif
}

#if HD2_ROLES
// The core runs a hotspot (a host program on the cable asked for it) or the channel's repeater role (the user picked it)
static bool role_runs(void)
{
#if CONFIG_HOTSPOT
	if (radio_hs_ops.active())
		return true;
#endif
#if CONFIG_SFR
	if (radio_sfr_running())
		return true;
#endif
	return false;
}

bool hd2_role_start(void)
{
	scope_home();
	bool ok = hd2_tx_role_start();
	if (!ok)
		end_tx();
	return ok;
}
#endif

static bool tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tone)
{
	bool ok;
	scope_home();
	disarm();
#if HD2_ROLES
	if (dmr && role_runs())
		return hd2_tx_arm(hz, power);	// keys nothing yet
#endif
	if (dmr) {
		ok = hd2_tx_start_dmr(hz, power, hd2_dmr_own_id(), hd2_dmr_by_user() || hd2_dmr_answer() || hd2_dmr_trunk() || hd2_dmr_hot_mic());
	} else {
		hd2_voice_t voice = { .bw = bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5, .tone = tone_type(tone),
				      .value = tone != NULL ? tone->value : 0, .mic = hd2_cal.mic };
		voice.mic.gain = hd2_mic_gain(voice.mic.gain, hd2_mic_db / 2, 60);
		ok = hd2_tx_start(hz, power, &voice);
	}
	if (!ok)
		end_tx();
	return ok;
}

static void tx_off(void)
{
	disarm();
	end_tx();
}

// After a DMR transmission that ended in order the last burst left the chip receiving on the channel. Only the words of the
// transmission go back then: a full tune takes the receiver away for tens of milliseconds, just when the answer comes
void hd2_dmr_tx_end(void)
{
	if (!hd2_tx_stop_dmr() || !dmr || !want.set || !hd2_rf_dmr_resume(want.hz))
		end_tx();
}

#if HD2_APRS_TX
bool hd2_key_packet(uint32_t hz, uint8_t power, uint16_t nbits)
{
	scope_home();
	bool ok = hd2_tx_start_packet(hz, power, nbits, dmr ? "not in FM" : NULL);
	if (!ok)
		end_tx();
	return ok;
}
#endif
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

// One failed bus transfer stops the chip for good (weather.c): set it up again, but not on every poll.
static void recover(void)
{
	if (want.set && !receiving && hal_millis() - failed_at >= RETRY_MS) {
		if (!hd2_rf_ok() && !hd2_rf_start())
			failed_at = hal_millis();
		else
			tune();
	}
}

// The other AT1846S radios' scale. Not calibrated on this one.
static int16_t dbm(uint32_t hz, uint8_t signal)
{
	return hz >= 400000000u ? (int16_t)(signal - 151) : (int16_t)(-164 + signal * 32 / 27);
}

#if CONFIG_BATTERY_SAVE
// Settings > Battery save, off until the user turns it on. FM alone, and only while nothing listens, plays, sweeps or transmits
static void rx_sleep(bool sleep)
{
	if (!sleep) {
		hd2_radio_awake();
		return;
	}
	if (asleep || dmr || !receiving || hd2_tx_live() || !hd2_audio_idle())
		return;
#if CONFIG_FREQ_SEARCH
	if (freq_sweep_running())
		return;
#endif
	asleep = hd2_rf_sleep();
	if (!asleep && !hd2_rf_ok())
		lost();
}
#endif

static void audio(bool on)
{
	if (on)
		hd2_radio_awake();
	hd2_audio(on);
}

#if CONFIG_SPECTRUM_SCOPE
// Tools > Spectrum scope (docs/spec/radio-features.md 2.3)
static uint32_t scope_hz;

static bool scope_tune(uint32_t hz)
{
	if (hd2_tx_live())
		return false;
	hd2_radio_awake();
	recover();	// the core asks for no status while it sweeps
	if (!receiving)
		return false;
	scope_hz = hz;
	if (hd2_rf_scope_tune(hz))
		return true;
	if (!hd2_rf_ok())
		lost();
	return false;
}

static int16_t scope_level(void)
{
	uint8_t signal, noise;
	uint16_t flags;
	if (!receiving || hd2_tx_live())
		return INT16_MIN;
	if (!hd2_rf_read(&signal, &noise, &flags)) {
		lost();
		return INT16_MIN;
	}
	return dbm(scope_hz, signal);
}

static void scope_end(void)
{
	if (!hd2_tx_live() && !hd2_rf_scope_end() && receiving)
		lost();
}
#endif

#if CONFIG_FREQ_SEARCH
// Tools > Frequency search (docs/spec/radio-features.md 2.4). The RF chip has no frequency counter (7.23): the receiver is
// swept, one point a call of rx_watch, silent as the scope is. The bands that handhelds use come first
#ifndef HD2_SEARCH_SETTLE_MS
#define HD2_SEARCH_SETTLE_MS 5	// not measured: how soon after a tune the chip's reading follows a strong signal
#endif
static const freq_sweep_range_t search_ranges[] = {
	{144000000, 148000000}, {420000000, 470000000}, {136000000, 143975000}, {148025000, 174000000},
	{400000000, 419975000}, {470025000, 480000000}
};
static const freq_sweep_board_t search_sweep = {
	.tune = scope_tune, .level = scope_level, .end = scope_end, .ranges = search_ranges,
	.count = sizeof search_ranges / sizeof search_ranges[0], .settle_ms = HD2_SEARCH_SETTLE_MS, .near_ms = 30
};

static bool search_available(void) { return true; }

static bool search_start(void)
{
	if (hd2_tx_live() || dmr || !hd2_radio_awake())
		return false;
	freq_sweep_start(&search_sweep, hal_millis());
	freq_sweep_step(hal_millis());	// silent from here
	return true;
}

// The chip's tone and code detectors answer for a tone that is set, not which one it hears: the core tries them
static bool search_tone(fs_tone_read_t *out)
{
	(void)out;
	return false;
}

const hal_freq_search_t hd2_search = { .available = search_available, .count_start = search_start,
	.count_poll = freq_sweep_poll, .count_stop = freq_sweep_stop, .tone = search_tone };
#endif

#if CONFIG_REF_TRIM
// No control of the oscillator is known, so every synthesizer frequency moves instead (weather.c). Any task
static bool ref_trim(int16_t ppb)
{
	hd2_rf_trim(ppb);
	return true;	// at the next tune
}
#endif

#if HD2_FM_TONES
static bool tx_tone(uint16_t hz)
{
	return hd2_tx_tone(hz, 0);
}

static bool tx_dtmf(char digit)
{
	uint16_t low = 0, high = 0;
	return (!digit || dtmf_pair(digit, &low, &high)) && hd2_tx_tone(low, high);
}
#endif

static void status(radio_status_t *st)
{
#if CONFIG_FREQ_SEARCH
	if (freq_sweep_running()) {	// not on the channel
		*st = (radio_status_t){ .rssi_dbm = -140, .noise = UINT8_MAX };
		return;
	}
#endif
	if (hd2_tx_live()) {	// the receiver is off
		*st = (radio_status_t){ .rssi_dbm = -140, .noise = UINT8_MAX };
		return;
	}
	hd2_radio_awake();
	recover();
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
	st->rssi_dbm = dbm(want.hz, signal);
	st->noise = noise;
	st->carrier = (flags & AT1846S_FLAG_SQ) != 0;
	st->tone_ok = dmr || at1846s_tone_match(flags, want.tone);
}

static uint8_t watch(void)
{
#if CONFIG_BT_AUDIO
	uint8_t bt = hd2_bt_poll();	// first, so the sound follows the headset in the same pass
#endif
#if CONFIG_BCAST_FM
	hd2_bcast_poll();
#endif
	uint8_t next = hd2_audio_poll();
#if CONFIG_BT_AUDIO
	next = bt < next ? bt : next;
#endif
#ifdef HD2_GPS_TEST
	hd2_gps_watch();
	if (next > 20)
		next = 20;
#endif
#if CONFIG_DMR
	if (dmr)
		hd2_dmr_watch();
#endif
#if HD2_TRANSMIT
	if (hd2_tx_poll()) {
		end_tx();
		radio_req_ptt(false);	// over for the core and the screen too, if PTT is still down after a cut
	}
	next = hd2_tx_live() && next > 10 ? 10 : next;
#if CONFIG_FREQ_SEARCH
	uint8_t point = freq_sweep_step(hal_millis());
	if (point && point < next)
		next = point;
#endif
#if HD2_ROLES
	if (hd2_tx_role_wanted())
		hd2_role_start();
	else if (hd2_tx_role_over())
		hd2_dmr_tx_end();
	if (hd2_tx_armed() && next > 4)
		next = 4;	// the cable's task waits for it
#endif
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
	.status = status, .rx_watch = watch, .audio = audio,
#if HD2_TRANSMIT
	.mic_gain = mic_gain, .dmr_tx_end = hrc_dmr_tx_end,
#if CONFIG_POWER_TRIM && !defined(HD2_FM_BENCH)
	.power_trim = hd2_tx_power_trim,
#endif
#endif
#if CONFIG_APRS_RX
	.speaker_mute = hd2_audio_mute,
#endif
#if CONFIG_SPECTRUM_SCOPE
	.scope_tune = scope_tune, .scope_level = scope_level, .scope_end = scope_end,
#endif
#if CONFIG_BATTERY_SAVE
	.rx_sleep = rx_sleep,
#endif
#if HD2_FM_TONES && CONFIG_SUBTONE
	.tx_tail = hd2_tx_tail,
#endif
#if CONFIG_REF_TRIM
	.ref_trim = ref_trim,
#endif
#if HD2_FM_TONES
#if CONFIG_FM_TX_TONES
	.tx_tone = tx_tone, .tx_tone_key = hd2_tx_tone_key,
#endif
#if CONFIG_DTMF
	.tx_dtmf = tx_dtmf,
#endif
#endif
#if RFOUNDRY_NO_PCM
	.beep_tone = hd2_tone, .beep_lead_ms = 20
#endif
};
