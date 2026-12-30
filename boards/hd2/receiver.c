// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 V2 GPS. Only the radio task touches the bus. Diagnostics use the most recent samples.
#include "receiver.h"

#define RF_ID 0x1846u
#define RX_ENABLE 0x0020u
#define VOICE_FILTER_BYPASS 0x00e0u

// AT1846S programming guide v1.4, reg 30h bit 7. Keep RX active
// for software squelch. Only use the verified tune word as a base.
bool hd2_receiver_mute(hd2_receiver_t *rx, bool mute)
{
	if (!rx->tuned || rx->digital)
		return false;
	uint16_t base = rx->control & ~0x0080u;
	if (base != 0x4826u && base != 0x7026u)
		return false;
	uint16_t value = base | (mute ? 0x0080u : 0u);
	if (rx->control_valid && rx->control == value)
		return true;
	rx->control_valid = false;
	uint16_t actual;
	if (!at1846s_write_force(&rx->chip, 0, 0x30, value) ||
	    !at1846s_read(&rx->chip, 0, 0x30, &actual) || actual != value) {
		rx->errors++;
		return false;
	}
	rx->control = actual;
	rx->control_valid = true;
	return true;
}

// AT1846S guide section 12. DAC in the high nibble, digital in the low.
// Gain codes are monotone, not calibrated dB. Never exceed Test 10.
// Step 10 matches Test 13 step 8. Preserve full scale at 16.
// Zero disconnects the speaker in the board driver as well.
static const uint8_t fm_gain[17] = {
	0x00, 0x41, 0x51, 0x52, 0x63, 0x74, 0x85, 0x86, 0x96,
	0x97, 0xa7, 0xa8, 0xa9, 0xb9, 0xba, 0xcb, 0xdc
};

// Lower both RX gain fields between calls without disturbing the user's
// listening level. Keep the upper byte intact and verify actual readback.
bool hd2_receiver_attenuate(hd2_receiver_t *rx, bool idle)
{
	rx->attenuated = idle;
	if (!rx->tuned || rx->digital)
		return true; // next FM tune applies the setting
	uint8_t target = idle ? 0 : fm_gain[rx->volume_step];
	if (rx->gain_valid && (rx->gain & 0xffu) == target)
		return true;
	rx->gain_valid = false;
	uint16_t value = (rx->chip.cache[0][0x44] & 0xff00u) | target;
	if (!at1846s_write_force(&rx->chip, 0, 0x44, value) ||
	    !at1846s_read(&rx->chip, 0, 0x44, &rx->gain) ||
	    rx->gain != value) {
		rx->errors++;
		return false;
	}
	rx->gain_valid = true;
	return true;
}

bool hd2_receiver_volume(hd2_receiver_t *rx, uint8_t percent)
{
	rx->volume_step = percent >= 100 ? 16 : (percent * 16u + 50u) / 100u;
	return hd2_receiver_attenuate(rx, rx->attenuated);
}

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
	*rx = (hd2_receiver_t){ .volume_step = 10 };
	at1846s_attach(&rx->chip, bus);
	rx->step = 1;
	// Read the device identity before the first register write, including page selection.
	if (!bus->read(bus->ctx, 0, &rx->id) || rx->id != RF_ID)
		return fail(rx);
	rx->step = 2;
	if (!at1846s_init(&rx->chip))
		return fail(rx);
	rx->step = 3;
	if (!at1846s_init_finish(&rx->chip))
		return fail(rx);
	rx->step = 4;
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
	_Static_assert(HD2_DMR_UHF_RX_OFFSET_HZ >= -6250 && HD2_DMR_UHF_RX_OFFSET_HZ <= 6250,
		       "HD2 UHF DMR receive offset must be within 6250 Hz");
	bool digital = mode == RADIO_MODE_DMR;
	bool returning_to_fm = rx->tuned && rx->digital && !digital;
	bool uhf = hz >= 400000000u && hz <= 480000000u;
	rx->digital = digital;
	rx->gain_valid = rx->control_valid = false;
	rx->requested = hz;
	rx->tuned = false;
	rx->hz = 0;
	rx->tune_hz = 0;
	if (!rx->ready || (!digital && mode != RADIO_MODE_FM) ||
	    !((hz >= 136000000u && hz <= 174000000u) || uhf))
		return false;
	// Keep the channel frequency for display, call framing and spur selection.
	uint32_t tune_hz = digital && uhf ? (uint32_t)((int32_t)hz + HD2_DMR_UHF_RX_OFFSET_HZ) : hz;
	at1846s_t *chip = &rx->chip;
	at1846s_bw_t width = !digital && bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5;
	rx->tone = digital ? AT1846S_TONE_NONE : tone_type(tone);
	rx->high = rx->low = rx->control = rx->pll = 0;
	rx->step = 5;
	// On this board the FM AF output can remain quiet after leaving DMR
	// even when the bandwidth and gain registers have been restored.
	// Reinitialize the RF chip while the board holds the speaker route muted.
	if (returning_to_fm && (!at1846s_init(chip) || !at1846s_init_finish(chip)))
		return fail(rx);
	if (!at1846s_set_state(chip, AT1846S_STATE_IDLE))
		return fail(rx);
	rx->step = 6;
	if (!at1846s_set_bandwidth(chip, width))
		return fail(rx);
	rx->step = 7;
	if (!at1846s_set_mode(chip, digital ? AT1846S_MODE_DMR : AT1846S_MODE_FM))
		return fail(rx);
	if (digital) {
		// Pass the 4FSK discriminator signal to the modem with the voice filters
		// and de-emphasis bypassed. AT1846S programming guide v1.4, section 15.
		if (!at1846s_modify(chip, 0, 0x58, 0xffffu, VOICE_FILTER_BYPASS))
			return fail(rx);
	} else {
		// FM AFOUT goes to the speaker. Apply local volume and de-emphasis.
		uint8_t gain = rx->attenuated ? 0 : fm_gain[rx->volume_step];
		if (!at1846s_modify(chip, 0, 0x44, 0xff00, gain) ||
		    !at1846s_modify(chip, 0, 0x58, 0xff7f, 0))
			return fail(rx);
	}
	rx->step = 8;
	if (!at1846s_set_freq(chip, tune_hz, hz))
		return fail(rx);
	rx->step = 9;
	if (!at1846s_set_rx_tone(chip, rx->tone, rx->tone == AT1846S_TONE_NONE ? 0 : tone->value))
		return fail(rx);
	rx->step = 10;
	uint16_t expected = at1846s_state_value(width, AT1846S_STATE_RX);
	if (width == AT1846S_BW_12K5) {
		// Use narrow analog and DSP filters with the HD2's 26 MHz reference.
		// The FM-only tail elimination bit stays clear for digital receive.
		expected = digital ? 0x4026u : 0x4826u;
		if ((!digital && !at1846s_modify(chip, 0, 0x3A, rx->tone == AT1846S_TONE_NONE ? 0 : 0x001f,
						rx->tone == AT1846S_TONE_NONE ? 0x80e1 : 0x80e0)) ||
		    !at1846s_write_force(chip, 0, 0x30, expected & ~RX_ENABLE) ||
		    !at1846s_write_force(chip, 0, 0x30, expected))
			return fail(rx);
		chip->state = AT1846S_STATE_RX;
	} else if (!at1846s_set_state(chip, AT1846S_STATE_RX)) {
		return fail(rx);
	}
	rx->step = 11;
	if (!at1846s_read(chip, 0, 0x29, &rx->high) || !at1846s_read(chip, 0, 0x2A, &rx->low) ||
	    !at1846s_read(chip, 0, 0x30, &rx->control))
		return fail(rx);
	rx->step = 12;
	// On HD2 the frequency registers do not reliably echo the programmed word.
	// Retain them as diagnostics. Check the ACKed write cache, actual RX control
	// and synthesizer lock (AT1846S programming guide v1.4 section 18) independently.
	uint32_t word = at1846s_freq_word(tune_hz);
	if (chip->cache[0][0x29] != (word >> 16) || chip->cache[0][0x2A] != (uint16_t)word ||
	    rx->control != expected)
		return fail(rx);
	for (unsigned i = 0; i < 10; ++i) {
		chip->bus->delay_ms(3);
		if (!at1846s_read(chip, 0, 0x0D, &rx->pll))
			return fail(rx);
		if ((rx->pll & 0x8000u) && rx->pll != 0xffffu)
			break;
	}
	if (!(rx->pll & 0x8000u) || rx->pll == 0xffffu)
		return fail(rx);
	// Nonessential readbacks are diagnostic only.
	if (!at1846s_read(chip, 0, 0x44, &rx->gain))
		rx->gain = 0xffffu;
	rx->gain_valid = !digital && rx->gain == chip->cache[0][0x44];
	if (!at1846s_read(chip, 0, 0x58, &rx->filter))
		rx->filter = 0xffffu;
	rx->step = 13;
	rx->control_valid = true;
	rx->tuned = true;
	rx->hz = hz;
	rx->tune_hz = tune_hz;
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
