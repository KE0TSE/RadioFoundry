// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The transmitter (docs/spec/hardware-hd2v3.md 7.16), at the levels of the radio's own table. FM voice with the channel's
// sub-audio while PTT is held. DMR voice while PTT is held, and the data that the user asked for: there the shared RF task
// (dmr_rfburst.h) runs the same key-up and key-down for every burst. With HD2_APRS_TX, an APRS packet (7.20).
//
// live means that the pins and the drive may be up. The guard timer's interrupt, a power off and every failure clear it and
// switch both off. Every step that raises something checks it with interrupts off, so
// nothing comes up again after a cut, wherever the radio task was.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"
#include "radio/power_trim.h"
#include "rf_link.h"
#if HD2_FM_TONES
#include "hrc_afsk.h"
#include "radio/radio.h"
#include "radio/sigtone.h"
#include "radio/radio_sm.h"	// RADIO_SUBTONE_TAIL_MS
#endif

#if HD2_TRANSMIT	// the whole file
#include "dmr/call/dmr_call.h"
#include "dmr_glue.h"
#if HD2_ROLES
#include "FreeRTOS.h"
#include "task.h"
#endif
#if !CONFIG_DMR
#error "HD2_TX=on needs CONFIG_DMR=y"
#endif

enum {
	// From before the first pin to the cut
	LIMIT_MS = 180000,
	LIMIT_DATA_MS = 30000,
	REST_MS = 3000,		// after a transmission, but
	REST_SENT_MS = 300,	// after one that PTT ended
	CHECK_MS = 250,	// between looks at the RF chip on air: its bus could be heard in the voice
	RELEASED_MS = 100,	// PTT up this long before a press counts
	// Read just before the key-up, so without the load of a transmission
	BATTERY_MIN_MV = 7000,
	BATTERY_LOW_MV = 7200,	// under it Mid and High are sent as Low
	DRIVE_MAX = HD2_POWER_TOP * 4095 / 100,	// the hard ceiling, 2129
	RAMP_STEPS = 60,
	// Stock's steps are 8 and 4 turns of a delay loop of unknown length. Ours: 3 ms up, 1.5 ms down
	UP_US = 50, DOWN_US = 25,
	BURST_UP_US = 8, BURST_DOWN_US = 5,	// a DMR burst's: 0.5 and 0.3 ms
	BURST_MAX_MS = 35,	// the PA in one burst: never less, and under a tick more
	WAKE_US = 200,		// for the RF task to start, and the pins
	SPREAD_US = 600,	// how much later than the shortest key-up others came on the bench
	LEAD_MAX = 35,		// 3.5 ms
	PTT_TAIL_MS = 1000,	// a DMR call may finish its superframe and its terminator after PTT, no longer
	// The guard: one timer that nothing else in this image starts, stops, reloads or takes the interrupt of. It ticks
	// from before the first pin to the end and counts every limit down itself. The RF task waits on TIMER_BOARD, the
	// glue stops TIMER_PA, and APRS's tones run on TIMER_PA (HRC_AFSK_TIMER in config.mk)
	GUARD_TIMER = TIMER_AFSK, GUARD_IRQ = IRQ_TIMER4,
	GUARD_US = 1000,
	// A packet's longest: 512 bytes of tones (aprs_int.h) at 1200 baud are 3,414 ms, flags before and after included.
	// Beside its own tones it gets time for the RF chip's set-up, the ramp, the core's 25 ms polls and the FIFO's end
	// FM voice after PTT, only for the roger beep or an end tone on air: so long for the core to start it (its key scan sees
	// the release later than the pin does), and so long for all of it. The core's longest is SIG_MAX_MS
	END_WAIT_MS = 150, END_TAIL_MS = 1200,
	// The DCS turn-off tail alone: the core's length and a little, from PTT and from its start
	TURN_MS = RADIO_SUBTONE_TAIL_MS + 100,
	PACKET_BITS = 4096, PACKET_BAUD = 1200, PACKET_SPARE_MS = 700,
};
#if HD2_APRS_TX
_Static_assert(HRC_AFSK_TIMER != GUARD_TIMER, "APRS's tones may not share the transmission's guard");
#endif
_Static_assert(DRIVE_MAX == 2129, "52 % of the DAC's range");

static const char *volatile cut_by;
static volatile bool live, was_cut, stopped;	// stopped: the radio is switching off, for good
static volatile uint32_t began_us, ended_us;
static volatile uint32_t limit_left, burst_left;	// the guard's ticks to the cut. burst_left applies to DMR alone
static enum { VOICE, BURSTS, PACKET, CONTINUOUS } kind;		// what the transmission is
static bool pressed_anew;	// PTT was released since start-up and since the last attempt
static bool up;			// PTT read as released
static uint32_t up_since, rest_from;
static uint32_t rest_ms, checked_at;	// rest_ms 0: none due
static uint32_t pad;		// channel B's pad as start-up found it
static const char sent[] = "sent";
static hd2_tx_diag_t last = { .result = "none" };

// The only writer of the PA drive besides board_rf_safe, and the ceiling
static __attribute__((noinline)) void pa_drive(uint32_t level)
{
	uint32_t s = hrc_irq_save();
	if (live)
		DAC_DATA_B = level > DRIVE_MAX ? DRIVE_MAX : level;
	hrc_irq_restore(s);
}

// Channel B and its pad. It holds 0 here: board_rf_safe or a finished ramp left it so
static __attribute__((noinline)) void pa_power(bool on)
{
	uint32_t s = hrc_irq_save();
	if (on && live) {
		DAC_PD_MODE_EN = 0;
		DAC_PD_CTRL &= ~DAC_B_OFF;
		IO_DIPLEX2 &= ~IO_DIPLEX2_DAC_B;
	} else {
		DAC_PD_CTRL |= DAC_B_OFF;
		IO_DIPLEX2 |= pad;	// as it was before our first use
	}
	hrc_irq_restore(s);
}

static bool raise(uint8_t pin, bool level)
{
	uint32_t s = hrc_irq_save();
	bool ok = live;
	if (ok)
		hrc_pin_out(pin, level);
	hrc_irq_restore(s);
	return ok;
}

// Drive and pins off at once, from anywhere. The RF chip is left for the radio task
static HRC_RAMFUNC void kill(void)
{
	uint32_t s = hrc_irq_save();
	if (live) {
		live = false;
		board_rf_safe();
		ended_us = hrc_micros();
	}
	hrc_irq_restore(s);
}

static void cut(const char *why)
{
	uint32_t s = hrc_irq_save();
	if (live) {
		cut_by = why;
		was_cut = true;
		kill();
	}
	hrc_irq_restore(s);
}

static void guard(void)
{
	hrc_timer_ack(GUARD_TIMER);
	if (burst_left && !--burst_left)
		cut("burst over 35 ms");
	if (limit_left && !--limit_left)
		cut("cut by timer");
	if (!live)
		hrc_timer_stop(GUARD_TIMER);
}

void hd2_tx_init(void)
{
	pad = IO_DIPLEX2 & IO_DIPLEX2_DAC_B;
	hrc_irq_register(GUARD_IRQ, guard);
	hrc_irq_enable(GUARD_IRQ, true);
}

void hd2_tx_power_off(void)
{
	stopped = true;
	kill();
}

bool hd2_tx_live(void)
{
	return live;
}

#if HD2_APRS_TX
static bool packet_lost;	// the packet ended before the core said so: its tones never count as sent
static bool packet_done;	// all its tones went out
static hd2_packet_diag_t packets = { .result = "none" };
#endif

#if HD2_FM_TONES
static bool toning;		// the modem sends a tone within voice
static bool bursting;		// or a generator's samples, an MDC-1200 burst
static bool mic_off;		// for it: the RF chip's deviation at 0, the microphone's switch shut
static bool voice_wide;
static uint16_t tone_hz[2];
static bool tail;		// PTT is up, and an end tone may still go out
static uint32_t tail_from;
static bool toned;		// a tone or a burst went out in it
static bool coded;		// this transmission sends DCS, so it ends with the turn-off tail
static bool turning;		// which is on the air
static uint32_t turn_from;
// The packets' amplitude at their standard level, 50 of 100. A pair shares it
enum { TONE_PEAK = 50 * HD2_APRS_AMP };

#if CONFIG_MDC
_Static_assert(MDC_FM_AMP <= TONE_PEAK, "an MDC-1200 burst is no louder than the packets");
#endif

static void tone_stop(void)
{
	if (toning || bursting)
		hrc_afsk.tx_stop();
	toning = bursting = false;
}
#endif

static bool begun;		// a DMR transmission has begun something, and the quiet after it wasn't seen yet

static void finish(const char *result)
{
	kill();
	if (kind == BURSTS)
		hd2_sound(HD2_SOUND_OFF);	// a start tone's: kill took the output's pins away. What still plays opens it again
	hrc_timer_stop(GUARD_TIMER);
	burst_left = 0;
	pa_power(false);
#if HD2_FM_TONES
	if (kind == VOICE) {
		tone_stop();
		hd2_packet_modem_off();
		mic_off = tail = toned = turning = false;	// the next tune writes the chip's own value back
	}
#endif
#if HD2_APRS_TX
	if (kind == PACKET) {
		hd2_packet_modem_off();
		packet_lost = result != sent;
		if (!packet_lost && !packet_done)
			result = "stopped";	// the core let go before the end: PTT, a key
		packets.sent += !packet_lost && packet_done;
		packets.refused += packet_lost && !last.keyed;
		packets.cut += packet_lost && last.keyed;
		packets.result = result;
		packets.ms = last.keyed ? (ended_us - began_us) / 1000u : 0;
	}
#endif
	last.result = result;
	last.ms = last.keyed ? (ended_us - began_us) / 1000u : 0;
	rest_ms = REST_MS;
	rest_from = hal_millis();
}

static void ramp(uint32_t level, bool rising, uint32_t step_us)
{
	// sin(pi/2 x i/60) x 32768
	static const uint16_t sine[RAMP_STEPS] = {
		0, 858, 1715, 2571, 3425, 4277, 5126, 5971, 6813, 7650, 8481, 9307, 10126, 10938, 11743, 12540,
		13328, 14107, 14876, 15636, 16384, 17121, 17847, 18560, 19261, 19948, 20622, 21281, 21926, 22556, 23170, 23769,
		24351, 24917, 25466, 25997, 26510, 27005, 27482, 27939, 28378, 28797, 29197, 29576, 29935, 30274, 30592, 30888,
		31164, 31419, 31651, 31863, 32052, 32219, 32365, 32488, 32588, 32667, 32723, 32757
	};
	if (rising)
		for (unsigned i = 0; i < RAMP_STEPS && live; ++i) {
			pa_drive(level * sine[i] >> 15);
			hal_delay_us(step_us);
		}
	else
		for (unsigned i = RAMP_STEPS; i-- && live;) {
			pa_drive(level * sine[i] >> 15);
			hal_delay_us(step_us);
		}
	pa_drive(rising ? level : 0);
}

// Why not, or NULL. Nothing is touched yet
static const char *refusal(uint32_t hz, const char *mode, bool by_user, bool fresh)
{
	if (stopped || live)
		return "busy";
	if (mode != NULL)
		return mode;
	if (!by_user && (hrc_pin_read(HD2_PTT) || !fresh))
		return "no fresh PTT";
	if (hal_millis() - rest_from < rest_ms)
		return "wait";
	if (!(hz > 144000000u && hz < 148000000u) && !(hz > 420000000u && hz < 450000000u))
		return "band";
	if (last.drive == 0 || last.drive > DRIVE_MAX)
		return "no level";
	return hd2_rf_ok() ? NULL : "RF chip";
}

#ifndef HD2_FM_BENCH
// Trial 2 additions in whole percentage points after factory interpolation.
// Keep the factory curve, including the spacing between levels, on both modes.
static uint32_t adjusted_power(uint32_t hz, uint8_t level, uint32_t factory)
{
	static const uint8_t add[][HD2_LEVELS] = {
		{1, 1, 1, 1}, // VHF, half watt through High
		{1, 1, 1, 1}  // UHF
	};
	static const uint8_t ceiling[HD2_LEVELS] = {20, 22, 40, HD2_POWER_TOP};
	if (!factory || level >= HD2_LEVELS || hd2_cal.levels_ok != (1u << HD2_LEVELS) - 1)
		return factory;
	unsigned step = add[hz >= 420000000u][level];
	uint32_t drive = factory + 100u * step;
	if (step > 1 || drive > 100u * ceiling[level] ||
	    (level < HD2_HIGH && drive >= hd2_cal_power(hz, level + 1)))
		return factory;
	return drive;
}

#if CONFIG_POWER_TRIM
static int8_t trim[2];	// VHF, UHF, per cent of the drive

void hd2_tx_power_trim(int8_t vhf_pct, int8_t uhf_pct)
{
	trim[0] = power_trim_clamp(vhf_pct);
	trim[1] = power_trim_clamp(uhf_pct);
}

// The user's trim, the same share of every level, so the levels keep their order. A limit can make two of them equal, never
// swap them. Up: held to the hard ceiling, and only with a good battery and the whole factory table. Down: not under the
// factory's half watt
static uint32_t trimmed_power(uint32_t hz, uint32_t drive, bool strong)
{
	int32_t pct = trim[hz >= 420000000u];
	uint32_t least = hd2_cal_power(hz, HD2_HALF_WATT), top = 100u * HD2_POWER_TOP;
	if (!drive || !pct || !least)
		return drive;
	uint32_t want = drive * (uint32_t)(100 + pct) / 100u;
	if (pct > 0) {
		if (!strong || hd2_cal.levels_ok != (1u << HD2_LEVELS) - 1)
			return drive;
		return want > top ? top : want;
	}
	if (least > drive)
		least = drive;	// an incomplete table: a trim down never raises
	return want < least ? least : want;
}
#endif
#endif

// The checks and the start of the guard. False: refused, nothing touched. by_user: without a press of PTT
static bool attempt(uint32_t hz, uint8_t level, const char *mode, bool by_user, uint8_t what, uint32_t limit_ms)
{
	bool fresh = pressed_anew;
	if (!by_user)
		pressed_anew = false;	// whatever comes of it, the next one takes a new press
	uint32_t battery = hd2_battery_now_mv();
	bool held = battery < BATTERY_LOW_MV && level > HD2_LOW;
	last = (hd2_tx_diag_t){ .hz = hz, .count = last.count, .blocked = last.blocked, .level = held ? HD2_LOW : level, .held = held };
	last.before_mv = (uint16_t)battery;
	uint32_t percent = hd2_cal_power(hz, last.level);
#ifdef HD2_FM_BENCH
	if (what == VOICE && battery >= BATTERY_LOW_MV)
		percent = hd2_cal_fm_bench(hz, last.level);
#else
	if (battery >= BATTERY_LOW_MV)
		percent = adjusted_power(hz, last.level, percent);
#if CONFIG_POWER_TRIM
	percent = trimmed_power(hz, percent, battery >= BATTERY_LOW_MV);
#endif
#endif
	last.percent100 = (uint16_t)percent;
	last.drive = (uint16_t)(last.percent100 * 4095u / 10000u);
	last.result = refusal(hz, mode, by_user, fresh);
	if (last.result == NULL && battery < BATTERY_MIN_MV)
		last.result = "battery";
	if (last.result != NULL)
		return false;

#if CONFIG_BT_AUDIO
	hd2_bt_mic_off();	// whatever comes: only voice opens it, below
#endif
	// The guard runs from here, before anything is up
	was_cut = false;
	kind = what;
#if HD2_APRS_TX
	if (what != PACKET)
		packet_lost = false;	// or a burst within voice would look busy for ever
#endif
	burst_left = 0;
	limit_left = limit_ms;
	live = true;
	hrc_timer_periodic(GUARD_TIMER, GUARD_US);
	return true;
}

// FM voice, or with no voice given a packet, which has passed its own checks
static bool key_up(uint32_t hz, const hd2_voice_t *voice)
{
#if CONFIG_APRS_RX
	hd2_listen_pause();
#endif
	// 7.16 steps 1 and 2: the receiver off, the RF chip on the frequency and transmitting
	hd2_carrier_t rf;
#if HD2_APRS_TX
	if (!voice) {
		hd2_audio_poll();	// the speaker off, now that a transmission is on
		hd2_packet_modem_on(hz);
		rf = hd2_rf_packet(hz, hd2_cal.mic.gain, &last.driver);
	} else
#endif
	{
#if CONFIG_BT_AUDIO
		hd2_bt_talk();
#endif
#if HD2_FM_TONES
		// The modem stands ready for a tone from the start, silent: the DACs' power can't be changed under the drive. The
		// microphone goes to the RF chip directly and doesn't pass it
		hd2_audio_poll();
		hd2_packet_modem_on(hz);
		voice_wide = voice->bw == AT1846S_BW_25K;
		coded = CONFIG_SUBTONE && (voice->tone == AT1846S_TONE_DCS || voice->tone == AT1846S_TONE_DCS_INV);
#endif
		rf = hd2_rf_carrier(hz, voice, &last.driver);
	}
	if (rf != HD2_CARRIER_ON) {
		finish(rf == HD2_CARRIER_DRIVER ? "driver" : rf == HD2_CARRIER_SPEAKER ? "speaker on" : "RF chip failed");
		was_cut = false;
		return false;
	}
	pa_power(true);
	// 3 and 4
	began_us = hrc_micros();
	last.keyed = raise(HD2_PA_EN, true) && raise(HD2_UHF, hz >= 400000000u) && raise(HD2_TX_ON, true);
	// 5
	if (last.keyed)
		ramp(last.drive, true, UP_US);
	bool ok = live && hd2_rf_transmitting(&last.control) && hd2_rf_voice_words(last.words);
	if (!ok || !live) {
		finish(was_cut ? "cut in key-up" : "RF chip failed");
		was_cut = false;
		return false;
	}
	checked_at = hal_millis();
	last.count++;
	last.result = "on air";
	return true;
}

bool hd2_tx_start(uint32_t hz, uint8_t level, const hd2_voice_t *voice)
{
	return attempt(hz, level, NULL, false, VOICE, LIMIT_MS) && key_up(hz, voice);
}

#if HD2_FM_TONES
static bool voice_live(void)
{
	return live && kind == VOICE && last.keyed;
}

// The microphone out of a voice transmission, or back exactly as it was keyed. One register write and one switch: the carrier,
// the drive, the pins and the sub-audio stay
static void voice_mic(bool on)
{
	if (on != mic_off)
		return;
	bool ok;
	if (on) {
		ok = hrc_pin_read(HD2_SPEAKER_AMP) && hrc_pin_read(HD2_ACCESSORY_AMP) && raise(HD2_FM_AUDIO, true) &&
		     hd2_rf_voice_deviation(true);
	} else {
		ok = hd2_rf_voice_deviation(false);
		hrc_pin_out(HD2_FM_AUDIO, false);
	}
	mic_off = !on;
	if (!ok)
		cut("RF chip failed");
}

// Settings > FM roger beep, or an end tone set to go on air. Both are off until the user sets them
static bool end_tone_set(void)
{
	radio_settings_t s;
	radio_get_settings(&s);
#if CONFIG_SIG_TONES
	if (s.sig_fm[SIG_EV_END] != SIG_OUT_DEFAULT)
		return sig_out_air(s.sig_fm[SIG_EV_END], SIG_EV_END);
#endif
	return CONFIG_FM_TX_TONES && s.roger_beep;
}

// PTT is up. True: the carrier may stay for the end tone, with the microphone and any tone of before off
static bool tail_begin(void)
{
	if (tail)
		return true;
#if CONFIG_MDC
	bool id = radio_mdc_tail();
#else
	bool id = false;
#endif
	if (!coded && !id && !end_tone_set())
		return false;
	if (!bursting)
		tone_stop();	// a burst that plays may finish
	voice_mic(false);
	tail = true;
	toned = bursting;
	tail_from = hal_millis();
	return live;
}

// The poll's look at PTT in FM voice. True: the transmission ends now
static bool voice_over(bool released)
{
	if (!released) {
		if (tail) {	// pressed again before the end: it goes on
			tail = false;
			if (!toning && !bursting && !turning)
				voice_mic(true);
		}
		return false;
	}
	if (!tail)
		return !tail_begin();
	uint32_t now = hal_millis();
	if (turning && now - turn_from >= TURN_MS)
		return true;
	return now - tail_from >= (uint32_t)(toning || bursting || (turning && toned) ? END_TAIL_MS : turning ? TURN_MS : END_WAIT_MS);
}

bool hd2_tx_tone_ready(bool *wide)
{
	*wide = voice_wide;
	return voice_live() && mic_off;
}

bool hd2_tx_tone(uint16_t hz, uint16_t hz2)
{
	if (!voice_live())
		return false;	// after a cut the end of the transmission stops the tone
	bool released = hrc_pin_read(HD2_PTT);
	if (!hz) {
		if (bursting)
			return true;	// the core ends a burst with hd2_tx_burst_stop
		tone_stop();
		if (!released && !tail)
			voice_mic(true);
		return live;
	}
	if (bursting || turning || (released && !tail_begin()))
		return false;
	voice_mic(false);
	tone_hz[0] = hz;
	tone_hz[1] = hz2;
	toning = live && hrc_afsk_tone(hz, hz2, TONE_PEAK);
	toned = toned || (tail && toning);
	if (!toning && !tail)
		voice_mic(true);
	return toning;
}

// The core's end of an FM transmission with DCS: the tail's tone with the carrier still up, the microphone off since PTT. Keys nothing
bool hd2_tx_tail(bool on)
{
	if (!on) {
		if (turning && voice_live() && !hd2_rf_voice_tail(false))
			cut("RF chip failed");
		turning = false;
		if (voice_live() && !hrc_pin_read(HD2_PTT) && !tail)
			voice_mic(true);
		return true;
	}
	if (!voice_live() || !coded || toning || bursting || turning || !hrc_pin_read(HD2_PTT) || !tail_begin())
		return false;
	turning = true;
	turn_from = hal_millis();
	if (!hd2_rf_voice_tail(true))
		cut("RF chip failed");
	return live;
}

bool hd2_tx_burst(uint16_t (*gen)(int16_t *out, uint16_t n, void *ctx), void *ctx)
{
	if (!voice_live() || toning || bursting || turning || (hrc_pin_read(HD2_PTT) && !tail_begin()))
		return false;
	voice_mic(false);
	bursting = live && hrc_afsk.tx_gen_start(gen, ctx);
	toned = toned || (tail && bursting);
	if (!bursting && !tail)
		voice_mic(true);
	return bursting;
}

bool hd2_tx_burst_stop(void)
{
	if (!bursting)
		return false;
	tone_stop();
	if (live && !hrc_pin_read(HD2_PTT) && !tail)
		voice_mic(true);
	return true;
}

bool hd2_tx_tone_key(bool down)
{
	return voice_live() && toning && hrc_afsk_tone(tone_hz[0], tone_hz[1], down ? TONE_PEAK : 0);
}
#endif

#if HD2_APRS_TX
// 7.20. The one way to key without a press of PTT in FM: a packet of a known length, from the core's APRS job alone
// (hal_afsk_t.tx_key). The microphone stays off, and the limit is this packet's own
bool hd2_tx_start_packet(uint32_t hz, uint8_t level, uint16_t nbits, const char *mode)
{
	packet_lost = packet_done = false;
	if (mode == NULL && (nbits == 0 || nbits > PACKET_BITS))
		mode = "length";
	if (mode == NULL && !hrc_pin_read(HD2_PTT))
		mode = "PTT down";
	uint32_t tones_ms = nbits * 1000u / PACKET_BAUD + 1;
	bool ok = attempt(hz, level, mode, true, PACKET, tones_ms + PACKET_SPARE_MS);
	packets.tones_ms = (uint16_t)tones_ms;
	if (!ok) {
		packets.refused++;
		packets.result = last.result;
		packets.ms = 0;
		return false;
	}
	packets.result = "on air";
	return key_up(hz, NULL);
}

bool hd2_tx_packet_ready(void)
{
	return !stopped && !live && hrc_pin_read(HD2_PTT) && hal_millis() - rest_from >= rest_ms && hd2_rf_ok();
}

bool hd2_tx_packet_live(void)
{
	return live && kind == PACKET && last.keyed;
}

bool hd2_tx_packet_lost(void)
{
	return packet_lost || (kind == PACKET && was_cut);
}

void hd2_tx_packet_done(void)
{
	packet_done = hd2_tx_packet_live();
}

void hd2_tx_packet_diag(hd2_packet_diag_t *d)
{
	*d = packets;
}
#endif

static bool sending;			// the modem owns the transmitter
static bool role;			// for a hotspot or repeater
static bool brief;			// for the trunking engine: its next list may be due at once
static bool hot;			// for the emergency's open microphone, whose end counts as PTT's
static volatile bool burst;		// its PA is up, or going up
static uint32_t bursts_before, late_before;
static bool by_user_now;		// the bursts are the user's data, so PTT doesn't end them
static uint8_t lead;			// kept for all: the RF task learns the modem's timing at one lead. It only grows
static uint32_t slowest;		// the longest key-up measured, us
static bool talk_due;			// the headset's microphone opens at the next begin
static bool listening, quiet;		// the RF chip has its receive values back. No burst at the last look

// RF task. The lead has the ramp done at the first symbol
static void burst_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)at;
	(void)wait;
	if (!live)
		return;
	if (!hrc_pin_read(HD2_SPEAKER_AMP) || !hrc_pin_read(HD2_ACCESSORY_AMP) || (CONFIG_BT_AUDIO && hrc_pin_read(HD2_BT_SPEAKER))) {
		cut("speaker on");
		return;
	}
	if (!hd2_rf_burst_on()) {
		cut("RF chip failed");
		return;
	}
	burst = true;
	burst_left = kind == CONTINUOUS ? 0 : BURST_MAX_MS + 1;	// the first tick may come at once
	if (raise(HD2_PA_EN, true) && raise(HD2_UHF, last.hz >= 400000000u) && raise(HD2_TX_ON, true))
		ramp(last.drive, true, BURST_UP_US);
}

static void burst_off(hrc_rfburst_wait_fn wait)
{
	(void)wait;
	ramp(last.drive, false, BURST_DOWN_US);
	uint32_t s = hrc_irq_save();
	if (live) {
		hrc_pin_write(HD2_TX_ON, false);
		hrc_pin_write(HD2_PA_EN, false);
	}
	burst = false;
	burst_left = 0;
	hrc_irq_restore(s);
	// Once a transmission: does the chip still hold its transmit state
	if (live && !last.keyed) {
		last.keyed = true;
		if (!hd2_rf_transmitting(&last.control))
			cut("RF chip lost");
	}
	if (live && !hd2_rf_burst_off())
		cut("RF chip failed");
}

const hrc_rfburst_board_t hd2_burst = { .on = burst_on, .off = burst_off };

// The radio task looks here every 10 ms or so. While a repeater is waited for, no burst is due and the receiver gets its values
static void listen(bool on)
{
	if (on != listening && !hd2_rf_dmr_listen(on))
		cut("RF chip failed");
	listening = on;
	quiet = false;
	begun = !on;
}

static void look_for_quiet(void)
{
	bool none = !burst && !hrc_dmr_tx_active();
	if (none && quiet && !listening)	// twice: the RF task has long ended the last burst
		listen(true);
	else
		quiet = none;
}

// The core plays the start tone after the key-up here and before it begins (CAP_BEEP_NOT_ON_AIR), at PTT, again after a busy
// channel and once a repeater was woken. The headset's microphone stays shut meanwhile
bool hd2_tx_permit_hold(void)
{
	bool hold = live && sending && kind == BURSTS && !role && !by_user_now && !begun && !burst && !hrc_pin_read(HD2_PTT) &&
		    dmr_call_view()->phase == DMR_CALL_PHASE_TX_PERMIT;
#if CONFIG_BT_AUDIO
	if (hold && !talk_due) {
		hd2_bt_mic_off();
		talk_due = true;
	}
#endif
	return hold;
}

bool hd2_tx_may_begin(bool by_user)
{
	bool ptt = !hrc_pin_read(HD2_PTT);
	if (!live || !sending || kind != BURSTS || !(ptt || by_user))
		return false;
	by_user_now = by_user && !ptt;
	begun = true;
	hd2_audio_poll();	// the start tone's output shut, a slot or more ahead of the first burst
	listen(false);
#if CONFIG_BT_AUDIO
	if (talk_due && !by_user_now)
		hd2_bt_talk();
	talk_due = false;
#endif
	return live;
}

#if HD2_AIR_TX
bool hd2_tx_air_ready(void)
{
	return live && sending && kind == CONTINUOUS && !hrc_pin_read(HD2_PTT);
}
#endif

static bool bursts_up(uint32_t hz, bool by_user);

bool hd2_tx_start_dmr(uint32_t hz, uint8_t level, uint32_t own_id, bool by_user)
{
#if HD2_AIR_TX
	if (hd2_air_opened()) {
		// Continuous voice uses the selected power and voice guard. Never inherit a data exemption.
		by_user = false;
		if (!attempt(hz, level, hd2_air_allowed() ? NULL : "mode", false, CONTINUOUS, LIMIT_MS))
			return false;
	} else
#endif
	{
		if (!by_user && hrc_pin_read(HD2_PTT)) {	// the core by itself: an answer, a probe. Leaves the last attempt on the screen
			++last.blocked;
			return false;
		}
		bool mic = hd2_dmr_hot_mic();
		if (!attempt(hz, level, own_id ? NULL : "no DMR ID", by_user, BURSTS, by_user && !mic ? LIMIT_DATA_MS : LIMIT_MS))
			return false;
		hot = mic;
		brief = hd2_dmr_trunk();
	}
	return bursts_up(hz, by_user);
}

static bool bursts_up(uint32_t hz, bool by_user)
{
	hd2_audio_poll();	// the speaker off, now that a transmission is on
#if CONFIG_BT_AUDIO
	talk_due = !by_user && kind == BURSTS;	// after the start tone
	if (!by_user && kind == CONTINUOUS)
		hd2_bt_talk();
#endif
	uint8_t gain = hd2_cal.mic.gain;
	uint32_t write_us = 0;
	hd2_carrier_t rf = hd2_rf_dmr_begin(hz, gain, &last.driver, &write_us);
	uint32_t key_up = HD2_BURST_WRITES * write_us + RAMP_STEPS * BURST_UP_US * 5 / 4 + WAKE_US + SPREAD_US;
	uint8_t need = hrc_rfburst_lead(key_up > slowest ? key_up : slowest);
	if (rf != HD2_CARRIER_ON || !live || hrc_rfburst_lead(key_up) > LEAD_MAX) {
		finish(rf == HD2_CARRIER_DRIVER ? "driver" : rf == HD2_CARRIER_SPEAKER ? "speaker on" :
		       rf == HD2_CARRIER_ON && live ? "RF bus slow" : "RF chip failed");
		was_cut = false;
		return false;
	}
	lead = need > LEAD_MAX ? LEAD_MAX : need > lead ? need : lead;
	last.lead = lead;
	last.write_us = (uint16_t)write_us;
	hd2_dmr_levels(hz, lead);
	pa_power(true);
	hrc_rfburst_stats_t st;
	hrc_rfburst_stats(&st);
	bursts_before = st.bursts;
	late_before = st.late;
	began_us = hrc_micros();
	sending = true;
	by_user_now = by_user;
	listening = quiet = begun = false;
	last.count++;
	last.result = "on air";
	hrc_rfburst_arm();
	return true;
}

static bool stop_dmr(void)
{
	bool cut_short = was_cut;
	if (hrc_dmr_tx_active())
		hrc_dmr_tx_drop();
	hrc_rfburst_disarm();	// waits for the burst that is on
	cut_short |= was_cut;
	was_cut = false;
	last.keyed = true;	// for the length
	finish(cut_short ? cut_by : sent);
	burst = false;
	if (!cut_short)
		rest_ms = role || brief ? 0 : REST_SENT_MS;
	hd2_dmr_levels(0, 0);
	sending = role = brief = hot = false;
	hrc_rfburst_stats_t st;
	hrc_rfburst_stats(&st);
	if (st.up_max_us + 100 > slowest)
		slowest = st.up_max_us + 100;	// the next transmission's lead covers it
	return !cut_short;
}

#if HD2_ROLES
enum { ROLE_WAIT_MS = 2, ROLE_TRIES = 25, ROLE_QUIET_MS = 100 };
static volatile bool armed, wanted, closing;
static uint32_t role_hz;
static uint8_t role_level;
static TaskHandle_t radio_task;
static volatile uint32_t claimed_at;	// or last seen sending

bool hd2_tx_arm(uint32_t hz, uint8_t level)
{
	if (stopped || !hd2_rf_ok() || !hd2_cal_power(hz, level) ||
	    (!(hz > 144000000u && hz < 148000000u) && !(hz > 420000000u && hz < 450000000u)))
		return false;
	radio_task = xTaskGetCurrentTaskHandle();
	role_hz = hz;
	role_level = level;
	wanted = closing = false;
	armed = true;
	return true;
}

void hd2_tx_disarm(void)
{
	armed = wanted = false;
}

bool hd2_tx_armed(void)
{
	return armed;
}

bool hd2_tx_role_wanted(void)
{
	return wanted && armed && !live;
}

// Only while armed: who arms is the core's repeater role or hotspot (radio_full.c). By itself, so with no PTT to wait for or
// to end it: the modem's end does, or the 3 minutes
bool hd2_tx_role_start(void)
{
	wanted = false;
	if (!armed || !attempt(role_hz, role_level, NULL, true, BURSTS, LIMIT_MS))
		return false;
	role = true;
	claimed_at = hal_millis();
	if (bursts_up(role_hz, true))
		return true;
	role = false;
	return false;
}

bool hd2_tx_role_live(void)
{
	return live && sending && role;
}

// The hotspot runs in the cable's task, and only the radio task may touch the RF chip: ask it, and wait for it a few ms
bool hd2_tx_role_begin(void)
{
	for (unsigned i = 0; i < ROLE_TRIES && armed; ++i) {
		uint32_t s = hrc_irq_save();
		bool ok = hd2_tx_role_live() && !closing;
		if (ok)
			claimed_at = hal_millis();
		else
			wanted = !live;
		hrc_irq_restore(s);
		if (ok)
			return true;
		if (xTaskGetCurrentTaskHandle() == radio_task) {
			if (live || !hd2_role_start())
				break;
		} else {
			hal_delay_ms(ROLE_WAIT_MS);
		}
	}
	wanted = false;
	return false;
}

bool hd2_tx_role_over(void)
{
	uint32_t s = hrc_irq_save();
	if (burst || hrc_dmr_tx_active())
		claimed_at = hal_millis();
	bool over = hd2_tx_role_live() && hal_millis() - claimed_at >= ROLE_QUIET_MS;
	closing = over;
	hrc_irq_restore(s);
	return over;
}
#endif

bool hd2_tx_stop_dmr(void)
{
	return sending && stop_dmr();
}

void hd2_tx_stop(void)
{
	if (sending) {
		stop_dmr();
		return;
	}
	if (was_cut) {
		was_cut = false;
		finish(cut_by);
		return;
	}
	if (!live)
		return;
	ramp(last.drive, false, DOWN_US);
	uint32_t s = hrc_irq_save();
	if (live) {
		hrc_pin_write(HD2_TX_ON, false);
		hrc_pin_write(HD2_PA_EN, false);
	}
	hrc_irq_restore(s);
	bool cut_short = was_cut;
	was_cut = false;
	finish(cut_short ? cut_by : sent);
	if (!cut_short)
		rest_ms = REST_SENT_MS;
}

// Every 10 ms or so. True: the transmission is over and the RF chip wants its receive set-up
bool hd2_tx_poll(void)
{
	uint32_t now = hal_millis();
	bool released = hrc_pin_read(HD2_PTT);
	if (!released)
		up = false;
	else if (!up) {
		up = true;
		up_since = now;
	} else if (now - up_since >= RELEASED_MS && !live) {
		pressed_anew = true;
	}
	if (live && sending) {	// the modem's stack ends the call after PTT
		if (kind == BURSTS && !role)
			look_for_quiet();
		if (hot && by_user_now && !hd2_dmr_hot_mic()) {	// closed: the call may end in order, as after PTT
			by_user_now = false;
			up_since = now;
		}
		if (live && released && !by_user_now && now - up_since >= PTT_TAIL_MS)
			cut("PTT up");
		if (live)
			return false;
	}
#if HD2_FM_TONES
	bool over = live && kind == VOICE && voice_over(released);
#else
	bool over = live && kind == VOICE && released;
#endif
	if (was_cut || over) {	// a packet ends with its tones
		hd2_tx_stop();
		return true;
	}
	if (!live || now - checked_at + 1 <= CHECK_MS)
		return false;
	checked_at = now;
	if (!hd2_rf_transmitting(&last.control)) {
		finish("RF chip lost");
		return true;
	}
	// Only FM reaches this check. One sample for comparison, never a drive input.
	if (live && !last.fm_mv) {
		uint16_t mv = (uint16_t)hd2_battery_now_mv();
		if (live)
			last.fm_mv = mv;
	}
	return false;
}

void hd2_tx_diag(hd2_tx_diag_t *d)
{
	*d = last;
	hrc_rfburst_stats_t st;
	hrc_rfburst_stats(&st);
	d->bursts = last.lead ? st.bursts - bursts_before : 0;
	d->up_min = st.up_min_us;
	d->up_max = st.up_max_us;
	d->late = last.lead ? st.late - late_before : 0;
}

void hd2_tx_diag_reset(void)
{
	last.count = last.blocked = 0;
#if HD2_APRS_TX
	packets.sent = packets.refused = packets.cut = 0;
#endif
}
#endif
