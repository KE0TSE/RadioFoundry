// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

// Narrow analog FM only. Hardware reference: HD2 Developer Handbook,
// analog FM chapter. Power control remains off through tuning and PLL lock.
#include "fm_tx.h"

static bool active(const hd2_fm_tx_t *tx, const hd2_fm_hw_t *hw)
{
	return tx->armed && !tx->stopped && hw->held();
}

// The 1 ms hook never touches I2C. Drop drive on release, switch-off or timeout,
// even while the radio task is waiting for another peripheral.
void hd2_fm_tick(hd2_fm_tx_t *tx, const hd2_fm_hw_t *hw)
{
	if (tx->armed && !tx->stopped &&
	    (!hw->held() || !tx->left_ms || --tx->left_ms == 0)) {
		tx->stopped = true;
		hw->cut();
	}
}

void hd2_fm_end(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw)
{
	hw->cut();
	if (!tx->armed)
		return;
	tx->stopped = true;
	at1846s_t *dev = &rx->chip;
	bool ok = at1846s_write_force(dev, 0, 0x30, 0x4006);
	hw->idle();
	// Do not re-key the carrier as part of error cleanup.
	ok &= at1846s_write_force(dev, 0, 0x0a, 0x4c20);
	ok &= at1846s_write_force(dev, 0, 0x40, 0x0031);
	ok &= at1846s_write_force(dev, 0, 0x59, 0x0b90);
	uint16_t ctrl;
	ok &= at1846s_read(dev, 0, 0x30, &ctrl) && ctrl == 0x4006;
	if (!ok) {
		tx->fault = true;
		rx->errors++;
	}
	tx->armed = false;
	tx->left_ms = 0;
	dev->state = AT1846S_STATE_IDLE;
	rx->tuned = rx->gain_valid = rx->control_valid = false;
	rx->hz = 0;
}

// Check field presence and range only. This cannot certify measured power.
bool hd2_fm_profile_complete(const hd2_fm_cal_t *cal, uint32_t hz)
{
	return cal && hz >= 400000000u && hz <= 480000000u && cal->hz == hz &&
	       cal->apc && cal->apc <= 4095u && cal->driver && cal->driver <= 15 &&
	       cal->limiter && cal->balance && cal->mic_db <= 42;
}

bool hd2_fm_begin(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw,
		  const hd2_fm_cal_t *cal, uint32_t hz, radio_bw_t width, uint8_t level, const subtone_t *tone)
{
	if (tx->armed || tx->fault || !hd2_fm_profile_complete(cal, hz) ||
	    !rx->ready || !rx->tuned || rx->digital || !rx->control_valid ||
	    (rx->control & ~0x80u) != 0x4826u || hz != rx->hz || width != RADIO_BW_12K5 ||
	    level != 0 || (tone && tone->value) || !hw->held())
		return false;

	hw->cut();
	tx->left_ms = 3000;
	tx->stopped = false;
	tx->armed = true;
	rx->tuned = false;
	at1846s_t *dev = &rx->chip;
	if (!at1846s_set_freq(dev, hz, hz) || !active(tx, hw))
		goto fail;
	// HD2 frequency registers do not echo the programmed value reliably
	// (see receiver.c). Check both acknowledged writes before modulation.
	// Only an external measurement can establish the actual carrier.
	uint32_t freq = at1846s_freq_word(hz);
	if (dev->cache[0][0x29] != (freq >> 16) || dev->cache[0][0x2a] != (uint16_t)freq)
		goto fail;
	hw->modulate(cal);
	uint16_t drive = ((uint16_t)cal->driver << 11) | 0x0420u;
	uint16_t word;
	if (!at1846s_write_force(dev, 0, 0x0a, drive) ||
	    !at1846s_read(dev, 0, 0x0a, &word) || word != drive ||
	    !at1846s_write_force(dev, 0, 0x59, 0x0c90) ||
	    !at1846s_write_force(dev, 0, 0x40, 0x0030) ||
	    !at1846s_write_force(dev, 0, 0x30, 0x4006) || !active(tx, hw) ||
	    !at1846s_write_force(dev, 0, 0x30, 0x4046) || !active(tx, hw) ||
	    !at1846s_write_force(dev, 0, 0x30, 0x40c6) ||
	    !at1846s_read(dev, 0, 0x30, &word) || word != 0x40c6)
		goto fail;
	bool locked = false;
	for (unsigned i = 0; i < 10 && active(tx, hw); i++) {
		dev->bus->delay_ms(3);
		if (!at1846s_read(dev, 0, 0x0d, &word) || word == 0xffffu)
			goto fail;
		if (locked && (word & 0x8000u)) {
			// Confirm the drive and carrier settings again after settling.
			if (!at1846s_read(dev, 0, 0x0a, &word) || word != drive ||
			    !at1846s_read(dev, 0, 0x30, &word) || word != 0x40c6)
				goto fail;
			// enable() also rechecks the physical controls and stop flag
			// with interrupts masked before applying any drive.
			if (!active(tx, hw) || !hw->enable(cal->apc))
				goto fail;
			return true;
		}
		locked = (word & 0x8000u) != 0;
	}
fail:
	rx->errors++;
	tx->fault = true;
	hd2_fm_end(tx, rx, hw);
	return false;
}
