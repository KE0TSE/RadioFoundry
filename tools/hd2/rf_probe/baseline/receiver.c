// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 V2 GPS. Only the radio task touches the bus. Diagnostics use the most recent samples.
#include "receiver.h"

#define RF_ID 0x1846u

bool hd2_receive_word(uint8_t reg, uint16_t word)
{
	// Reject the TX bit even if an upstream register table changes.
	return reg != 0x30 || !(word & 0x0040u);
}

static bool fail(hd2_receiver_t *rx)
{
	rx->errors++;
	rx->ready = rx->tuned = false;
	rx->hz = 0;
	at1846s_cache_clear(&rx->chip);
	return false;
}

bool hd2_receiver_start(hd2_receiver_t *rx, const at1846s_bus_t *bus)
{
	*rx = (hd2_receiver_t){0};
	at1846s_attach(&rx->chip, bus);
	// Read the device identity before the first register write, including page selection.
	if (!bus->read(bus->ctx, 0, &rx->id) || rx->id != RF_ID)
		return fail(rx);
	if (!at1846s_init(&rx->chip) || !at1846s_init_finish(&rx->chip))
		return fail(rx);
	rx->ready = true;
	return true;
}

static at1846s_tone_t tone_type(const subtone_t *t)
{
	if (!t || !t->value)
		return AT1846S_TONE_NONE;
	switch (t->type) {
	case TONE_CTCSS: return AT1846S_TONE_CTCSS;
	case TONE_DCS: return AT1846S_TONE_DCS;
	case TONE_DCS_INV: return AT1846S_TONE_DCS_INV;
	default: return AT1846S_TONE_NONE;
	}
}

bool hd2_receiver_tune(hd2_receiver_t *rx, radio_mode_t mode, uint32_t hz,
		       radio_bw_t bw, const subtone_t *tone)
{
	bool digital = mode == RADIO_MODE_DMR;
	rx->tuned = false;
	rx->hz = 0;
	if (!rx->ready || (!digital && mode != RADIO_MODE_FM) ||
	    !((hz >= 136000000u && hz <= 174000000u) || (hz >= 400000000u && hz <= 480000000u)))
		return false;
	at1846s_t *chip = &rx->chip;
	at1846s_bw_t width = !digital && bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5;
	rx->tone = digital ? AT1846S_TONE_NONE : tone_type(tone);
	uint16_t hi, lo, ctrl;
	if (!at1846s_set_state(chip, AT1846S_STATE_IDLE) ||
	    !at1846s_set_bandwidth(chip, width) ||
	    !at1846s_set_mode(chip, digital ? AT1846S_MODE_DMR : AT1846S_MODE_FM) ||
	    !at1846s_set_freq(chip, hz, hz) ||
	    !at1846s_set_rx_tone(chip, rx->tone, rx->tone == AT1846S_TONE_NONE ? 0 : tone->value) ||
	    !at1846s_set_state(chip, AT1846S_STATE_RX) ||
	    !at1846s_read(chip, 0, 0x29, &hi) || !at1846s_read(chip, 0, 0x2A, &lo) ||
	    (((uint32_t)hi << 16) | lo) != at1846s_freq_word(hz) ||
	    !at1846s_read(chip, 0, 0x30, &ctrl) || (ctrl & 0x60u) != 0x20u)
		return fail(rx);
	rx->tuned = true;
	rx->hz = hz;
	return true;
}

bool hd2_receiver_status(hd2_receiver_t *rx, radio_status_t *st)
{
	*st = (radio_status_t){ .rssi_dbm = -140, .noise = 255 };
	if (!rx->tuned)
		return false;
	if (!at1846s_read_signal(&rx->chip, &rx->signal, &rx->noise) ||
	    !at1846s_read_flags(&rx->chip, &rx->flags)) {
		rx->errors++;
		return false;
	}
	st->rssi_dbm = (int16_t)rx->signal - 137;	// HD2 handbook ch. 4, uncalibrated on this unit
	st->noise = rx->noise;
	st->carrier = (rx->flags & AT1846S_FLAG_SQ) != 0;
	st->tone_ok = at1846s_tone_match(rx->flags, rx->tone);
	return true;
}
