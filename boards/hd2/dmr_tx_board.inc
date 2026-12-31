// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// Opt-in HD2 simplex bench transmission. The shared modem supplies timeslots
// and bursts. This board switches the AT1846S and PA for each burst.

enum { DMR_IDLE = 0x4006, DMR_RECEIVE = 0x4026, DMR_TRANSMIT = 0x4046 };
enum { DMR_BENCH_MS = 4500, DMR_BENCH_TAIL_MS = 700, DMR_BENCH_APC = 96, DMR_BENCH_DRIVER = 8 };
enum { DMR_TX_CENTER = 104, DMR_TX_BALANCE = 0x1919 };
_Static_assert(HD2_DMR_UHF_TX_OFFSET_HZ >= -6250 && HD2_DMR_UHF_TX_OFFSET_HZ <= 6250,
	       "HD2 UHF DMR transmit offset must be within 6250 Hz");
static uint16_t dmr_rx_drive;
static volatile uint16_t dmr_tx_tail_ms;

static bool dmr_tx_held(void)
{
	return held() && !knob.off_samples;
}

static bool dmr_tx_live(void)
{
	return dmr_tx_armed && !dmr_tx_stopped && !dmr_tx_fault && !shutting_down &&
	       knob.permitted && !knob.off_samples && !hrc_pin_read(HD2_PIN_SWITCH);
}

static void dmr_tx_stop(void)
{
	dmr_tx_stopped = true;
	board_rf_safe();
}

static void dmr_tx_tick(void)
{
	if (!dmr_tx_armed || dmr_tx_stopped)
		return;
	if (!dmr_tx_live() || !dmr_tx_left_ms || --dmr_tx_left_ms == 0) {
		dmr_tx_stop();
		return;
	}
	// The stack finishes the superframe and sends a terminator on PTT up.
	// A second press cannot extend the radio's bounded release interval.
	if (dmr_tx_tail_ms) {
		if (--dmr_tx_tail_ms == 0)
			dmr_tx_stop();
	} else if (hrc_pin_read(HD2_PIN_PTT)) {
		dmr_tx_tail_ms = DMR_BENCH_TAIL_MS;
	}
}

static bool rf_word(uint8_t reg, uint16_t want)
{
	uint16_t value;
	return at1846s_read(&receiver.chip, 0, reg, &value) && value == want;
}

static bool pll_locked(void)
{
	uint16_t pll;
	return at1846s_read(&receiver.chip, 0, 0x0d, &pll) && pll != 0xffffu && (pll & 0x8000u);
}

static void dmr_burst_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)wait;
	if (!dmr_tx_live())
		return;
	if (!at1846s_write_force(&receiver.chip, 0, 0x30, DMR_TRANSMIT) ||
	    !rf_word(0x30, DMR_TRANSMIT) || !pll_locked()) {
		dmr_tx_fault |= dmr_tx_live();
		dmr_tx_stop();
		return;
	}
	// The default RF interrupt lead is 3.1 ms. Apply drive near the burst,
	// leaving time for the PA to settle before the first symbol.
	at(2400);
	uint32_t irq = hrc_irq_save();
	if (dmr_tx_live()) {
		DAC_PD_CTRL &= ~DAC_B_OFF;
		DAC_DATA_B = DMR_BENCH_APC;
		hrc_barrier();
	}
	hrc_irq_restore(irq);
}

static void dmr_burst_off(hrc_rfburst_wait_fn wait)
{
	(void)wait;
	board_rf_safe();
	if (!at1846s_write_force(&receiver.chip, 0, 0x30, DMR_RECEIVE)) {
		dmr_tx_fault = true;
		dmr_tx_stop();
	}
}

static const hrc_rfburst_board_t dmr_burst = { .on = dmr_burst_on, .off = dmr_burst_off };

static bool dmr_tx_disarm(void)
{
	if (!dmr_tx_armed)
		return false;
	dmr_tx_stop();
	hrc_rfburst_disarm();
	dmr_tx_armed = false;
	dmr_tx_left_ms = 0;
	dmr_tx_tail_ms = 0;
	bool ok = at1846s_write_force(&receiver.chip, 0, 0x30, DMR_IDLE);
	ok &= at1846s_write_force(&receiver.chip, 0, 0x0a, dmr_rx_drive);
	ok &= rf_word(0x30, DMR_IDLE);
	dmr_tx_fault |= !ok;
	hrc_pin_write(MIC_GATE, false);
	hrc_pin_in(UHF_SELECT);
	hrc7000_audio_bits(&modem, 0, 1u);
	hrc7000_wr(&modem, C7_SIG_CENTER, hrc7000_sig_center(128));
	hrc7000_wr(&modem, C7_RF_MOD_BIAS, hrc7000_mod_bias(128, HRC7000_MODCAL_DEFAULT));
	return true;
}

static bool select_drive(uint16_t drive)
{
	uint32_t irq = hrc_irq_save();
	bool ready = selected == RADIO_MODE_DMR && signal_valid && receiver.tuned &&
		     receiver.hz == BUILTIN_FM_HZ && !dmr_tx_armed && !dmr_tx_fault &&
		     !shutting_down && knob.permitted && knob.seen_on && !knob.off_samples &&
		     hrc_pin_read(HD2_PIN_PTT) && !hrc_pin_read(HD2_PIN_SWITCH);
	bool ok = hd2_fm_select(&transmitter, drive, hd2_level_for(0), ready);
	hrc_irq_restore(irq);
	return ok;
}

static bool dmr_tx_begin(uint32_t hz, radio_bw_t width, uint8_t level)
{
	uint32_t irq = hrc_irq_save();
	bool window = hd2_fm_take(&transmitter);
	bool pressed = hd2_fm_press(&transmitter, level, dmr_tx_held()) != NULL;
	hrc_irq_restore(irq);
	if (!window || !pressed || level != 0 || hz != BUILTIN_FM_HZ || width != RADIO_BW_12K5 ||
	    !signal_valid || !receiver.tuned || !receiver.digital || receiver.hz != hz || dmr_tx_fault ||
	    dmr_tx_armed || hrc7000_rd(&modem, C7_WORK_MODE) != C7_WORK_MODE_DMR)
		return false;
	if (!at1846s_read(&receiver.chip, 0, 0x0a, &dmr_rx_drive)) {
		dmr_tx_fault = true;
		return false;
	}
	board_rf_safe();
	signal_valid = false;
	route();
	uint16_t drive = (DMR_BENCH_DRIVER << 11) | 0x0420u;
	uint32_t tune_hz = (uint32_t)((int32_t)hz + HD2_DMR_UHF_TX_OFFSET_HZ);
	uint32_t word = at1846s_freq_word(tune_hz);
	bool ok = at1846s_set_freq(&receiver.chip, tune_hz, hz) &&
		  receiver.chip.cache[0][0x29] == (word >> 16) && receiver.chip.cache[0][0x2a] == (uint16_t)word &&
		  at1846s_write_force(&receiver.chip, 0, 0x0a, drive) && rf_word(0x0a, drive) &&
		  at1846s_write_force(&receiver.chip, 0, 0x30, DMR_RECEIVE) && rf_word(0x30, DMR_RECEIVE);
	// The initial PLL settle is outside the burst task. The PA stays off.
	if (ok) {
		hal_delay_ms(3);
		ok = pll_locked();
	}
	irq = hrc_irq_save();
	dmr_tx_left_ms = DMR_BENCH_MS;
	dmr_tx_tail_ms = 0;
	dmr_tx_stopped = false;
	dmr_tx_armed = true;
	hrc_irq_restore(irq);
	if (!ok || !dmr_tx_live() || !dmr_tx_held()) {
		dmr_tx_fault |= !ok;
		tx_off();
		return false;
	}
	hrc_pin_out(UHF_SELECT, true);
	hrc_pin_out(MIC_GATE, true);
	IO_DIPLEX2 &= ~IO_DIPLEX2_DAC_B;
	DAC_PD_MODE_EN &= ~DAC_B_OFF;
	hrc7000_wr(&modem, C7_SIG_CENTER, hrc7000_sig_center_dc(DMR_TX_CENTER));
	hrc7000_wr(&modem, C7_RF_MOD_BIAS, hrc7000_mod_bias_dc(DMR_TX_CENTER, DMR_TX_BALANCE));
	hrc7000_audio_bits(&modem, 1u, 0);
	hrc_rfburst_arm();
	return true;
}
