// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

// HD2 single-frequency bench adapter, included only in board.c.
#if HD2_MULTI_LEVEL
#include "fm_levels.h"
static const hd2_fm_cal_t *active_profile;
#elif HD2_TEST15
// Uncalibrated bench trial, not a wattage. HD2 handbook ch. 9 gives
// the Extra Low DAC value. The smaller listed driver setting is a
// hypothesis. Retain the existing C7000 FM defaults for the first test.
static const hd2_fm_cal_t hd2_fm_cal = {
	.hz = 462637500u, .apc = 96, .driver = 8, .center = 128,
	.balance = HRC7000_MODCAL_DEFAULT, .limiter = HRC7000_FM_TX_LIMIT_DEF, .mic_db = 0,
};
#else
extern const hd2_fm_cal_t hd2_fm_cal;
#endif
#define MIC_GATE 35u
#define UHF_SELECT 51u

static bool held(void)
{
	return !shutting_down && knob.permitted && knob.seen_on &&
	       !hrc_pin_read(HD2_PIN_PTT) && !hrc_pin_read(HD2_PIN_SWITCH);
}

static uint16_t drive_level(uint32_t hz, uint8_t level)
{
#if HD2_LOCAL_PTT
	const hd2_fm_cal_t *cal = hd2_level_for(level);
#if HD2_DMR_TX && !HD2_DMR_TX_BENCH
	if (selected == RADIO_MODE_DMR)
		return cal != NULL && !dmr_tx_fault && board_in_band(hz, true) ? cal->apc : 0;
#endif
	return !transmitter.fault && hd2_fm_profile_complete(cal, hz) ? cal->apc : 0;
#elif HD2_TEST16
	const hd2_fm_cal_t *cal = hd2_level_for(level);
	return cal && cal->hz == hz && transmitter.pending_ms &&
	       transmitter.pending_apc == cal->apc && !transmitter.fault ? cal->apc : 0;
#else
	return hz == BUILTIN_FM_HZ && level == 0 && transmitter.pending_ms &&
	       !transmitter.fault ? hd2_fm_cal.apc : 0;
#endif
}

#if !HD2_LOCAL_PTT
static bool select_drive(uint16_t drive)
{
#if HD2_TEST16
	const hd2_fm_cal_t *cal = hd2_drive_for(drive);
#else
	const hd2_fm_cal_t *cal = &hd2_fm_cal;
#endif
	uint32_t irq = hrc_irq_save();
	bool ready = !shutting_down && knob.permitted && knob.seen_on && !knob.off_samples &&
		     hrc_pin_read(HD2_PIN_PTT) && !hrc_pin_read(HD2_PIN_SWITCH) &&
		     selected == RADIO_MODE_FM && signal_valid && receiver.tuned &&
		     receiver.hz == BUILTIN_FM_HZ && cal && cal->hz == BUILTIN_FM_HZ;
	bool ok = hd2_fm_select(&transmitter, drive, cal, ready);
	hrc_irq_restore(irq);
	return ok;
}
#endif

static void cut(void)
{
	board_rf_safe();
	REG32(HRC7000_REG_BASE + C7_FM_PTT) = 0;
	hrc_pin_write(MIC_GATE, false);
}

static void modulate(const hd2_fm_cal_t *cal)
{
#if CONFIG_DMR
	pcm(false);
#endif
	hrc_pin_out(UHF_SELECT, true);
	hrc_pin_out(MIC_GATE, true);
	hrc7000_set_mic_gain(&modem, cal->mic_db);
#if !HD2_TEST15 && !HD2_MULTI_LEVEL
	hrc7000_wr(&modem, C7_SIG_CENTER, hrc7000_sig_center(cal->center));
	hrc7000_wr(&modem, C7_RF_MOD_BIAS, hrc7000_mod_bias(cal->center, cal->balance));
#endif
	modem.fm_tx_limit[0] = cal->limiter;
	hrc7000_set_subtone(&modem, true, HRC7000_TONE_NONE, 0);
	hrc7000_fm_tx(&modem, false);
}

static void fm_idle(void)
{
	hrc7000_fm_idle(&modem);
	hrc7000_set_mic_gain(&modem, 0);
	hrc_pin_in(UHF_SELECT);
}

static bool enable_drive(uint16_t apc)
{
	uint32_t irq = hrc_irq_save();
#if HD2_MULTI_LEVEL
	const hd2_fm_cal_t *cal = active_profile;
#else
	const hd2_fm_cal_t *cal = &hd2_fm_cal;
#endif
	bool ok = transmitter.armed && !transmitter.stopped && held() &&
		  cal && apc && apc == cal->apc && !transmitter.fault;
	if (ok) {
		DAC_DATA_B = 0;
		IO_DIPLEX2 &= ~IO_DIPLEX2_DAC_B;
		// HR_C7000 DAC B, HD2 handbook chapter 6. Select software
		// power control before powering the channel at zero drive.
		DAC_PD_MODE_EN &= ~DAC_B_OFF;
		DAC_PD_CTRL &= ~DAC_B_OFF;
		hrc_barrier();
		DAC_DATA_B = apc;
		hrc_barrier();
	}
	hrc_irq_restore(irq);
	return ok;
}

#if HD2_RESTORE_RX
static bool resume_rx(void)
{
	if (shutting_down || hrc_pin_read(HD2_PIN_SWITCH))
		return true;
	if (selected != RADIO_MODE_FM || receiver.requested != BUILTIN_FM_HZ ||
	    !rx(receiver.requested, last_rx_width, &last_rx_tone))
		return false;
	resumed_calls++;
	return true;
}
#endif
static const hd2_fm_hw_t hw = {
	.held = held, .cut = cut, .modulate = modulate, .idle = fm_idle, .enable = enable_drive,
#if HD2_RESTORE_RX
	.resume_rx = resume_rx,
#endif
};

#if HD2_DMR_TX
#include "dmr_tx_board.inc"
#endif

void hd2_tx_tick(void)
{
#if HD2_LOCAL_PTT
	bool ready = signal_valid && !shutting_down && knob.permitted && knob.seen_on &&
		     !hrc_pin_read(HD2_PIN_SWITCH);
	hd2_fm_sample_release(&transmitter, ready, hrc_pin_read(HD2_PIN_PTT));
#else
	if (transmitter.pending_ms && (shutting_down || hrc_pin_read(HD2_PIN_SWITCH)))
		transmitter.pending_ms = 0;
#endif
	hd2_fm_tick(&transmitter, &hw);
#if HD2_DMR_TX
	dmr_tx_tick();
#endif
}

static void tx_off(void)
{
#if HD2_DMR_TX
	if (dmr_tx_disarm()) {
		if (!shutting_down && !hrc_pin_read(HD2_PIN_SWITCH) && selected == RADIO_MODE_DMR &&
		    !rx(receiver.requested, last_rx_width, &last_rx_tone))
			dmr_tx_fault = true;
		return;
	}
#endif
	if (transmitter.armed)
		hd2_fm_end(&transmitter, &receiver, &hw);
	else
		board_rf_safe();
}

static bool tx(uint32_t hz, radio_bw_t width, uint8_t level, const subtone_t *tone)
{
#if HD2_DMR_TX
	if (selected == RADIO_MODE_DMR)
		return dmr_tx_begin(hz, width, level);
#endif
	uint32_t irq = hrc_irq_save();
#if HD2_MULTI_LEVEL
#if HD2_LOCAL_PTT
	const hd2_fm_cal_t *cal = hd2_fm_press(&transmitter, level, held() && !knob.off_samples);
#else
	const hd2_fm_cal_t *cal = hd2_fm_take_level(&transmitter, level);
#endif
	bool permitted = cal != NULL;
	if (permitted)
		active_profile = cal;
#else
	bool permitted = hd2_fm_take(&transmitter);
	const hd2_fm_cal_t *cal = &hd2_fm_cal;
#endif
	hrc_irq_restore(irq);
	if (!permitted || selected != RADIO_MODE_FM || !signal_valid || !held() || !hd2_fm_profile_complete(cal, hz) ||
	    hz != BUILTIN_FM_HZ || transmitter.armed || transmitter.fault ||
#if !HD2_MULTI_LEVEL
	    level != 0 ||
#endif
	    width != RADIO_BW_12K5 || (tone && tone->value))
		return false;
	signal_valid = false;
	route();
	bool keyed = hd2_fm_begin(&transmitter, &receiver, &hw, cal, hz, width, level, tone);
#if !HD2_RESTORE_RX
	if (!keyed && !receiver.tuned)
		(void)rx(hz, RADIO_BW_12K5, NULL);
#endif
	return keyed;
}
