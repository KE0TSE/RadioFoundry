// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The broadcast FM receiver, an RDA5807 on the RF chip's bus (docs/spec/hardware-hd2v3.md 7.23), as the core's hal_bcast_t. Its
// transfers are in weather.c, with the RF chip's. The platform's glue (hrc_bcast.c) isn't used: it drives the two lines itself.
// Not run on the radio.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"

#if CONFIG_BCAST_FM	// the whole file
enum { LO_KHZ = 76000, FIRST_POLLS = 40 };

static rda5807m_t dev;
static bool answered;		// powered, and the chip gave its ID
static bool off_due;		// asked for while a transmission had the bus
static bool first;		// the tune that came with the start may still run

static void off(void)
{
	off_due = false;
	hd2_audio_radio(false);
	if (dev.on)
		rda5807m_power(&dev, false, 0);
	answered = false;
	hrc_pin_out(HD2_FM_RADIO, true);
}

static bool power(bool on)
{
	if (hd2_tx_live()) {
		off_due = !on;
		return !on;
	}
	if (!on) {
		off();
		return true;
	}
	off_due = false;
	hrc_pin_out(HD2_FM_RADIO, false);
	hal_delay_ms(5);
	// Stock's clock: a 32.768 kHz crystal. 75 us of de-emphasis, as in the Americas
	static const rda5807m_cfg_t cfg = {.seek_th = 8};
	rda5807m_attach(&dev, &hd2_tuner_bus, &cfg);
	answered = rda5807m_probe(&dev);
	if (!answered)
		off();
	return answered;
}

// The receiver starts with its first frequency, about 65 ms
static bool tune(uint32_t khz)
{
	if (!answered || khz < LO_KHZ || khz > RDA5807M_HI_KHZ)
		return false;
	if (!dev.on) {
		first = true;
		dev.r05 = BCAST_VOLUME_MAX;
		return rda5807m_power(&dev, true, khz);
	}
	rda5807m_status_t s;
	for (unsigned i = 0; first && i < FIRST_POLLS && rda5807m_status(&dev, &s) && !s.done; ++i)
		hal_delay_ms(5);
	first = false;
	return rda5807m_tune(&dev, khz);
}

static bool seek(bool up) { return rda5807m_seek(&dev, up); }

// Always at its most, as in stock: the knob is behind it, at the amplifier
static void volume(uint8_t level) { (void)level; }

static bool status(bcast_status_t *st)
{
	rda5807m_status_t s;
	if (!dev.on || !rda5807m_status(&dev, &s))
		return false;
	*st = (bcast_status_t){ .khz = s.khz, .tuning = !s.done, .seek_failed = s.seek_failed, .stereo = s.stereo,
				.station = s.station, .rssi = s.rssi };
	return true;
}

static void audio(bool on)
{
	on = on && dev.on && !hd2_tx_live();
	if (!on)
		hd2_audio_radio(false);	// the amplifier first
	if (dev.on)
		rda5807m_mute(&dev, !on);
	if (on)
		hd2_audio_radio(true);
}

void hd2_bcast_poll(void)
{
	if (off_due && !hd2_tx_live())
		off();
}

const hal_bcast_t hd2_bcast = { .lo_khz = LO_KHZ, .hi_khz = RDA5807M_HI_KHZ, .grid_khz = RDA5807M_GRID_KHZ, .power = power,
	.tune = tune, .seek = seek, .volume = volume, .status = status, .audio = audio };
#endif
