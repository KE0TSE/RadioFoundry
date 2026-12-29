// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The transmitter (docs/spec/hardware-hd2v3.md 7.16, HANDOFF.md), at the radio's own 0.5 W level while PTT is held. With
// HD2_TX=carrier an unmodulated carrier, 2 s at most. With HD2_TX=fm FM voice with the channel's sub-audio, 30 s at most.
// HD2_TX=dmr adds DMR voice: the shared RF task (dmr_rfburst.h) runs the same key-up and key-down for every burst. No data or tone
// calls.
//
// live means that the pins and the drive may be up. The limit timer's interrupt, a power off and every failure clear it and
// switch both off. Every step that raises something checks it with interrupts off, so
// nothing comes up again after a cut, wherever the radio task was.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"
#include "rf_link.h"

#if HD2_TX_CARRIER	// the whole file
#if HD2_TX_DMR
#include "dmr_glue.h"
#endif
#if !CONFIG_DMR
#error "HD2_TX=carrier needs CONFIG_DMR=y: an FM only build uses TIMER_BOARD for its beeps"
#endif

enum {
	LIMIT_US = HD2_TX_FM ? 30000000 : 2000000,	// from before the first pin to the cut
	REST_MS = 3000,		// after a transmission, but
	REST_SENT_MS = HD2_TX_FM ? 300 : REST_MS,	// after one that PTT ended
	CHECK_MS = HD2_TX_FM ? 250 : 0,	// between looks at the RF chip on air: its bus could be heard in the voice
	RELEASED_MS = 100,	// PTT up this long before a press counts
	BATTERY_MIN_MV = 7000,
	DRIVE_MAX = 20 * 4095 / 100,	// the hard ceiling of this build, 819
	RAMP_STEPS = 60,
	// Stock's steps are 8 and 4 turns of a delay loop of unknown length. Ours: 3 ms up, 1.5 ms down
	UP_US = 50, DOWN_US = 25,
	BURST_UP_US = 8, BURST_DOWN_US = 5,	// a DMR burst's: 0.5 and 0.3 ms
	BURST_MAX_US = 35000,	// the PA in one burst, by its own timer
	WAKE_US = 200,		// for the RF task to start, and the pins
	PTT_TAIL_MS = 1000,	// a DMR call may finish its superframe and its terminator after PTT, no longer
#if HD2_TX_DMR
	LIMIT_TIMER = TIMER_AFSK, LIMIT_IRQ = IRQ_TIMER4,	// the RF task waits on TIMER_BOARD. No APRS in this build
#else
	LIMIT_TIMER = TIMER_BOARD, LIMIT_IRQ = IRQ_TIMER5,
#endif
};
#define CUT (HD2_TX_FM ? "cut at 30 s" : "cut at 2 s")
_Static_assert(DRIVE_MAX == 819, "20 % of the DAC's range");

static const char *volatile cut_by;
static volatile bool live, was_cut, stopped;	// stopped: the radio is switching off, for good
static volatile uint32_t began_us, ended_us;
static bool pressed_anew;	// PTT was released since start-up and since the last attempt
static bool up;			// PTT read as released
static uint32_t up_since, rest_from;
static uint32_t rest_ms, checked_at;	// rest_ms 0: none due
static uint32_t pad;		// channel B's pad as start-up found it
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

static void limit(void)
{
	hrc_timer_stop(LIMIT_TIMER);	// acks it too
	cut(CUT);
}

#if HD2_TX_DMR
static void burst_limit(void);
#endif

void hd2_tx_init(void)
{
	pad = IO_DIPLEX2 & IO_DIPLEX2_DAC_B;
	hrc_irq_register(LIMIT_IRQ, limit);
	hrc_irq_enable(LIMIT_IRQ, true);
#if HD2_TX_DMR
	// The glue arms this timer only for a board without burst sequences
	hrc_irq_register(IRQ_TIMER3, burst_limit);
	hrc_irq_enable(IRQ_TIMER3, true);
#endif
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

static void finish(const char *result)
{
	kill();
	hrc_timer_stop(LIMIT_TIMER);
	pa_power(false);
	last.result = result;
	last.ms = last.keyed ? (uint16_t)((ended_us - began_us) / 1000u) : 0;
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
static const char *refusal(uint32_t hz, const char *mode, bool fresh)
{
	if (stopped || live)
		return "busy";
	if (mode != NULL)
		return mode;
	if (hrc_pin_read(HD2_PTT) || !fresh)
		return "no fresh PTT";
	if (hal_millis() - rest_from < rest_ms)
		return "wait";
	if (!(hz > 144000000u && hz < 148000000u) && !(hz > 420000000u && hz < 450000000u))
		return "band";
	if (hd2_battery_now_mv() < BATTERY_MIN_MV)
		return "battery";
	if (last.drive == 0 || last.drive > DRIVE_MAX)
		return "no level";
	return hd2_rf_ok() ? NULL : "RF chip";
}

// The checks and the start of the limit. False: refused, nothing touched
static bool attempt(uint32_t hz, const char *mode)
{
	bool fresh = pressed_anew;
	pressed_anew = false;	// whatever comes of it, the next one takes a new press
	uint32_t count = last.count;
	last = (hd2_tx_diag_t){ .hz = hz, .count = count };
	last.percent100 = hd2_cal_half_watt(hz);
	last.drive = (uint16_t)(last.percent100 * 4095u / 10000u);
	last.result = refusal(hz, mode, fresh);
	if (last.result != NULL)
		return false;

	// The limit runs from here, before anything is up
	was_cut = false;
	live = true;
	hrc_timer_oneshot(LIMIT_TIMER, LIMIT_US);
	return true;
}

bool hd2_tx_start(uint32_t hz, bool fm, const hd2_voice_t *voice)
{
	if (!attempt(hz, fm ? NULL : "not FM"))
		return false;
	// 7.16 steps 1 and 2: the receiver off, the RF chip on the frequency and transmitting
	hd2_carrier_t rf = hd2_rf_carrier(hz, voice, &last.driver);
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
	bool ok = live && hd2_rf_transmitting(&last.control);
#if HD2_TX_FM
	ok = ok && hd2_rf_voice_words(last.words);
#endif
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

#if HD2_TX_DMR
static bool sending;			// the transmission is DMR
static volatile bool burst;		// its PA is up, or going up
static uint32_t bursts_before, late_before;
static uint8_t lead;			// kept for all: the RF task learns the modem's timing at one lead

static void burst_limit(void)
{
	hrc_timer_stop(TIMER_PA);
	if (burst)
		cut("burst over 35 ms");
}

// RF task. The lead has the ramp done at the first symbol
static void burst_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)at;
	(void)wait;
	if (!live)
		return;
	if (!hd2_rf_burst_on()) {
		cut("RF chip failed");
		return;
	}
	burst = true;
	hrc_timer_oneshot(TIMER_PA, BURST_MAX_US);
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
	hrc_irq_restore(s);
	hrc_timer_stop(TIMER_PA);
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

bool hd2_tx_may_begin(void)
{
	return live && sending && !hrc_pin_read(HD2_PTT);
}

bool hd2_tx_start_dmr(uint32_t hz, uint32_t own_id)
{
	if (!attempt(hz, own_id ? NULL : "no DMR ID"))
		return false;
	hd2_audio_poll();	// the speaker off, now that a transmission is on
	uint8_t gain = hd2_cal.mic.gain;
	uint32_t write_us = 0;
	hd2_carrier_t rf = hd2_rf_dmr_begin(hz, gain, &last.driver, &write_us);
	uint32_t key_up = HD2_BURST_WRITES * write_us + RAMP_STEPS * BURST_UP_US * 5 / 4 + WAKE_US;
	uint8_t need = hrc_rfburst_lead(key_up);
	if (rf != HD2_CARRIER_ON || !live || need > 63) {
		finish(rf == HD2_CARRIER_DRIVER ? "driver" : rf == HD2_CARRIER_SPEAKER ? "speaker on" :
		       rf == HD2_CARRIER_ON && live ? "RF bus slow" : "RF chip failed");
		was_cut = false;
		return false;
	}
	lead = need > lead ? need : lead;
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
	last.count++;
	last.result = "on air";
	hrc_rfburst_arm();
	return true;
}

static void stop_dmr(void)
{
	bool cut_short = was_cut;
	if (hrc_dmr_tx_active())
		hrc_dmr_tx_drop();
	hrc_rfburst_disarm();	// waits for the burst that is on
	cut_short |= was_cut;
	was_cut = false;
	last.keyed = true;	// for the length
	finish(cut_short ? cut_by : "sent");
	hrc_timer_stop(TIMER_PA);
	burst = false;
	if (!cut_short)
		rest_ms = REST_SENT_MS;
	hd2_dmr_levels(0, 0);
	sending = false;
}
#endif

void hd2_tx_stop(void)
{
#if HD2_TX_DMR
	if (sending) {
		stop_dmr();
		return;
	}
#endif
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
	finish(cut_short ? cut_by : "sent");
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
#if HD2_TX_DMR
	if (live && sending) {	// the modem's stack ends the call after PTT
		if (released && now - up_since >= PTT_TAIL_MS)
			cut("PTT up");
		else
			return false;
	}
#endif
	if (was_cut || (live && released)) {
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
	return false;
}

void hd2_tx_diag(hd2_tx_diag_t *d)
{
	*d = last;
#if HD2_TX_DMR
	hrc_rfburst_stats_t st;
	hrc_rfburst_stats(&st);
	d->bursts = last.lead ? st.bursts - bursts_before : 0;
	d->up_min = st.up_min_us;
	d->up_max = st.up_max_us;
	d->late = last.lead ? st.late - late_before : 0;
#endif
}

void hd2_tx_diag_reset(void)
{
	last.count = 0;
}
#endif
