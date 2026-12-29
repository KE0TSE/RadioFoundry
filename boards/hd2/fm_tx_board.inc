// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

// HD2 single-frequency bench adapter, included only in board.c.
// No power curve assumed. The lab profile is supplied as a separate object.
extern const hd2_fm_cal_t hd2_fm_cal;
#define MIC_GATE 35u
#define UHF_SELECT 51u

static bool held(void)
{
	return !shutting_down && knob.permitted && knob.seen_on &&
	       !hrc_pin_read(HD2_PIN_PTT) && !hrc_pin_read(HD2_PIN_SWITCH);
}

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
	hrc7000_wr(&modem, C7_SIG_CENTER, hrc7000_sig_center(cal->center));
	hrc7000_wr(&modem, C7_RF_MOD_BIAS, hrc7000_mod_bias(cal->center, cal->balance));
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
	bool ok = transmitter.armed && !transmitter.stopped && held() &&
		  apc && apc == hd2_fm_cal.apc && !transmitter.fault;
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

static const hd2_fm_hw_t hw = { held, cut, modulate, fm_idle, enable_drive };

void hd2_tx_tick(void)
{
	hd2_fm_tick(&transmitter, &hw);
}

static void tx_off(void)
{
	if (transmitter.armed)
		hd2_fm_end(&transmitter, &receiver, &hw);
	else
		board_rf_safe();
}

static bool tx(uint32_t hz, radio_bw_t width, uint8_t level, const subtone_t *tone)
{
	if (selected != RADIO_MODE_FM || !signal_valid || !held() || !hd2_fm_profile_complete(&hd2_fm_cal, hz) ||
	    hz != BUILTIN_FM_HZ || transmitter.armed || transmitter.fault ||
	    level != 0 || width != RADIO_BW_12K5 || (tone && tone->value))
		return false;
	signal_valid = false;
	route();
	bool keyed = hd2_fm_begin(&transmitter, &receiver, &hw, &hd2_fm_cal, hz, width, level, tone);
	if (!keyed && !receiver.tuned)
		(void)rx(hz, RADIO_BW_12K5, NULL);
	return keyed;
}
