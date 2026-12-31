// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "receive.h"

// Use the common AT1846S driver with board callbacks.
// No TX state, power ramp, physical bus or guessed oscillator corrections.
bool hd2_receive_stop(const hd2_receiver_t *rx)
{
	if (!rx || !rx->enable)
		return false;
	rx->enable(false);
	at1846s_t *d = rx->chip;
	if (!d || !d->bus || !d->bus->write)
		return false;
	if (at1846s_set_state(d, AT1846S_STATE_IDLE))
		return true;
	at1846s_cache_clear(d);
	d->mode = d->bw = -1;
	return false;
}

bool hd2_receive(const hd2_receiver_t *rx, uint32_t hz, at1846s_mode_t mode, at1846s_bw_t bw)
{
	if (!hd2_receive_stop(rx))
		return false;
	at1846s_t *d = rx->chip;
	// Conservative bench windows only. The draft puts the band split at 400 MHz.
	bool vhf = hz >= 136000000u && hz <= 174000000u;
	bool uhf = hz >= 400000000u && hz <= 480000000u;
	if (!rx->band || !d->bus->read || (!vhf && !uhf) ||
	    (mode != AT1846S_MODE_FM && mode != AT1846S_MODE_DMR) ||
	    (bw != AT1846S_BW_12K5 && bw != AT1846S_BW_25K) ||
	    (mode == AT1846S_MODE_DMR && bw != AT1846S_BW_12K5))
		return false;

	rx->band(uhf);
	if (!at1846s_set_bandwidth(d, bw) || !at1846s_set_mode(d, mode) ||
	    !at1846s_set_freq(d, rx->synth ? rx->synth(hz) : hz, hz) ||
	    !at1846s_set_rx_tone(d, AT1846S_TONE_NONE, 0) ||
	    !at1846s_set_state(d, AT1846S_STATE_RX)) {
		// A partial table must be replayed on the next tune. The external path stays off
		// even if the chip does not acknowledge the best-effort idle command.
		at1846s_cache_clear(d);
		d->mode = d->bw = -1;
		hd2_receive_stop(rx);
		return false;
	}
	rx->enable(true);
	return true;
}
