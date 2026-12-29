// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

// Narrow analog FM only. Hardware reference: HD2 Developer Handbook,
// analog FM chapter. Power control remains off through tuning and PLL lock.
#include "fm_tx.h"
#if HD2_MULTI_LEVEL
#include "fm_levels.h"
#endif

#if HD2_LOCAL_PTT
// Require a stable physical release after boot and between attempts. A key
// held during startup or across a return to receive must not start another TX.
enum { RELEASE_MS = 30 };
void hd2_fm_sample_release(hd2_fm_tx_t *tx, bool ready, bool released)
{
	if (!ready || tx->armed || tx->fault)
		tx->released_ms = 0;
	else if (released && tx->released_ms < RELEASE_MS)
		tx->released_ms++;
	else if (!released && tx->released_ms < RELEASE_MS)
		tx->released_ms = 0;
}

const hd2_fm_cal_t *hd2_fm_press(hd2_fm_tx_t *tx, uint8_t level, bool held)
{
	if (!held)
		return NULL;
	bool ready = tx->released_ms == RELEASE_MS && !tx->armed && !tx->fault;
	tx->released_ms = 0;
	return ready ? hd2_level_for(level) : NULL;
}
#elif HD2_TEST16

const hd2_fm_cal_t *hd2_fm_take_level(hd2_fm_tx_t *tx, uint8_t level)
{
	const hd2_fm_cal_t *cal = hd2_level_for(level);
	// A mismatch consumes the attempt. Never substitute a different level.
	return hd2_fm_take(tx) && cal && cal->apc == tx->pending_apc ? cal : NULL;
}
#endif

static bool active(const hd2_fm_tx_t *tx, const hd2_fm_hw_t *hw)
{
	return tx->armed && !tx->stopped && hw->held();
}

bool hd2_fm_select(hd2_fm_tx_t *tx, uint16_t drive, const hd2_fm_cal_t *cal, bool ready)
{
	tx->pending_ms = 0;
	if (!drive)
		return true;
	if (!ready || tx->armed || tx->fault || !cal || drive != cal->apc ||
	    !hd2_fm_profile_complete(cal, cal->hz))
		return false;
#if HD2_TEST16
	tx->pending_apc = drive;
#endif
	tx->pending_ms = 30000;
	return true;
}

bool hd2_fm_take(hd2_fm_tx_t *tx)
{
	bool ok = tx->pending_ms && !tx->armed && !tx->fault;
	tx->pending_ms = 0;
	return ok;
}

// The 1 ms hook never touches I2C. The physical controls cut drive even
// while the radio task is waiting for another peripheral.
void hd2_fm_tick(hd2_fm_tx_t *tx, const hd2_fm_hw_t *hw)
{
	if (tx->pending_ms)
		tx->pending_ms--;
	if (!tx->armed || tx->stopped)
		return;
#if HD2_LOCAL_PTT
	if (!hw->held()) {
#else
	if (!hw->held() || !tx->left_ms || --tx->left_ms == 0) {
#endif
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
#if HD2_RESTORE_RX
	// Both tx_off and the RF task's release poll can finish a call first.
	// Whichever disarms TX must restore the last receive configuration once.
	if (hw->resume_rx && !hw->resume_rx())
		tx->fault = true;
#endif
}

static bool controls_ok(at1846s_t *dev, uint16_t drive)
{
	uint16_t word;
	return at1846s_read(dev, 0, 0x0a, &word) && word == drive &&
	       at1846s_read(dev, 0, 0x30, &word) && word == 0x40c6;
}

// Radio task only. Never perform I2C from the 1 ms cutoff hook.
void hd2_fm_poll(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw)
{
	if (!tx->armed)
		return;
	if (active(tx, hw)) {
		uint16_t pll;
		if (!at1846s_read(&rx->chip, 0, 0x0d, &pll) || pll == 0xffffu ||
		    !(pll & 0x8000u) || !controls_ok(&rx->chip, tx->drive_word)) {
			tx->fault = true;
			rx->errors++;
		} else if (active(tx, hw)) {
			return;
		}
	}
	hd2_fm_end(tx, rx, hw);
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
#if HD2_MULTI_LEVEL
	    level != cal->level ||
#else
	    level != 0 ||
#endif
	    (tone && tone->value) || !hw->held())
		return false;

	hw->cut();
#if !HD2_LOCAL_PTT
	tx->left_ms = 3000;
#endif
	tx->blocked = false;
	tx->stopped = false;
	tx->armed = true;
	rx->tuned = false;
	at1846s_t *dev = &rx->chip;
	if (!at1846s_set_freq(dev, hz, hz))
		goto fail;
	if (!active(tx, hw))
		goto cancel;
	// HD2 frequency registers do not echo the programmed value reliably
	// (see receiver.c). Check both acknowledged writes before modulation.
	// Only an external measurement can establish the actual carrier.
	uint32_t freq = at1846s_freq_word(hz);
	if (dev->cache[0][0x29] != (freq >> 16) || dev->cache[0][0x2a] != (uint16_t)freq)
		goto fail;
	hw->modulate(cal);
	uint16_t drive = ((uint16_t)cal->driver << 11) | 0x0420u;
	tx->drive_word = drive;
	uint16_t word;
	if (!at1846s_write_force(dev, 0, 0x0a, drive) ||
	    !at1846s_read(dev, 0, 0x0a, &word) || word != drive ||
	    !at1846s_write_force(dev, 0, 0x59, 0x0c90) ||
	    !at1846s_write_force(dev, 0, 0x40, 0x0030) ||
	    !at1846s_write_force(dev, 0, 0x30, 0x4006))
		goto fail;
	if (!active(tx, hw))
		goto cancel;
	if (!at1846s_write_force(dev, 0, 0x30, 0x4046))
		goto fail;
	if (!active(tx, hw))
		goto cancel;
	if (!at1846s_write_force(dev, 0, 0x30, 0x40c6) ||
	    !at1846s_read(dev, 0, 0x30, &word) || word != 0x40c6)
		goto fail;
	bool locked = false;
	for (unsigned i = 0; i < 10 && active(tx, hw); i++) {
		dev->bus->delay_ms(3);
		if (!at1846s_read(dev, 0, 0x0d, &word) || word == 0xffffu)
			goto fail;
		if (locked && (word & 0x8000u)) {
			// Confirm the drive and carrier settings again after settling.
			if (!controls_ok(dev, drive))
				goto fail;
			// enable() also rechecks the physical controls and stop flag
			// with interrupts masked before applying any drive.
			if (!active(tx, hw))
				goto cancel;
			if (!hw->enable(cal->apc)) {
				if (!active(tx, hw))
					goto cancel;
				goto fail;
			}
			if (!active(tx, hw))
				goto cancel;
			return true;
		}
		locked = (word & 0x8000u) != 0;
	}
	if (!active(tx, hw))
		goto cancel;
fail:
	if (tx->blocked)
		goto cancel;
	rx->errors++;
	tx->fault = true;
	hd2_fm_end(tx, rx, hw);
	return false;
cancel:
	// Only a clean stop permits another attempt. Cleanup still latches bus faults.
	tx->cancellations++;
	hd2_fm_end(tx, rx, hw);
	return false;
}
